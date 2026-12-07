// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/paint/timing/container_timing.h"

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/dom_implementation.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/loader/resource/video_timing.h"
#include "third_party/blink/renderer/core/paint/timing/container_timing_paint_attribution_tracker.h"
#include "third_party/blink/renderer/core/paint/timing/container_timing_test_utils.h"
#include "third_party/blink/renderer/core/paint/timing/paint_timing.h"
#include "third_party/blink/renderer/core/paint/timing/paint_timing_test_base.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/core/timing/dom_window_performance.h"
#include "third_party/blink/renderer/core/timing/performance_container_timing.h"
#include "third_party/blink/renderer/core/timing/window_performance.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"

namespace blink {

class ContainerTimingTest : public PageTestBase {
 protected:
  HTMLElement* GetHTMLElementById(const char* id) {
    return To<HTMLElement>(GetElementById(id));
  }

  ContainerTiming& GetContainerTiming() {
    return *ContainerTiming::From(*GetDocument().domWindow());
  }

  // Unlike GetContainerTiming(), does not create it.
  ContainerTiming* ExistingContainerTiming() {
    return PaintTiming::From(GetDocument()).GetContainerTiming();
  }

  // Adds a paint to the current frame.
  void SimulatePaint(Element* element, const gfx::RectF& rect) {
    GetContainerTiming();
    paint_.Add(element, rect);
  }

  // Ends the current frame's paint, and returns its presentation callback.
  OptionalPaintTimingCallback FinishPaint() {
    return paint_.Finish(GetContainerTiming());
  }

  // Ends the current frame's paint and presents it.
  void TriggerPopulateEntries() {
    auto* performance =
        DOMWindowPerformance::performance(*GetDocument().domWindow());
    SimulateContainerTimingPresentation(
        FinishPaint(), performance->NavigationId().web_exposed_id);
  }

  wtf_size_t GetContainerEntryCount() {
    auto* performance =
        DOMWindowPerformance::performance(*GetDocument().domWindow());
    return performance->getBufferedEntriesByType(AtomicString("container"))
        .size();
  }

  // Returns the last container timing entry emitted, or null if there is none.
  PerformanceContainerTiming* GetLastContainerEntry() {
    auto* performance =
        DOMWindowPerformance::performance(*GetDocument().domWindow());
    auto entries =
        performance->getBufferedEntriesByType(AtomicString("container"));
    if (entries.empty()) {
      return nullptr;
    }
    return To<PerformanceContainerTiming>(entries.back().Get());
  }

 private:
  ScopedContainerTimingForTest scoped_feature_{true};
  SimulatedContainerTimingPaint paint_;
};

TEST_F(ContainerTimingTest, Propagation_BasicHierarchy) {
  // The content div contains text so it is tracked as a text aggregation node
  // by the pre-paint attribution tracker (populated by SetBodyContent via
  // UpdateAllLifecyclePhasesForTest).
  SetBodyContent(R"HTML(
    <div id="outer" containertiming="outer">
      <div id="middle">
        <div id="inner" containertiming="inner">
          <div id="content">x</div>
        </div>
      </div>
    </div>
  )HTML");

  auto* content = GetElementById("content");
  ASSERT_TRUE(content);

  // Paint in the content node inside both container timing roots.
  SimulatePaint(content, gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();

  // So we get two entries, one in each root.
  EXPECT_EQ(2u, GetContainerEntryCount());
}

TEST_F(ContainerTimingTest, Propagation_InsertContainerRootInMiddle) {
  SetBodyContent(R"HTML(
    <div id="outer" containertiming="outer">
      <div id="middle">
        <div id="inner" containertiming="inner">
          <div id="content">x</div>
        </div>
      </div>
    </div>
  )HTML");

  auto* middle = GetElementById("middle");
  auto* content = GetElementById("content");
  ASSERT_TRUE(middle);
  ASSERT_TRUE(content);

  // Initial paint in the element inside both container timing roots.
  SimulatePaint(content, gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();
  auto count_after_first_paint = GetContainerEntryCount();
  // So we get a performance entry for each root.
  EXPECT_EQ(2u, count_after_first_paint);

  // Converted an element in the middle to be a new container timing root. It
  // should not break traversal.
  middle->setAttribute(html_names::kContainertimingAttr,
                       AtomicString("middle"));
  // Run the lifecycle to update the pre-paint tracker with the new root.
  UpdateAllLifecyclePhasesForTest();

  // Second paint in a different area - should now propagate through middle
  SimulatePaint(content, gfx::RectF(100, 100, 100, 100));
  TriggerPopulateEntries();

  // As the entries are still not removed, we accumulate the ones that were
  // already emitted. Now we should get three new performance entries, two for
  // the original roots and one for the newly added.
  auto count_after_second_paint = GetContainerEntryCount();
  EXPECT_EQ(count_after_first_paint + 3u, count_after_second_paint);
}

TEST_F(ContainerTimingTest, Propagation_AddIgnoreStopsPropagation) {
  SetBodyContent(R"HTML(
    <div id="outer" containertiming="outer">
      <div id="inner" containertiming="inner">
        <div id="content">x</div>
      </div>
    </div>
  )HTML");

  auto* inner = GetElementById("inner");
  auto* content = GetElementById("content");
  ASSERT_TRUE(inner);
  ASSERT_TRUE(content);

  // As usual, a paint is propagated and performance entries happen for the two
  // container timing roots.
  SimulatePaint(content, gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();
  auto count_after_first_paint = GetContainerEntryCount();
  EXPECT_EQ(2u, count_after_first_paint);

  // An element with containertimingignore blocks propagation upwards.
  inner->setAttribute(html_names::kContainertimingignoreAttr, g_empty_atom);
  // Run the lifecycle so the pre-paint tracker picks up the ignore flag.
  UpdateAllLifecyclePhasesForTest();

  // With the second paint, the inner container timing root gets its new
  // performance entry. But the outer one does not because ignore blocks
  // propagation.
  SimulatePaint(content, gfx::RectF(100, 100, 100, 100));
  TriggerPopulateEntries();
  auto count_after_second_paint = GetContainerEntryCount();
  EXPECT_EQ(count_after_first_paint + 1u, count_after_second_paint);
}

TEST_F(ContainerTimingTest, Propagation_RemoveIgnoreRestoresPropagation) {
  SetBodyContent(R"HTML(
    <div id="outer" containertiming="outer">
      <div id="inner" containertiming="inner" containertimingignore>
        <div id="content">x</div>
      </div>
    </div>
  )HTML");

  auto* inner = GetElementById("inner");
  auto* content = GetElementById("content");
  ASSERT_TRUE(inner);
  ASSERT_TRUE(content);

  // First paint only propagates to the inner root. Outer root does not get a
  // performance entry. So only one entry.
  SimulatePaint(content, gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();
  auto count_after_first_paint = GetContainerEntryCount();
  EXPECT_EQ(1u, count_after_first_paint);

  inner->removeAttribute(html_names::kContainertimingignoreAttr);
  // Run the lifecycle so the pre-paint tracker restores propagation.
  UpdateAllLifecyclePhasesForTest();

  // On the second paint, without ignore in the middle, we get new performance
  // entries from the inner and outer roots.
  SimulatePaint(content, gfx::RectF(100, 100, 100, 100));
  TriggerPopulateEntries();
  auto count_after_second_paint = GetContainerEntryCount();
  EXPECT_EQ(count_after_first_paint + 2u, count_after_second_paint);
}

TEST_F(ContainerTimingTest, Propagation_DeeplyNestedHierarchy) {
  SetBodyContent(R"HTML(
    <div id="a" containertiming="a">
      <div id="b">
        <div id="c" containertiming="c">
          <div id="d">
            <div id="e" containertiming="e">
              <div id="content">x</div>
            </div>
          </div>
        </div>
      </div>
    </div>
  )HTML");

  auto* content = GetElementById("content");
  ASSERT_TRUE(content);

  // Test a deeper hierarchy. We should get performance entries in all three
  // container timing roots.
  SimulatePaint(content, gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();
  EXPECT_EQ(3u, GetContainerEntryCount());
}

// Regression test: after an attribute change on a middle root, re-painting
// under the innermost container must reach all ancestor roots.
TEST_F(ContainerTimingTest, Propagation_ParentCacheReEstablishment) {
  SetBodyContent(R"HTML(
    <div id="a" containertiming="a">
      <div id="b" containertiming="b">
        <div id="c" containertiming="c">
          <div id="content">x</div>
        </div>
      </div>
    </div>
  )HTML");

  auto* b = GetElementById("b");
  auto* content = GetElementById("content");
  ASSERT_TRUE(b);
  ASSERT_TRUE(content);

  // First paint: all three records created, links C→B→A established.
  SimulatePaint(content, gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();
  auto count_after_first_paint = GetContainerEntryCount();
  EXPECT_EQ(3u, count_after_first_paint);

  // Attribute change on B; the next lifecycle update re-attributes the changed
  // subtree, rebuilding the pre-paint tracker's parent links.
  b->setAttribute(html_names::kContainertimingAttr, AtomicString("b2"));
  // Run the lifecycle to re-attribute the changed subtree.
  UpdateAllLifecyclePhasesForTest();

  // Second paint in a new area. Re-establishment must reach A, not just B.
  SimulatePaint(content, gfx::RectF(200, 200, 100, 100));
  TriggerPopulateEntries();

  // All three roots (a, b/b2, c) must receive the second paint.
  auto count_after_second_paint = GetContainerEntryCount();
  EXPECT_EQ(count_after_first_paint + 3u, count_after_second_paint);
}

TEST_F(ContainerTimingTest, Propagation_IgnoreBlocksOnMultiplePaints) {
  SetBodyContent(R"HTML(
    <div id="outer" containertiming="outer">
      <div id="inner" containertiming="inner" containertimingignore>
        <div id="content">x</div>
      </div>
    </div>
  )HTML");

  auto* content = GetElementById("content");
  ASSERT_TRUE(content);

  // Each paint should produce exactly one entry (inner only). Outer must
  // never receive an entry across all three paints.
  SimulatePaint(content, gfx::RectF(0, 0, 50, 50));
  TriggerPopulateEntries();
  auto count_after_paint1 = GetContainerEntryCount();
  EXPECT_EQ(1u, count_after_paint1);

  SimulatePaint(content, gfx::RectF(100, 0, 50, 50));
  TriggerPopulateEntries();
  auto count_after_paint2 = GetContainerEntryCount();
  EXPECT_EQ(count_after_paint1 + 1u, count_after_paint2);

  SimulatePaint(content, gfx::RectF(200, 0, 50, 50));
  TriggerPopulateEntries();
  auto count_after_paint3 = GetContainerEntryCount();
  EXPECT_EQ(count_after_paint2 + 1u, count_after_paint3);
}

// Regression test for the FastHasAttribute guard on the initial tracker entry.
// Removing containertiming from the innermost root (without running pre-paint)
// must not produce a record for the now-non-root element.
TEST_F(ContainerTimingTest, StaleTrackerGuard_InitialRootRemoved) {
  SetBodyContent(R"HTML(
    <div id="outer" containertiming="outer">
      <div id="inner" containertiming="inner">
        <div id="content">x</div>
      </div>
    </div>
  )HTML");

  auto* inner = GetElementById("inner");
  auto* content = GetElementById("content");
  ASSERT_TRUE(inner);
  ASSERT_TRUE(content);

  // Initial paint - tracker populated, two entries emitted (inner + outer).
  SimulatePaint(content, gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();
  auto count_initial = GetContainerEntryCount();
  EXPECT_EQ(2u, count_initial);

  // Remove containertiming from inner without triggering a pre-paint walk.
  // The tracker's marked_nodes_ still says content → inner, but inner no
  // longer has the attribute.
  inner->removeAttribute(html_names::kContainertimingAttr);

  // Paint in a new area — the stale tracker entry must be rejected by the
  // FastHasAttribute guard and no new record created.
  SimulatePaint(content, gfx::RectF(200, 0, 100, 100));
  TriggerPopulateEntries();
  EXPECT_EQ(count_initial, GetContainerEntryCount());
}

// Regression test for the FastHasAttribute guard on the parent-root chain.
// Removing containertiming from an ancestor root (without running pre-paint)
// must not produce a record for that ancestor.
TEST_F(ContainerTimingTest, StaleTrackerGuard_ParentRootRemoved) {
  SetBodyContent(R"HTML(
    <div id="outer" containertiming="outer">
      <div id="inner" containertiming="inner">
        <div id="content">x</div>
      </div>
    </div>
  )HTML");

  auto* outer = GetElementById("outer");
  auto* content = GetElementById("content");
  ASSERT_TRUE(outer);
  ASSERT_TRUE(content);

  // Initial paint — both roots receive entries.
  SimulatePaint(content, gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();
  auto count_initial = GetContainerEntryCount();
  EXPECT_EQ(2u, count_initial);

  // Remove containertiming from outer without triggering a pre-paint walk.
  // container_root_parents_[inner] still says → outer, but outer no longer
  // has the attribute.
  outer->removeAttribute(html_names::kContainertimingAttr);

  // Paint in a new area — inner must receive an entry; outer must not.
  SimulatePaint(content, gfx::RectF(200, 0, 100, 100));
  TriggerPopulateEntries();
  EXPECT_EQ(count_initial + 1u, GetContainerEntryCount());
}

// A paint that reaches a root disconnected since the last pre-paint walk must
// not recreate the dropped record.
TEST_F(ContainerTimingTest, StaleTrackerGuard_RootDisconnected) {
  SetBodyContent(R"HTML(
    <div id="root" containertiming="root"><div id="content">x</div></div>
  )HTML");
  auto* root = GetHTMLElementById("root");
  auto* content = GetElementById("content");
  SimulatePaint(content, gfx::RectF(0, 0, 100, 100));
  ASSERT_TRUE(GetContainerTiming().HasRecordForTesting(root));

  root->remove();
  SimulatePaint(content, gfx::RectF(200, 0, 100, 100));
  EXPECT_FALSE(GetContainerTiming().HasRecordForTesting(root));
}

// Regression test for the graceful early return in OnElementPainted. The
// painted element is inside a container timing root, but it is neither a
// text-aggregation nor an image-generating node, so the pre-paint walk never
// marks it in the tracker and GetContainerRootFor() returns null. This must not
// crash and must not produce an entry.
TEST_F(ContainerTimingTest, NullContainerRoot_UntrackedElementReturns) {
  SetBodyContent(R"HTML(
    <div id="root" containertiming="root">
      <div id="plain"></div>
    </div>
  )HTML");

  auto* plain = GetElementById("plain");
  ASSERT_TRUE(plain);

  // Inside #root, but the pre-paint walk never marks it, so the tracker has no
  // mapping and no entry may be produced.
  SimulatePaint(plain, gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();
  EXPECT_EQ(0u, GetContainerEntryCount());
}

// Regression test for removing the ContainerTimingChanged() cleanliness CHECKs
// from OnElementPainted. The painted element's ContainerTimingChanged() bit can
// be dirty when an attribute was toggled without a pre-paint walk since, as
// these tests simulate paints directly. Toggling containertimingignore on a
// self-root keeps its containertiming attribute (so it stays a valid root)
// while MarkContainerTimingChanged() dirties its layout object. Painting must
// proceed without crashing and still record.
TEST_F(ContainerTimingTest, PaintWithDirtyContainerTimingBit_DoesNotCrash) {
  SetBodyContent(R"HTML(
    <div id="root" containertiming="root">x</div>
  )HTML");

  auto* root = GetElementById("root");
  ASSERT_TRUE(root);

  // First paint: bit is clean, one entry emitted.
  SimulatePaint(root, gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();
  auto count_initial = GetContainerEntryCount();
  EXPECT_EQ(1u, count_initial);

  // Dirty the layout object's ContainerTimingChanged() bit without a pre-paint
  // to clear it. #root keeps its containertiming attribute.
  root->setAttribute(html_names::kContainertimingignoreAttr, g_empty_atom);
  ASSERT_TRUE(root->GetLayoutObject());
  ASSERT_TRUE(ContainerTimingChanged(*root->GetLayoutObject()));

  // Painting with the dirty bit must not crash and must still record.
  SimulatePaint(root, gfx::RectF(200, 0, 100, 100));
  TriggerPopulateEntries();
  EXPECT_EQ(count_initial + 1u, GetContainerEntryCount());
}

// Exercises the cached root branch in pre_paint_tree_walk's
// UpdateContainerTimingContext: after the initial walk sets
// ShouldInheritContainerTimingRoot=false on the CT root, a subsequent walk
// triggered by a non-CT change must reuse the cached root rather than
// re-running UpdateOnPrePaint.
TEST_F(ContainerTimingTest, Propagation_CachedRootPath) {
  SetBodyContent(R"HTML(
    <div id="root" containertiming="root">
      <div id="content" style="width: 100px;">x</div>
    </div>
  )HTML");

  auto* content = GetElementById("content");
  ASSERT_TRUE(content);

  // Initial paint — attribution via the initial walk.
  SimulatePaint(content, gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();
  auto count_initial = GetContainerEntryCount();
  EXPECT_EQ(1u, count_initial);

  // Non-CT-affecting layout change. The pre-paint walk re-visits the subtree
  // but without the kContainerTimingContext walk reason, so the cached root
  // path runs in UpdateContainerTimingContext.
  content->setAttribute(html_names::kStyleAttr, AtomicString("width: 200px;"));
  UpdateAllLifecyclePhasesForTest();

  // Second paint must still attribute correctly via the cached root.
  SimulatePaint(content, gfx::RectF(200, 200, 100, 100));
  TriggerPopulateEntries();
  EXPECT_EQ(count_initial + 1u, GetContainerEntryCount());
}

// Exercises the cached stop-node branch in pre_paint_tree_walk's
// UpdateContainerTimingContext: after the initial walk caches the
// containertimingignore element as a stop node, a subsequent walk triggered
// by a non-CT change must reuse the cached state and continue to block
// propagation.
TEST_F(ContainerTimingTest, Propagation_CachedStopNodePath) {
  SetBodyContent(R"HTML(
    <div id="outer" containertiming="outer">
      <div id="stop" containertimingignore>
        <div id="content" style="width: 100px;">x</div>
      </div>
    </div>
  )HTML");

  auto* content = GetElementById("content");
  ASSERT_TRUE(content);

  // Initial paint — content is under a stop node, no entry produced.
  SimulatePaint(content, gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();
  EXPECT_EQ(0u, GetContainerEntryCount());

  // Non-CT-affecting layout change re-walks the subtree; the cached stop-node
  // branch must run on the ignore element.
  content->setAttribute(html_names::kStyleAttr, AtomicString("width: 200px;"));
  UpdateAllLifecyclePhasesForTest();

  // Second paint must remain blocked by the cached stop node.
  SimulatePaint(content, gfx::RectF(200, 200, 100, 100));
  TriggerPopulateEntries();
  EXPECT_EQ(0u, GetContainerEntryCount());
}

// A container root with containertimingignore that contains text must
// receive its own paints (via the text-aggregation descent in pre-paint), but
// must not propagate to an ancestor container root.
TEST_F(ContainerTimingTest, TextRootWithIgnore_SelfReported) {
  SetBodyContent(R"HTML(
    <div id="outer" containertiming="outer">
      <div id="text-root" containertiming="text-root" containertimingignore>
        Hello
      </div>
    </div>
  )HTML");

  auto* text_root = GetElementById("text-root");
  ASSERT_TRUE(text_root);

  // The text aggregator is the text-root div; the pre-paint walk marks
  // text-root→text-root via the text-descent branch. SimulatePaint with
  // element=text-root then looks up text-root in the tracker.
  SimulatePaint(text_root, gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();

  // Only the text-root entry is produced; ignore blocks propagation to outer.
  EXPECT_EQ(1u, GetContainerEntryCount());
}

// An ancestor with only `containertimingignore` (no `containertiming`) must
// stop the upward walk and produce no entries.
TEST_F(ContainerTimingTest, Propagation_IgnoreOnlyStopsWalk) {
  SetBodyContent(R"HTML(
    <div containertiming="outer">
      <div containertimingignore>
        <div id="content">x</div>
      </div>
    </div>
  )HTML");

  auto* content = GetElementById("content");
  ASSERT_TRUE(content);

  SimulatePaint(content, gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();
  EXPECT_EQ(0u, GetContainerEntryCount());
}

// Painting an element with no `containertiming` ancestor at all must produce
// no entries — it is not attributed to any container root.
TEST_F(ContainerTimingTest, Propagation_NoRootInAncestors) {
  SetBodyContent(R"HTML(
    <div><div id="content">x</div></div>
  )HTML");

  auto* content = GetElementById("content");
  ASSERT_TRUE(content);

  SimulatePaint(content, gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();
  EXPECT_EQ(0u, GetContainerEntryCount());
}

// Toggling `containertimingignore` via setAttribute after the initial layout
// exercises the branch in OnContainerTimingIgnoreAttrChanged that marks the
// layout object so the pre-paint walk reattributes the subtree.
TEST_F(ContainerTimingTest, Propagation_AddIgnoreMarksLayout) {
  SetBodyContent(R"HTML(
    <div containertiming="outer">
      <div id="inner" containertiming="inner">
        <div id="content">x</div>
      </div>
    </div>
  )HTML");

  auto* inner = GetElementById("inner");
  auto* content = GetElementById("content");
  ASSERT_TRUE(inner);
  ASSERT_TRUE(content);

  // First paint reaches both roots.
  SimulatePaint(content, gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();
  auto count_after_first_paint = GetContainerEntryCount();
  EXPECT_EQ(2u, count_after_first_paint);

  // setAttribute on the live element triggers
  // OnContainerTimingIgnoreAttrChanged, which calls
  // MarkContainerTimingChanged() on inner's LayoutObject so the next pre-paint
  // walk re-attributes the subtree.
  inner->setAttribute(html_names::kContainertimingignoreAttr, g_empty_atom);
  UpdateAllLifecyclePhasesForTest();

  // Second paint must now stop at the inner root.
  SimulatePaint(content, gfx::RectF(200, 200, 100, 100));
  TriggerPopulateEntries();
  EXPECT_EQ(count_after_first_paint + 1u, GetContainerEntryCount());
}

// Two sibling `containertiming` mutations between lifecycle updates exercise
// the break in LayoutObject::MarkContainerTimingChanged(): walking from the
// second sibling reaches a shared ancestor that already has the descendant
// bit set from the first sibling's walk, and stops.
TEST_F(ContainerTimingTest, Propagation_TwoSiblingsBreakOnSharedAncestor) {
  SetBodyContent(R"HTML(
    <div id="parent">
      <div id="a"><div id="ca">x</div></div>
      <div id="b"><div id="cb">y</div></div>
    </div>
  )HTML");

  auto* a = GetElementById("a");
  auto* b = GetElementById("b");
  auto* ca = GetElementById("ca");
  auto* cb = GetElementById("cb");
  ASSERT_TRUE(a);
  ASSERT_TRUE(b);
  ASSERT_TRUE(ca);
  ASSERT_TRUE(cb);

  // Two attribute mutations without an intervening lifecycle update. The walk
  // for `b` reaches `parent`, finds the descendant bit already set from `a`'s
  // walk, and breaks.
  a->setAttribute(html_names::kContainertimingAttr, AtomicString("a"));
  b->setAttribute(html_names::kContainertimingAttr, AtomicString("b"));
  UpdateAllLifecyclePhasesForTest();

  SimulatePaint(ca, gfx::RectF(0, 0, 100, 100));
  SimulatePaint(cb, gfx::RectF(200, 0, 100, 100));
  TriggerPopulateEntries();
  // One entry per new root.
  EXPECT_EQ(2u, GetContainerEntryCount());
}

// The tracker attributes content to the innermost container root. The tracker
// keys the innermost box that directly contains text, i.e. `grandchild`.
TEST_F(ContainerTimingTest, AttributesContentToRoot) {
  SetBodyContent(R"HTML(
    <div id="root" containertiming="root">
      <div id="child">
        <div id="grandchild">x</div>
      </div>
    </div>
  )HTML");

  auto* root = GetElementById("root");
  auto* grandchild = GetElementById("grandchild");
  ASSERT_TRUE(root);
  ASSERT_TRUE(grandchild);

  EXPECT_EQ(root,
            GetContainerTiming().PaintAttributionTracker()->GetContainerRootFor(
                grandchild));
}

// A painted element that is not under any container root must be ignored, even
// though OnElementPainted() is invoked for it (text records also exist for
// LCP-only reasons). This is the load-bearing filter that replaces the node
// flag gate inside OnElementPainted().
TEST_F(ContainerTimingTest, UnrelatedElementNotAttributed) {
  SetBodyContent(R"HTML(
    <div id="root" containertiming="root">
      <div id="inside">x</div>
    </div>
    <div id="outside">y</div>
  )HTML");

  auto* root = GetElementById("root");
  auto* inside = GetElementById("inside");
  auto* outside = GetElementById("outside");
  ASSERT_TRUE(root);
  ASSERT_TRUE(inside);
  ASSERT_TRUE(outside);

  auto* tracker = GetContainerTiming().PaintAttributionTracker();
  EXPECT_EQ(root, tracker->GetContainerRootFor(inside));
  EXPECT_EQ(nullptr, tracker->GetContainerRootFor(outside));

  // Paint under the root: attributed. Paint the unrelated element: ignored.
  SimulatePaint(inside, gfx::RectF(0, 0, 100, 100));
  SimulatePaint(outside, gfx::RectF(200, 200, 100, 100));
  TriggerPopulateEntries();
  EXPECT_EQ(1u, GetContainerEntryCount());
}

// A subtree inserted under an existing root after initial layout must be
// attributed by the next pre-paint walk, with no node-flag maintenance running.
TEST_F(ContainerTimingTest, InsertionUnderRootAttributed) {
  SetBodyContent(R"HTML(
    <div id="root" containertiming="root">
      <div id="existing">x</div>
    </div>
  )HTML");

  auto* root = GetElementById("root");
  ASSERT_TRUE(root);

  auto* inserted = GetDocument().CreateRawElement(html_names::kDivTag);
  inserted->setTextContent("z");
  root->AppendChild(inserted);
  UpdateAllLifecyclePhasesForTest();

  // The tracker attributes the newly inserted subtree to the root.
  EXPECT_EQ(root,
            GetContainerTiming().PaintAttributionTracker()->GetContainerRootFor(
                inserted));

  SimulatePaint(inserted, gfx::RectF(0, 0, 50, 50));
  TriggerPopulateEntries();
  EXPECT_EQ(1u, GetContainerEntryCount());
}

// Removing the containertiming attribute must clear the tracker attribution on
// the next pre-paint walk (driven by MarkContainerTimingChanged(), not the node
// flag).
TEST_F(ContainerTimingTest, RemovingRootClearsAttribution) {
  SetBodyContent(R"HTML(
    <div id="root" containertiming="root">
      <div id="inside">x</div>
    </div>
  )HTML");

  auto* root = GetElementById("root");
  auto* inside = GetElementById("inside");
  ASSERT_TRUE(root);
  ASSERT_TRUE(inside);

  auto* tracker = GetContainerTiming().PaintAttributionTracker();
  EXPECT_EQ(root, tracker->GetContainerRootFor(inside));

  root->removeAttribute(html_names::kContainertimingAttr);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(nullptr, tracker->GetContainerRootFor(inside));
}

// ContainerTiming is created only once a container root is connected.
TEST_F(ContainerTimingTest, NotCreatedWithoutContainerRoot) {
  SetBodyContent(R"HTML(<div id="plain">x</div>)HTML");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(ExistingContainerTiming());
}

TEST_F(ContainerTimingTest, CreatedByParsedContainerRoot) {
  SetBodyContent(R"HTML(<div containertiming="root">x</div>)HTML");
  EXPECT_TRUE(ExistingContainerTiming());
}

// Setting the attribute on a disconnected element does not create it;
// connecting the element does, and the subtree is then attributed.
TEST_F(ContainerTimingTest, CreatedWhenRootConnected) {
  SetBodyContent(R"HTML(<div id="plain">x</div>)HTML");
  auto* root = GetDocument().CreateRawElement(html_names::kDivTag);
  root->setAttribute(html_names::kContainertimingAttr, AtomicString("root"));
  auto* content = GetDocument().CreateRawElement(html_names::kDivTag);
  content->setTextContent("y");
  root->AppendChild(content);
  EXPECT_FALSE(ExistingContainerTiming());

  GetDocument().body()->AppendChild(root);
  UpdateAllLifecyclePhasesForTest();
  ContainerTiming* container_timing = ExistingContainerTiming();
  ASSERT_TRUE(container_timing);
  EXPECT_EQ(root,
            container_timing->PaintAttributionTracker()->GetContainerRootFor(
                content));
}

TEST_F(ContainerTimingTest, CreatedWhenAttributeAddedToConnectedElement) {
  SetBodyContent(R"HTML(
    <div id="root">
      <div id="content">x</div>
    </div>
  )HTML");
  EXPECT_FALSE(ExistingContainerTiming());

  auto* root = GetElementById("root");
  root->setAttribute(html_names::kContainertimingAttr, AtomicString("root"));
  UpdateAllLifecyclePhasesForTest();
  ContainerTiming* container_timing = ExistingContainerTiming();
  ASSERT_TRUE(container_timing);
  EXPECT_EQ(root,
            container_timing->PaintAttributionTracker()->GetContainerRootFor(
                GetElementById("content")));
}

// A root adopted from a document without a window gets no attribute change in
// this window, so creation must come from the insertion.
TEST_F(ContainerTimingTest, CreatedWhenRootAdoptedFromWindowlessDocument) {
  SetBodyContent(R"HTML(<div id="plain">x</div>)HTML");
  Document* windowless = GetDocument().implementation().createHTMLDocument("");
  ASSERT_FALSE(windowless->domWindow());
  auto* root = windowless->CreateRawElement(html_names::kDivTag);
  root->setAttribute(html_names::kContainertimingAttr, AtomicString("root"));
  windowless->body()->AppendChild(root);
  EXPECT_FALSE(ExistingContainerTiming());

  GetDocument().body()->AppendChild(root);
  EXPECT_TRUE(ExistingContainerTiming());
}

// lastPaintedElement reports the largest element painted, not whichever
// painted last.
TEST_F(ContainerTimingTest, LastPaintedElementIsLargestPainter) {
  SetBodyContent(R"HTML(
    <div id="root" containertiming="root">
      <div id="big">x</div>
      <div id="small">y</div>
    </div>
  )HTML");

  auto* big = GetElementById("big");
  auto* small = GetElementById("small");
  ASSERT_TRUE(big);
  ASSERT_TRUE(small);

  // The smaller one paints last, which is what used to decide the entry.
  SimulatePaint(big, gfx::RectF(0, 0, 100, 100));
  SimulatePaint(small, gfx::RectF(200, 200, 10, 10));
  TriggerPopulateEntries();

  ASSERT_EQ(1u, GetContainerEntryCount());
  auto* entry = GetLastContainerEntry();
  ASSERT_TRUE(entry);
  EXPECT_EQ(big, entry->lastPaintedElement());
}

// The running maximum covers only the paints since the last entry, so a small
// paint afterwards is the largest element of the next entry.
TEST_F(ContainerTimingTest, LargestPainterResetsAfterEntry) {
  SetBodyContent(R"HTML(
    <div id="root" containertiming="root">
      <div id="big">x</div>
      <div id="small">y</div>
    </div>
  )HTML");

  auto* big = GetElementById("big");
  auto* small = GetElementById("small");
  ASSERT_TRUE(big);
  ASSERT_TRUE(small);

  SimulatePaint(big, gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();
  ASSERT_EQ(1u, GetContainerEntryCount());
  EXPECT_EQ(big, GetLastContainerEntry()->lastPaintedElement());

  // A new, much smaller area: it did not beat the first paint, but that one
  // belongs to an entry already emitted.
  SimulatePaint(small, gfx::RectF(200, 200, 10, 10));
  TriggerPopulateEntries();
  ASSERT_EQ(2u, GetContainerEntryCount());
  EXPECT_EQ(small, GetLastContainerEntry()->lastPaintedElement());
}

// Elements are compared by their own clipped area, so overlapping elements do
// not depend on the order they are painted in: the larger one wins whether it
// paints first or second.
TEST_F(ContainerTimingTest, LargestPainterIsIndependentOfPaintOrder) {
  SetBodyContent(R"HTML(
    <div id="root" containertiming="root">
      <div id="narrow">x</div>
      <div id="wide">y</div>
    </div>
  )HTML");

  auto* narrow = GetElementById("narrow");
  auto* wide = GetElementById("wide");
  ASSERT_TRUE(narrow);
  ASSERT_TRUE(wide);

  // 100x100 = 10000, painted first.
  SimulatePaint(narrow, gfx::RectF(100, 0, 100, 100));
  // 200x100 = 20000, painted second and overlapping all of `narrow`. Crediting
  // it only the area it newly contributed would leave it at 10000, tying with
  // `narrow`, which painted first and would keep the entry.
  SimulatePaint(wide, gfx::RectF(0, 0, 200, 100));
  TriggerPopulateEntries();

  ASSERT_EQ(1u, GetContainerEntryCount());
  EXPECT_EQ(wide, GetLastContainerEntry()->lastPaintedElement());
}

// Area already covered by an earlier entry does not diminish an element: the
// comparison is on the element's own area, so a large element landing mostly on
// already-painted area still beats a smaller, entirely new one.
TEST_F(ContainerTimingTest, LargestPainterUsesOwnAreaNotContributedArea) {
  SetBodyContent(R"HTML(
    <div id="root" containertiming="root">
      <div id="first">x</div>
      <div id="overlapping">y</div>
      <div id="fresh">z</div>
    </div>
  )HTML");

  auto* first = GetElementById("first");
  auto* overlapping = GetElementById("overlapping");
  auto* fresh = GetElementById("fresh");
  ASSERT_TRUE(first);
  ASSERT_TRUE(overlapping);
  ASSERT_TRUE(fresh);

  // First entry covers 100x100.
  SimulatePaint(first, gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();
  ASSERT_EQ(1u, GetContainerEntryCount());

  // 100x120 = 12000 of its own, but all of it except a 100x20 strip was already
  // painted, so it contributes only 2000 - less than `fresh` contributes.
  SimulatePaint(overlapping, gfx::RectF(0, 0, 100, 120));
  // 60x60 = 3600, all of it new area.
  SimulatePaint(fresh, gfx::RectF(200, 200, 60, 60));
  TriggerPopulateEntries();

  ASSERT_EQ(2u, GetContainerEntryCount());
  EXPECT_EQ(overlapping, GetLastContainerEntry()->lastPaintedElement());
}

// Content painting entirely inside the region painted so far grows nothing, so
// it emits no entry of its own - but it is a contentful paint, and can be the
// largest element of whichever entry comes next.
TEST_F(ContainerTimingTest, LargestPainterCanBeFullyCoveredContent) {
  SetBodyContent(R"HTML(
    <div id="root" containertiming="root">
      <div id="first">x</div>
      <div id="covered">y</div>
      <div id="edge">z</div>
    </div>
  )HTML");

  auto* first = GetElementById("first");
  auto* covered = GetElementById("covered");
  auto* edge = GetElementById("edge");
  ASSERT_TRUE(first);
  ASSERT_TRUE(covered);
  ASSERT_TRUE(edge);

  SimulatePaint(first, gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();
  ASSERT_EQ(1u, GetContainerEntryCount());

  // 50x50 = 2500, entirely inside what is already painted: no new area, so on
  // its own it emits no entry.
  SimulatePaint(covered, gfx::RectF(10, 10, 50, 50));
  TriggerPopulateEntries();
  ASSERT_EQ(1u, GetContainerEntryCount());

  // 100x10 = 1000 of new area, which is what emits the entry - but `covered` is
  // the larger of the two elements painted since the last one.
  SimulatePaint(edge, gfx::RectF(0, 100, 100, 10));
  TriggerPopulateEntries();

  ASSERT_EQ(2u, GetContainerEntryCount());
  EXPECT_EQ(covered, GetLastContainerEntry()->lastPaintedElement());
}

TEST_F(ContainerTimingTest, RemovingAttributeDropsRecord) {
  SetBodyContent(R"HTML(
    <div id="root" containertiming="root"><div id="content">x</div></div>
  )HTML");
  auto* root = GetHTMLElementById("root");
  SimulatePaint(GetElementById("content"), gfx::RectF(0, 0, 100, 100));
  ASSERT_TRUE(GetContainerTiming().HasRecordForTesting(root));

  root->removeAttribute(html_names::kContainertimingAttr);
  EXPECT_FALSE(GetContainerTiming().HasRecordForTesting(root));
}

TEST_F(ContainerTimingTest, RemovingRootDropsRecord) {
  SetBodyContent(R"HTML(
    <div id="root" containertiming="root"><div id="content">x</div></div>
  )HTML");
  auto* root = GetHTMLElementById("root");
  SimulatePaint(GetElementById("content"), gfx::RectF(0, 0, 100, 100));
  ASSERT_TRUE(GetContainerTiming().HasRecordForTesting(root));

  root->remove();
  EXPECT_FALSE(GetContainerTiming().HasRecordForTesting(root));
}

TEST_F(ContainerTimingTest, RemovingAncestorDropsNestedRecords) {
  SetBodyContent(R"HTML(
    <div id="wrapper">
      <div id="outer" containertiming="outer">
        <div id="inner" containertiming="inner"><div id="content">x</div></div>
      </div>
    </div>
  )HTML");
  auto* outer = GetHTMLElementById("outer");
  auto* inner = GetHTMLElementById("inner");
  SimulatePaint(GetElementById("content"), gfx::RectF(0, 0, 100, 100));
  ASSERT_TRUE(GetContainerTiming().HasRecordForTesting(outer));
  ASSERT_TRUE(GetContainerTiming().HasRecordForTesting(inner));

  GetElementById("wrapper")->remove();
  EXPECT_FALSE(GetContainerTiming().HasRecordForTesting(outer));
  EXPECT_FALSE(GetContainerTiming().HasRecordForTesting(inner));
}

// Otherwise the reinserted content falls inside the painted region.
TEST_F(ContainerTimingTest, ReinsertedRootStartsFreshRecord) {
  SetBodyContent(R"HTML(
    <div id="root" containertiming="root"><div id="content">x</div></div>
  )HTML");
  auto* root = GetElementById("root");
  auto* content = GetElementById("content");
  SimulatePaint(content, gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();
  ASSERT_EQ(1u, GetContainerEntryCount());

  root->remove();
  GetDocument().body()->AppendChild(root);
  UpdateAllLifecyclePhasesForTest();
  SimulatePaint(content, gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();

  ASSERT_EQ(2u, GetContainerEntryCount());
  EXPECT_EQ(root, GetLastContainerEntry()->rootElement());
  EXPECT_EQ(10000, GetLastContainerEntry()->size());
}

// A paint that does not grow any container root leaves nothing to report.
TEST_F(ContainerTimingTest, NoCallbackWhenNoContainerGrew) {
  SetBodyContent(R"HTML(
    <div id="root" containertiming="root">
      <div id="content">x</div>
    </div>
  )HTML");

  auto* content = GetElementById("content");
  ASSERT_TRUE(content);

  SimulatePaint(content, gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();
  ASSERT_EQ(1u, GetContainerEntryCount());

  // Inside the region painted so far.
  SimulatePaint(content, gfx::RectF(10, 10, 50, 50));
  EXPECT_FALSE(FinishPaint());
}

// Entries carry the navigation id from paint time, not the one current at
// presentation time.
TEST_F(ContainerTimingTest, NavigationIdChangedBetweenPaintAndPresentation) {
  SetBodyContent(R"HTML(
    <div id="root" containertiming="root">
      <div id="content">x</div>
    </div>
  )HTML");

  auto* content = GetElementById("content");
  ASSERT_TRUE(content);

  auto* performance =
      DOMWindowPerformance::performance(*GetDocument().domWindow());
  const uint64_t initial_navigation_id =
      performance->NavigationId().web_exposed_id;

  SimulatePaint(content, gfx::RectF(0, 0, 100, 100));
  OptionalPaintTimingCallback callback = FinishPaint();
  ASSERT_TRUE(callback);

  performance->IncrementNavigationId();
  EXPECT_NE(performance->NavigationId().web_exposed_id, initial_navigation_id);

  std::move(*callback).Run(
      base::TimeTicks::Now(),
      DOMPaintTimingInfo{.paint_time = 1000, .presentation_time = 1000},
      initial_navigation_id);

  ASSERT_EQ(1u, GetContainerEntryCount());
  EXPECT_EQ(initial_navigation_id, GetLastContainerEntry()->navigationId());
}

// Disconnecting the root between paint and presentation drops its record, but
// the entry created at paint time is still reported.
TEST_F(ContainerTimingTest, RootDisconnectedBetweenPaintAndPresentation) {
  SetBodyContent(R"HTML(
    <div id="root" containertiming="root"><div id="content">x</div></div>
  )HTML");
  auto* root = GetHTMLElementById("root");
  auto* content = GetElementById("content");

  SimulatePaint(content, gfx::RectF(0, 0, 100, 100));
  OptionalPaintTimingCallback callback = FinishPaint();
  ASSERT_TRUE(callback);

  root->remove();
  EXPECT_FALSE(GetContainerTiming().HasRecordForTesting(root));

  auto* performance =
      DOMWindowPerformance::performance(*GetDocument().domWindow());
  std::move(*callback).Run(
      base::TimeTicks::Now(),
      DOMPaintTimingInfo{.paint_time = 1000, .presentation_time = 1000},
      performance->NavigationId().web_exposed_id);

  ASSERT_EQ(1u, GetContainerEntryCount());
  EXPECT_EQ(nullptr, GetLastContainerEntry()->rootElement());
  EXPECT_EQ("root", GetLastContainerEntry()->identifier());
  EXPECT_FALSE(GetContainerTiming().HasRecordForTesting(root));
}

// Removing containertiming between paint and presentation drops the record, but
// the entry created at paint time is still reported.
TEST_F(ContainerTimingTest, AttributeRemovedBetweenPaintAndPresentation) {
  SetBodyContent(R"HTML(
    <div id="root" containertiming="root"><div id="content">x</div></div>
  )HTML");
  auto* root = GetHTMLElementById("root");
  auto* content = GetElementById("content");

  SimulatePaint(content, gfx::RectF(0, 0, 100, 100));
  OptionalPaintTimingCallback callback = FinishPaint();
  ASSERT_TRUE(callback);

  root->removeAttribute(html_names::kContainertimingAttr);
  EXPECT_FALSE(GetContainerTiming().HasRecordForTesting(root));

  auto* performance =
      DOMWindowPerformance::performance(*GetDocument().domWindow());
  std::move(*callback).Run(
      base::TimeTicks::Now(),
      DOMPaintTimingInfo{.paint_time = 1000, .presentation_time = 1000},
      performance->NavigationId().web_exposed_id);

  ASSERT_EQ(1u, GetContainerEntryCount());
  EXPECT_EQ(root, GetLastContainerEntry()->rootElement());
  EXPECT_EQ("root", GetLastContainerEntry()->identifier());
  EXPECT_FALSE(GetContainerTiming().HasRecordForTesting(root));
}

// A container root records until the first input or scroll after its first
// paint.
TEST_F(ContainerTimingTest, Input_StopsAfterFirstPaint) {
  SetBodyContent(R"HTML(
    <div id="root" containertiming="root">
      <div id="a">x</div>
      <div id="b">x</div>
    </div>
  )HTML");

  SimulatePaint(GetElementById("a"), gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();
  ASSERT_EQ(1u, GetContainerEntryCount());

  GetContainerTiming().OnInputOrScroll();
  SimulatePaint(GetElementById("b"), gfx::RectF(0, 100, 100, 100));
  TriggerPopulateEntries();
  EXPECT_EQ(1u, GetContainerEntryCount());
}

// `late` is hidden until after the input, so it does not paint before it.
TEST_F(ContainerTimingTest, Input_RootFirstPaintedAfterInputRecordsUntilNext) {
  SetBodyContent(R"HTML(
    <div id="early" containertiming="early"><div id="a">x</div></div>
    <div id="late" containertiming="late" style="display: none">
      <div id="b">x</div>
      <div id="c">x</div>
    </div>
  )HTML");

  SimulatePaint(GetElementById("a"), gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();
  ASSERT_EQ(1u, GetContainerEntryCount());

  GetContainerTiming().OnInputOrScroll();
  GetElementById("late")->removeAttribute(html_names::kStyleAttr);
  UpdateAllLifecyclePhasesForTest();
  SimulatePaint(GetElementById("b"), gfx::RectF(0, 100, 100, 100));
  TriggerPopulateEntries();
  ASSERT_EQ(2u, GetContainerEntryCount());
  EXPECT_EQ("late", GetLastContainerEntry()->identifier());

  GetContainerTiming().OnInputOrScroll();
  SimulatePaint(GetElementById("c"), gfx::RectF(0, 200, 100, 100));
  TriggerPopulateEntries();
  EXPECT_EQ(2u, GetContainerEntryCount());
}

// An inner root first painted after the input records, while its outer root,
// painted before it, does not. `inner` is hidden until after the input.
TEST_F(ContainerTimingTest, Input_InnerRootFirstPaintedAfterInput) {
  SetBodyContent(R"HTML(
    <div id="outer" containertiming="outer">
      <div id="a">x</div>
      <div id="inner" containertiming="inner" style="display: none">
        <div id="b">x</div>
      </div>
    </div>
  )HTML");

  SimulatePaint(GetElementById("a"), gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();
  ASSERT_EQ(1u, GetContainerEntryCount());

  GetContainerTiming().OnInputOrScroll();
  GetElementById("inner")->removeAttribute(html_names::kStyleAttr);
  UpdateAllLifecyclePhasesForTest();
  SimulatePaint(GetElementById("b"), gfx::RectF(0, 100, 100, 100));
  TriggerPopulateEntries();
  ASSERT_EQ(2u, GetContainerEntryCount());
  EXPECT_EQ("inner", GetLastContainerEntry()->identifier());
}

// An outer root added after the input records the paints of an inner root
// that has stopped.
TEST_F(ContainerTimingTest, Input_OuterRootAddedAfterInput) {
  SetBodyContent(R"HTML(
    <div id="outer">
      <div id="inner" containertiming="inner">
        <div id="a">x</div>
        <div id="b">x</div>
      </div>
    </div>
  )HTML");

  SimulatePaint(GetElementById("a"), gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();
  ASSERT_EQ(1u, GetContainerEntryCount());

  GetContainerTiming().OnInputOrScroll();
  GetElementById("outer")->setAttribute(html_names::kContainertimingAttr,
                                        AtomicString("outer"));
  UpdateAllLifecyclePhasesForTest();
  SimulatePaint(GetElementById("b"), gfx::RectF(0, 100, 100, 100));
  TriggerPopulateEntries();
  ASSERT_EQ(2u, GetContainerEntryCount());
  EXPECT_EQ("outer", GetLastContainerEntry()->identifier());
}

// A stopped root still keeps its paints from ancestors with
// containertimingignore.
TEST_F(ContainerTimingTest, Input_StoppedIgnoreRootStillStopsPropagation) {
  SetBodyContent(R"HTML(
    <div id="outer">
      <div id="inner" containertiming="inner" containertimingignore>
        <div id="a">x</div>
        <div id="b">x</div>
      </div>
    </div>
  )HTML");

  SimulatePaint(GetElementById("a"), gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();
  ASSERT_EQ(1u, GetContainerEntryCount());

  GetContainerTiming().OnInputOrScroll();
  GetElementById("outer")->setAttribute(html_names::kContainertimingAttr,
                                        AtomicString("outer"));
  UpdateAllLifecyclePhasesForTest();
  SimulatePaint(GetElementById("b"), gfx::RectF(0, 100, 100, 100));
  TriggerPopulateEntries();
  EXPECT_EQ(1u, GetContainerEntryCount());
}

// A new identifier is a new container root, which records until the next
// input.
TEST_F(ContainerTimingTest, Input_IdentifierChangedAfterInput) {
  SetBodyContent(R"HTML(
    <div id="root" containertiming="old">
      <div id="a">x</div>
      <div id="b">x</div>
    </div>
  )HTML");

  SimulatePaint(GetElementById("a"), gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();
  ASSERT_EQ(1u, GetContainerEntryCount());

  GetContainerTiming().OnInputOrScroll();
  GetElementById("root")->setAttribute(html_names::kContainertimingAttr,
                                       AtomicString("new"));
  UpdateAllLifecyclePhasesForTest();
  SimulatePaint(GetElementById("b"), gfx::RectF(0, 100, 100, 100));
  TriggerPopulateEntries();
  ASSERT_EQ(2u, GetContainerEntryCount());
  EXPECT_EQ("new", GetLastContainerEntry()->identifier());
}

// A paint committed before the input is still reported, even if the frame is
// presented after it.
TEST_F(ContainerTimingTest, Input_ReportsPaintPresentedAfterInput) {
  SetBodyContent(R"HTML(
    <div id="root" containertiming="root">
      <div id="a">x</div>
      <div id="b">x</div>
    </div>
  )HTML");

  SimulatePaint(GetElementById("a"), gfx::RectF(0, 0, 100, 100));
  TriggerPopulateEntries();
  ASSERT_EQ(1u, GetContainerEntryCount());

  SimulatePaint(GetElementById("b"), gfx::RectF(0, 100, 100, 100));
  OptionalPaintTimingCallback callback = FinishPaint();
  ASSERT_TRUE(callback);
  GetContainerTiming().OnInputOrScroll();
  auto* performance =
      DOMWindowPerformance::performance(*GetDocument().domWindow());
  std::move(*callback).Run(base::TimeTicks::Now(), DOMPaintTimingInfo(),
                           performance->NavigationId().web_exposed_id);
  EXPECT_EQ(2u, GetContainerEntryCount());
}

// ContainerTiming belongs to the document, through its PaintTiming.
TEST_F(ContainerTimingTest, OwnedByDocumentPaintTiming) {
  ContainerTiming& container_timing = GetContainerTiming();
  PaintTiming& paint_timing = PaintTiming::From(GetDocument());
  EXPECT_EQ(&container_timing, paint_timing.GetContainerTiming());
  EXPECT_EQ(&container_timing, &paint_timing.EnsureContainerTiming());
}

class ContainerTimingIframeIsolationTest : public PageTestBase {
 protected:
  void SetUp() override {
    SetupPageWithClients(nullptr,
                         MakeGarbageCollected<SingleChildLocalFrameClient>());
  }

 private:
  ScopedContainerTimingForTest scoped_feature_{true};
};

TEST_F(ContainerTimingIframeIsolationTest, IframeIsolation) {
  SetBodyContent(R"HTML(<iframe id="child" srcdoc=""></iframe>)HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* child_frame = DynamicTo<LocalFrame>(GetFrame().Tree().FirstChild());
  ASSERT_TRUE(child_frame);
  LocalDOMWindow* child_window = child_frame->DomWindow();
  ASSERT_TRUE(child_window);
  Document* child_document = child_frame->GetDocument();
  ASSERT_TRUE(child_document);

  // srcdoc content does not reliably parse in this fixture; inject the child
  // body programmatically instead.
  child_document->body()->SetInnerHTMLWithoutTrustedTypes(
      "<div id='child_root' containertiming='child_ct'>"
      "<div id='child_content'>child text</div>"
      "</div>");
  UpdateAllLifecyclePhasesForTest();

  ContainerTiming& parent_ct =
      *ContainerTiming::From(*GetDocument().domWindow());
  ContainerTiming& child_ct = *ContainerTiming::From(*child_window);

  EXPECT_NE(&parent_ct, &child_ct);
  // Each frame owns an independent pre-paint attribution tracker.
  EXPECT_NE(parent_ct.PaintAttributionTracker(),
            child_ct.PaintAttributionTracker());

  Element* child_content =
      child_document->getElementById(AtomicString("child_content"));
  ASSERT_TRUE(child_content);
  SimulatedContainerTimingPaint parent_paint;
  SimulatedContainerTimingPaint child_paint;
  child_paint.Add(child_content, gfx::RectF(0, 0, 100, 100));

  auto* parent_performance =
      DOMWindowPerformance::performance(*GetDocument().domWindow());
  auto* child_performance = DOMWindowPerformance::performance(*child_window);
  SimulateContainerTimingPresentation(
      parent_paint.Finish(parent_ct),
      parent_performance->NavigationId().web_exposed_id);
  SimulateContainerTimingPresentation(
      child_paint.Finish(child_ct),
      child_performance->NavigationId().web_exposed_id);

  EXPECT_EQ(0u, parent_performance
                    ->getBufferedEntriesByType(AtomicString("container"))
                    .size());
  EXPECT_EQ(
      1u, child_performance->getBufferedEntriesByType(AtomicString("container"))
              .size());
}

// Drives real paints, input and presentation through `PaintTiming`, unlike
// `ContainerTimingTest`, which injects paints into `ContainerTiming` directly.
// Intersection rects are empty without a `LocalFrameClientImpl`, so these tests
// observe whether paints would be recorded and which roots have a record, not
// the entries.
class ContainerTimingInputTest : public PaintTimingTestBase {
 protected:
  void SetUp() override {
    PaintTimingTestBase::SetUp();
    SetMainFrameBodyContent(R"HTML(
      <div id="first_root" containertiming="first">
        <img id="first" style="width: 100px; height: 100px;">
      </div>
      <div id="second_root" containertiming="second">
        <img id="second" style="width: 100px; height: 100px;">
      </div>
    )HTML");
    SetImageContent("first", 100, 100);
    SimulateRenderingAndPresentationTime();
    ASSERT_TRUE(HasRecord("first_root"));
    ASSERT_FALSE(HasRecord("second_root"));
  }

  // Paints `second`, which was empty when the test started.
  void PaintSecondImage() {
    SetImageContent("second", 100, 100);
    SimulateRenderingAndPresentationTime();
  }

  // Whether `first_root`, painted in the setup, still records paints.
  bool FirstRootIsRecording() {
    return ContainerTiming::From(*GetDocument().domWindow())
        ->IsRecordingForTesting(To<HTMLElement>(GetElementById("first_root")));
  }

  bool HasRecord(const char* container_root_id) {
    return ContainerTiming::From(*GetDocument().domWindow())
        ->HasRecordForTesting(
            To<HTMLElement>(GetElementById(container_root_id)));
  }

 private:
  ScopedContainerTimingForTest scoped_feature_{true};
};

TEST_F(ContainerTimingInputTest, ContinuesWithoutInput) {
  EXPECT_TRUE(FirstRootIsRecording());
}

TEST_F(ContainerTimingInputTest, StopsAfterKeyDown) {
  SimulateKeyDown();
  EXPECT_FALSE(FirstRootIsRecording());
}

TEST_F(ContainerTimingInputTest, StopsAfterUserScroll) {
  SimulateScroll(mojom::blink::ScrollType::kUser);
  EXPECT_FALSE(FirstRootIsRecording());
}

TEST_F(ContainerTimingInputTest, StopsAfterCompositorScroll) {
  SimulateScroll(mojom::blink::ScrollType::kCompositor);
  EXPECT_FALSE(FirstRootIsRecording());
}

TEST_F(ContainerTimingInputTest, ContinuesAfterProgrammaticScroll) {
  SimulateScroll(mojom::blink::ScrollType::kProgrammatic);
  EXPECT_TRUE(FirstRootIsRecording());
}

TEST_F(ContainerTimingInputTest, ContinuesAfterKeyUp) {
  SimulateKeyUp();
  EXPECT_TRUE(FirstRootIsRecording());
}

// A root that had not painted before the input starts recording on its first
// paint.
TEST_F(ContainerTimingInputTest, RecordsRootFirstPaintedAfterInput) {
  SimulateKeyDown();
  PaintSecondImage();
  EXPECT_TRUE(HasRecord("second_root"));
}

// The same holds for an image also registered for element timing.
TEST_F(ContainerTimingInputTest,
       RecordsElementTimingImageOfRootFirstPaintedAfterInput) {
  GetElementById("second")->setAttribute(html_names::kElementtimingAttr,
                                         AtomicString("et"));
  SimulateKeyDown();
  PaintSecondImage();
  EXPECT_TRUE(HasRecord("second_root"));
}

TEST_F(ContainerTimingInputTest, RecordsTextOfRootFirstPaintedAfterInput) {
  SimulateKeyDown();
  GetElementById("second_root")->setTextContent("Text");
  SimulateRenderingAndPresentationTime();
  EXPECT_TRUE(HasRecord("second_root"));
}

TEST_F(ContainerTimingInputTest, ContinuesForTextWithoutInput) {
  GetElementById("second_root")->setTextContent("Text");
  SimulateRenderingAndPresentationTime();
  EXPECT_TRUE(HasRecord("second_root"));
}

// A root hidden until an input, e.g. a tab panel shown by a click, records its
// first paints.
TEST_F(ContainerTimingInputTest, RecordsRootShownAfterInput) {
  Element* root = GetElementById("second_root");
  root->setAttribute(html_names::kStyleAttr, AtomicString("display: none"));
  SetImageContent("second", 100, 100);
  SimulateRenderingAndPresentationTime();
  ASSERT_FALSE(HasRecord("second_root"));

  SimulateKeyDown();
  root->removeAttribute(html_names::kStyleAttr);
  SimulateRenderingAndPresentationTime();
  EXPECT_TRUE(HasRecord("second_root"));
}

// Drives the real paint pipeline. RenderingTest frames have no
// LocalFrameClientImpl, so intersection rects are empty and no entry is ever
// created; records show which roots the paints reached.
class ContainerTimingPaintTimingClientTest : public PaintTimingTestBase {
 protected:
  ContainerTiming& GetContainerTiming() {
    return *ContainerTiming::From(*GetDocument().domWindow());
  }

  bool HasRecord(const char* id) {
    return GetContainerTiming().HasRecordForTesting(
        To<HTMLElement>(GetElementById(id)));
  }

  // Notifies the first frame of the video `id`, outside of paint.
  void SimulateFirstVideoFrame(const char* id) {
    auto* video_timing = MakeGarbageCollected<VideoTiming>();
    video_timing->SetFirstVideoFrameTime(base::TimeTicks::Now());
    video_timing->SetIsSufficientContentLoadedForPaint();
    video_timing->SetUrl(KURL("http://test.com/video"));
    const LayoutObject& object = *GetElementById(id)->GetLayoutObject();
    PaintTimingDetector::NotifyFirstVideoFrame(
        object, gfx::Size(300, 200), *video_timing,
        object.FirstFragment().LocalBorderBoxProperties(),
        object.AbsoluteBoundingBoxRect());
  }

  int ContainerTimingClientCount() {
    int count = 0;
    GetPaintTiming().ForEachClient([&](PaintTimingClient* client) {
      if (client->GetType() == PaintTimingClient::Type::kContainerTiming) {
        ++count;
      }
    });
    return count;
  }

 private:
  ScopedContainerTimingForTest scoped_feature_{true};
};

TEST_F(ContainerTimingPaintTimingClientTest, RegistersOnce) {
  GetContainerTiming();
  SimulateRenderingAndPresentationTime();
  EXPECT_EQ(1, ContainerTimingClientCount());
}

// Images and text reach container timing through the paint records, with no
// elementtiming attribute anywhere.
TEST_F(ContainerTimingPaintTimingClientTest, ImageAndTextRecords) {
  SetMainFrameBodyContent(R"HTML(
    <div id="image-root" containertiming="image">
      <img id="image" style="width: 100px; height: 100px;">
    </div>
    <div id="text-root" containertiming="text"><p>Text</p></div>
    <div id="pending-root" containertiming="pending">
      <img id="pending" style="width: 100px; height: 100px;">
    </div>
    <div id="empty-root" containertiming="empty"></div>
  )HTML");
  SetImageContent("image", 100, 100);
  SetImageContent("pending", 100, 100, /*bytes=*/0, ImageStatus::kPending);
  SimulateRenderingAndPresentationTime();

  EXPECT_TRUE(HasRecord("image-root"));
  EXPECT_TRUE(HasRecord("text-root"));
  // An image is reported once sufficiently loaded.
  EXPECT_FALSE(HasRecord("pending-root"));
  EXPECT_FALSE(HasRecord("empty-root"));
}

// The first video frame is notified outside of paint and reported with the
// next one.
TEST_F(ContainerTimingPaintTimingClientTest, FirstVideoFrame) {
  SetMainFrameBodyContent(R"HTML(
    <div id="root" containertiming="root">
      <video id="video" width="300" height="200"></video>
    </div>
  )HTML");
  SimulateRenderingAndPresentationTime();
  ASSERT_FALSE(HasRecord("root"));

  SimulateFirstVideoFrame("video");
  SimulateRenderingAndPresentationTime();
  EXPECT_TRUE(HasRecord("root"));
}

// A video removed between its first frame and the next paint is not reported.
TEST_F(ContainerTimingPaintTimingClientTest, FirstVideoFrameOfRemovedVideo) {
  SetMainFrameBodyContent(R"HTML(
    <div id="root" containertiming="root">
      <video id="video" width="300" height="200"></video>
    </div>
  )HTML");
  SimulateRenderingAndPresentationTime();

  SimulateFirstVideoFrame("video");
  GetElementById("video")->remove();
  SimulateRenderingAndPresentationTime();
  EXPECT_FALSE(HasRecord("root"));
}

// An image painted under an opacity: 0 <html> is reported once revealed.
TEST_F(ContainerTimingPaintTimingClientTest, OpacityZeroHTMLReveal) {
  SetMainFrameBodyContent(R"HTML(
    <style>
      :root {
        opacity: 0;
        will-change: opacity;
      }
    </style>
    <div id="root" containertiming="root">
      <img id="image" style="width: 100px; height: 100px;">
    </div>
  )HTML");
  SetImageContent("image", 100, 100);
  SimulateRenderingAndPresentationTime();
  EXPECT_FALSE(HasRecord("root"));

  GetDocument().documentElement()->setAttribute(html_names::kStyleAttr,
                                                AtomicString("opacity: 1"));
  SimulateRenderingAndPresentationTime();
  EXPECT_TRUE(HasRecord("root"));
}

// Shadow trees are not exposed: their paints do not reach the host's root.
TEST_F(ContainerTimingPaintTimingClientTest, ShadowTreeIgnored) {
  SetMainFrameBodyContent(R"HTML(
    <div id="root" containertiming="root"><div id="host"></div></div>
  )HTML");
  ShadowRoot& shadow_root =
      GetElementById("host")->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes("<p>Shadow text</p>");
  SimulateRenderingAndPresentationTime();

  EXPECT_FALSE(HasRecord("root"));
}

// A ContainerTiming created after the first input or scroll, when the first
// container root is connected, records that root's first paints.
TEST_F(ContainerTimingPaintTimingClientTest, CreatedAfterInputRecords) {
  SetMainFrameBodyContent("<div id='parent'></div>");
  ASSERT_FALSE(GetPaintTiming().GetContainerTiming());
  SimulateKeyDown();
  GetElementById("parent")->SetInnerHTMLWithoutTrustedTypes(
      "<div id='root' containertiming='root'><p>Text</p></div>");
  SimulateRenderingAndPresentationTime();

  ASSERT_TRUE(GetPaintTiming().GetContainerTiming());
  EXPECT_TRUE(HasRecord("root"));
}

}  // namespace blink
