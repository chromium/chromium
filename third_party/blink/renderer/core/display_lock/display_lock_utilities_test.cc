// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/display_lock/display_lock_utilities.h"

#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_intersection_observer_init.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_context.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_document_state.h"
#include "third_party/blink/renderer/core/dom/range.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/core/testing/intersection_observer_test_helper.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_set.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"

namespace blink {

class DisplayLockUtilitiesTest : public RenderingTest {
 public:
  DisplayLockUtilitiesTest()
      : RenderingTest(MakeGarbageCollected<SingleChildLocalFrameClient>()) {}

  void LockElement(Element& element, bool activatable) {
    if (activatable) {
      element.setAttribute(html_names::kHiddenAttr,
                           AtomicString("until-found"));
    } else {
      element.setAttribute(html_names::kStyleAttr,
                           AtomicString("content-visibility: hidden"));
    }
    UpdateAllLifecyclePhasesForTest();
  }

  void CommitElement(Element& element) {
    element.setAttribute(html_names::kStyleAttr, g_empty_atom);
    UpdateAllLifecyclePhasesForTest();
  }
};

TEST_F(DisplayLockUtilitiesTest, ShouldIgnoreHiddenUntilFoundChildren) {
  SetBodyInnerHTML(R"HTML(
    <div hidden=until-found>
      <div id=target></div>
    </div>
  )HTML");

  Node* target = GetElementById("target");
  EXPECT_TRUE(DisplayLockUtilities::ShouldIgnoreNodeDueToDisplayLock(
      *target, DisplayLockActivationReason::kAccessibility));
}

TEST_F(DisplayLockUtilitiesTest, DISABLED_ActivatableLockedInclusiveAncestors) {
  SetBodyInnerHTML(R"HTML(
    <style>
      div {
        contain: style layout;
      }
    </style>
    <div id='outer'>
      <div id='innerA'>
        <div id='innermost'>text_node</div>
      </div>
      <div id='innerB'></div>
    </div>
  )HTML");

  Element& outer = *GetElementById("outer");
  Element& inner_a = *GetElementById("innerA");
  Element& inner_b = *GetElementById("innerB");
  Element& innermost = *GetElementById("innermost");
  ShadowRoot& shadow_root =
      inner_b.AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes(
      "<div id='shadowDiv'>shadow!</div>");
  Element& shadow_div = *shadow_root.getElementById(AtomicString("shadowDiv"));

  LockElement(outer, true);
  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 1);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            0);
  // Querying from every element gives |outer|.
  HeapVector<Member<Element>> result_for_outer =
      DisplayLockUtilities::ActivatableLockedInclusiveAncestors(
          outer, DisplayLockActivationReason::kAny);
  EXPECT_EQ(result_for_outer.size(), 1u);
  EXPECT_EQ(result_for_outer.at(0), outer);

  HeapVector<Member<Element>> result_for_inner_a =
      DisplayLockUtilities::ActivatableLockedInclusiveAncestors(
          inner_a, DisplayLockActivationReason::kAny);
  EXPECT_EQ(result_for_inner_a.size(), 1u);
  EXPECT_EQ(result_for_inner_a.at(0), outer);

  HeapVector<Member<Element>> result_for_innermost =
      DisplayLockUtilities::ActivatableLockedInclusiveAncestors(
          innermost, DisplayLockActivationReason::kAny);
  EXPECT_EQ(result_for_innermost.size(), 1u);
  EXPECT_EQ(result_for_innermost.at(0), outer);

  HeapVector<Member<Element>> result_for_inner_b =
      DisplayLockUtilities::ActivatableLockedInclusiveAncestors(
          inner_b, DisplayLockActivationReason::kAny);
  EXPECT_EQ(result_for_inner_b.size(), 1u);
  EXPECT_EQ(result_for_inner_b.at(0), outer);

  HeapVector<Member<Element>> result_for_shadow_div =
      DisplayLockUtilities::ActivatableLockedInclusiveAncestors(
          shadow_div, DisplayLockActivationReason::kAny);
  EXPECT_EQ(result_for_shadow_div.size(), 1u);
  EXPECT_EQ(result_for_shadow_div.at(0), outer);

  // Lock innermost with activatable flag.
  LockElement(innermost, true);
  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 2);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            0);

  result_for_outer = DisplayLockUtilities::ActivatableLockedInclusiveAncestors(
      outer, DisplayLockActivationReason::kAny);
  EXPECT_EQ(result_for_outer.size(), 1u);
  EXPECT_EQ(result_for_outer.at(0), outer);

  result_for_inner_a =
      DisplayLockUtilities::ActivatableLockedInclusiveAncestors(
          inner_a, DisplayLockActivationReason::kAny);
  EXPECT_EQ(result_for_inner_a.size(), 1u);
  EXPECT_EQ(result_for_inner_a.at(0), outer);

  result_for_innermost =
      DisplayLockUtilities::ActivatableLockedInclusiveAncestors(
          innermost, DisplayLockActivationReason::kAny);
  EXPECT_EQ(result_for_innermost.size(), 2u);
  EXPECT_EQ(result_for_innermost.at(0), innermost);
  EXPECT_EQ(result_for_innermost.at(1), outer);

  result_for_inner_b =
      DisplayLockUtilities::ActivatableLockedInclusiveAncestors(
          inner_b, DisplayLockActivationReason::kAny);
  EXPECT_EQ(result_for_inner_b.size(), 1u);
  EXPECT_EQ(result_for_inner_b.at(0), outer);

  result_for_shadow_div =
      DisplayLockUtilities::ActivatableLockedInclusiveAncestors(
          shadow_div, DisplayLockActivationReason::kAny);
  EXPECT_EQ(result_for_shadow_div.size(), 1u);
  EXPECT_EQ(result_for_shadow_div.at(0), outer);

  // Unlock everything.
  CommitElement(innermost);
  CommitElement(outer);
  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 0);
  EXPECT_EQ(GetDocument()
                .GetDisplayLockDocumentState()
                .DisplayLockBlockingAllActivationCount(),
            0);

  EXPECT_EQ(DisplayLockUtilities::ActivatableLockedInclusiveAncestors(
                outer, DisplayLockActivationReason::kAny)
                .size(),
            0u);
  EXPECT_EQ(DisplayLockUtilities::ActivatableLockedInclusiveAncestors(
                inner_a, DisplayLockActivationReason::kAny)
                .size(),
            0u);
  EXPECT_EQ(DisplayLockUtilities::ActivatableLockedInclusiveAncestors(
                innermost, DisplayLockActivationReason::kAny)
                .size(),
            0u);
  EXPECT_EQ(DisplayLockUtilities::ActivatableLockedInclusiveAncestors(
                inner_b, DisplayLockActivationReason::kAny)
                .size(),
            0u);
  EXPECT_EQ(DisplayLockUtilities::ActivatableLockedInclusiveAncestors(
                shadow_div, DisplayLockActivationReason::kAny)
                .size(),
            0u);
}

TEST_F(DisplayLockUtilitiesTest, LockedSubtreeCrossingFrames) {
  GetDocument().SetBaseURLOverride(KURL("http://test.com"));
  SetBodyInnerHTML(R"HTML(
    <style>
      div {
        contain: style layout;
      }
    </style>
    <div id="grandparent">
      <iframe id="frame" src="http://test.com"></iframe>
    </div>
  )HTML");
  SetChildFrameHTML(R"HTML(
    <style>
      div {
        contain: style layout;
      }
    </style>
    <div id="parent">
      <div id="child"></div>
    </div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* grandparent = GetElementById("grandparent");
  Element* parent = ChildDocument().getElementById(AtomicString("parent"));
  Element* child = ChildDocument().getElementById(AtomicString("child"));

  ASSERT_TRUE(grandparent);
  ASSERT_TRUE(parent);
  ASSERT_TRUE(child);

  // Lock parent.
  LockElement(*parent, false);

  EXPECT_EQ(
      GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(), 0);
  EXPECT_EQ(
      ChildDocument().GetDisplayLockDocumentState().LockedDisplayLockCount(),
      1);

  EXPECT_FALSE(
      DisplayLockUtilities::IsInLockedSubtreeCrossingFrames(*grandparent));
  EXPECT_FALSE(DisplayLockUtilities::IsInLockedSubtreeCrossingFrames(*parent));
  EXPECT_TRUE(DisplayLockUtilities::IsInLockedSubtreeCrossingFrames(*child));

  // Lock grandparent.
  LockElement(*grandparent, false);

  EXPECT_FALSE(
      DisplayLockUtilities::IsInLockedSubtreeCrossingFrames(*grandparent));
  EXPECT_TRUE(DisplayLockUtilities::IsInLockedSubtreeCrossingFrames(*parent));
  EXPECT_TRUE(DisplayLockUtilities::IsInLockedSubtreeCrossingFrames(*child));

  // Unlock parent.
  CommitElement(*parent);

  EXPECT_FALSE(
      DisplayLockUtilities::IsInLockedSubtreeCrossingFrames(*grandparent));
  EXPECT_TRUE(DisplayLockUtilities::IsInLockedSubtreeCrossingFrames(*parent));
  EXPECT_TRUE(DisplayLockUtilities::IsInLockedSubtreeCrossingFrames(*child));

  // Unlock grandparent.
  CommitElement(*grandparent);

  // CommitElement(*grandparent) ran a lifecycle update, but during that update
  // the iframe document was still throttled, so did not update style. The
  // iframe document should have become unthrottled at the end of that update,
  // so it takes an additional lifecycle update to resolve style in the iframe.
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(
      DisplayLockUtilities::IsInLockedSubtreeCrossingFrames(*grandparent));
  EXPECT_FALSE(DisplayLockUtilities::IsInLockedSubtreeCrossingFrames(*parent));
  EXPECT_FALSE(DisplayLockUtilities::IsInLockedSubtreeCrossingFrames(*child));
}

TEST_F(DisplayLockUtilitiesTest, ContentVisibilityHiddenSubtreeCrossingFrames) {
  GetDocument().SetBaseURLOverride(KURL("http://test.com"));
  SetBodyInnerHTML(R"HTML(
    <div id="grandparent">
      <iframe id="frame" src="http://test.com"></iframe>
    </div>
  )HTML");
  SetChildFrameHTML(R"HTML(
    <div id="parent">
      <div id="child"></div>
    </div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* grandparent = GetElementById("grandparent");
  Element* parent = ChildDocument().getElementById(AtomicString("parent"));
  Element* child = ChildDocument().getElementById(AtomicString("child"));

  ASSERT_TRUE(grandparent);
  ASSERT_TRUE(parent);
  ASSERT_TRUE(child);

  LockElement(*parent, false);
  EXPECT_FALSE(
      DisplayLockUtilities::
          IsKnownInContentVisibilityHiddenSubtreeCrossingFrames(*parent));
  EXPECT_TRUE(DisplayLockUtilities::
                  IsKnownInContentVisibilityHiddenSubtreeCrossingFrames(
                      *parent, kIncludeSelf));
  EXPECT_TRUE(
      DisplayLockUtilities::
          IsKnownInContentVisibilityHiddenSubtreeCrossingFrames(*child));

  LockElement(*grandparent, false);
  EXPECT_TRUE(
      DisplayLockUtilities::
          IsKnownInContentVisibilityHiddenSubtreeCrossingFrames(*parent));

  CommitElement(*parent);
  EXPECT_TRUE(
      DisplayLockUtilities::
          IsKnownInContentVisibilityHiddenSubtreeCrossingFrames(*child));

  CommitElement(*grandparent);
  // The iframe document was still throttled during the lifecycle update run by
  // CommitElement(), so it takes one more update to resolve style in it.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(
      DisplayLockUtilities::
          IsKnownInContentVisibilityHiddenSubtreeCrossingFrames(*child));
}

TEST_F(DisplayLockUtilitiesTest, ContentVisibilityAutoIsNotHiddenSubtree) {
  SetBodyInnerHTML(R"HTML(
    <style>
      .spacer { height: 10000px; }
      #target {
        content-visibility: auto;
        contain-intrinsic-size: 100px;
      }
    </style>
    <div class="spacer"></div>
    <div id="target"><div id="child"></div></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target");
  Element* child = GetElementById("child");
  ASSERT_TRUE(target);
  ASSERT_TRUE(child);
  ASSERT_TRUE(target->GetDisplayLockContext());
  EXPECT_TRUE(target->GetDisplayLockContext()->IsLocked());

  EXPECT_TRUE(DisplayLockUtilities::IsInLockedSubtreeCrossingFrames(*child));
  EXPECT_FALSE(
      DisplayLockUtilities::
          IsKnownInContentVisibilityHiddenSubtreeCrossingFrames(*child));
}

TEST_F(DisplayLockUtilitiesTest,
       ContentVisibilityAutoCrossingFramesIsNotHiddenSubtree) {
  GetDocument().SetBaseURLOverride(KURL("http://test.com"));
  SetBodyInnerHTML(R"HTML(
    <style>
      .spacer { height: 10000px; }
      #grandparent { contain-intrinsic-size: 100px; }
    </style>
    <div class="spacer"></div>
    <div id="grandparent">
      <iframe id="frame" src="http://test.com"></iframe>
    </div>
  )HTML");
  SetChildFrameHTML(R"HTML(
    <div style="content-visibility: hidden"></div>
    <div id="host"><div id="parent"><div id="child"></div></div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* grandparent = GetElementById("grandparent");
  Element* host = ChildDocument().getElementById(AtomicString("host"));
  Element* parent = ChildDocument().getElementById(AtomicString("parent"));
  Element* child = ChildDocument().getElementById(AtomicString("child"));
  ASSERT_TRUE(grandparent && host && parent && child);
  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes("<slot></slot>");
  UpdateAllLifecyclePhasesForTest();

  grandparent->setAttribute(html_names::kStyleAttr,
                            AtomicString("content-visibility: auto"));
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(ChildDocument().View()->IsDisplayLockThrottled());

  // Dirty slot assignment in the throttled child frame and verify neither
  // helper walks its flat tree.
  parent->setAttribute(html_names::kSlotAttr, AtomicString("x"));
  ASSERT_TRUE(shadow_root.NeedsSlotAssignmentRecalc());
  EXPECT_TRUE(DisplayLockUtilities::IsInLockedSubtreeCrossingFrames(*child));
  EXPECT_FALSE(
      DisplayLockUtilities::
          IsKnownInContentVisibilityHiddenSubtreeCrossingFrames(*child));
  EXPECT_TRUE(shadow_root.NeedsSlotAssignmentRecalc());

  // Switching the outer lock to hidden is detected by skipping straight to the
  // parent frame without walking the throttled child frame.
  grandparent->setAttribute(html_names::kStyleAttr,
                            AtomicString("content-visibility: hidden"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(
      DisplayLockUtilities::
          IsKnownInContentVisibilityHiddenSubtreeCrossingFrames(*child));
  EXPECT_TRUE(shadow_root.NeedsSlotAssignmentRecalc());

  // Non-display-lock throttled frames with dirty style also skip flat-tree
  // walks.
  grandparent->removeAttribute(html_names::kStyleAttr);
  UpdateAllLifecyclePhasesForTest();
  UpdateAllLifecyclePhasesForTest();
  parent->setAttribute(html_names::kStyleAttr,
                       AtomicString("content-visibility: hidden"));
  UpdateAllLifecyclePhasesForTest();
  ChildDocument().View()->UpdateRenderThrottlingStatus(
      /*hidden_for_throttling=*/false, /*subtree_throttled=*/true,
      /*display_locked=*/false);
  parent->removeAttribute(html_names::kSlotAttr);
  ASSERT_TRUE(shadow_root.NeedsSlotAssignmentRecalc());
  EXPECT_FALSE(DisplayLockUtilities::IsInLockedSubtreeCrossingFrames(*child));
  EXPECT_TRUE(shadow_root.NeedsSlotAssignmentRecalc());
}

TEST_F(DisplayLockUtilitiesTest, InteractionWithIntersectionObserver) {
  SetHtmlInnerHTML(R"HTML(
    <div id="container"><iframe id="frame"></iframe></div>
  )HTML");
  SetChildFrameHTML(R"HTML(
    <div id="target"></target>
  )HTML");

  auto* container = GetElementById("container");
  auto* target = ChildDocument().getElementById(AtomicString("target"));

  UpdateAllLifecyclePhasesForTest();
  test::RunPendingTasks();
  EXPECT_FALSE(ChildDocument().View()->ShouldThrottleRenderingForTest());
  LockElement(*container, false);
  EXPECT_TRUE(ChildDocument().View()->ShouldThrottleRenderingForTest());

  target->SetInnerHTMLWithoutTrustedTypes("Hello, world!");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(ChildDocument().View()->ShouldThrottleRenderingForTest());
  EXPECT_TRUE(ChildDocument().Lifecycle().GetState() ==
              DocumentLifecycle::kVisualUpdatePending);

  IntersectionObserverInit* observer_init = IntersectionObserverInit::Create();
  TestIntersectionObserverDelegate* observer_delegate =
      MakeGarbageCollected<TestIntersectionObserverDelegate>(ChildDocument());
  IntersectionObserver* observer = IntersectionObserver::Create(
      observer_init, *observer_delegate,
      LocalFrameMetricsAggregator::kDisplayLockIntersectionObserver);
  observer->observe(target);
  UpdateAllLifecyclePhasesForTest();
  test::RunPendingTasks();
  EXPECT_TRUE(ChildDocument().View()->ShouldThrottleRenderingForTest());
  EXPECT_EQ(ChildDocument().Lifecycle().GetState(),
            DocumentLifecycle::kVisualUpdatePending);
  EXPECT_EQ(observer_delegate->CallCount(), 1);
  EXPECT_EQ(observer_delegate->EntryCount(), 1);
  EXPECT_FALSE(observer_delegate->LastEntry()->GetGeometry().IsIntersecting());
  EXPECT_EQ(observer_delegate->LastEntry()->GetGeometry().TargetRect(),
            gfx::RectF());
  EXPECT_EQ(observer_delegate->LastEntry()->GetGeometry().RootRect(),
            gfx::RectF());

  CommitElement(*container);
  test::RunPendingTasks();
  EXPECT_FALSE(ChildDocument().View()->ShouldThrottleRenderingForTest());
  EXPECT_EQ(ChildDocument().Lifecycle().GetState(),
            DocumentLifecycle::kVisualUpdatePending);
  EXPECT_EQ(observer_delegate->CallCount(), 1);

  UpdateAllLifecyclePhasesForTest();
  test::RunPendingTasks();
  EXPECT_FALSE(ChildDocument().View()->ShouldThrottleRenderingForTest());
  EXPECT_FALSE(ChildDocument().View()->NeedsLayout());
  EXPECT_EQ(ChildDocument().Lifecycle().GetState(),
            DocumentLifecycle::kPaintClean);
  EXPECT_EQ(observer_delegate->CallCount(), 2);
  EXPECT_EQ(observer_delegate->EntryCount(), 2);
  EXPECT_TRUE(observer_delegate->LastEntry()->GetGeometry().IsIntersecting());
  EXPECT_NE(observer_delegate->LastEntry()->GetGeometry().TargetRect(),
            gfx::RectF());
  EXPECT_EQ(observer_delegate->LastEntry()->GetGeometry().IntersectionRect(),
            observer_delegate->LastEntry()->GetGeometry().TargetRect());
  EXPECT_NE(observer_delegate->LastEntry()->GetGeometry().RootRect(),
            gfx::RectF());
}

TEST_F(DisplayLockUtilitiesTest, ContainerQueryCrash) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      #container {
        content-visibility: hidden;
        container-type: size;
      }
    </style>
    <div id="container"><div id="child"></div></div>
  )HTML");

  auto* child = DynamicTo<HTMLElement>(GetElementById("child"));
  ASSERT_TRUE(child);

  // Should not fail DCHECKs or crash.
  child->offsetTopForBinding();
}

TEST_F(DisplayLockUtilitiesTest, ScrollMarkerGroupContentVisibilityCrash) {
  SetHtmlInnerHTML(R"HTML(
    <style>
      #scroller {
        overflow: auto;
        scroll-marker-group: after;
        display: flex;
      }
      #scroller::scroll-marker-group { display: flex; }
      #scroller > *::scroll-marker { content: counter(item); }
      #scroller::scroll-button(inline-start) { content: '<'; }
      #scroller::scroll-button(inline-end) { content: '>'; }
    </style>
    <div id="scroller"><div></div><div></div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* scroller = GetElementById("scroller");
  ASSERT_TRUE(scroller);
  scroller->setAttribute(html_names::kStyleAttr,
                         AtomicString("content-visibility: hidden"));
  UpdateAllLifecyclePhasesForTest();
}

TEST_F(DisplayLockUtilitiesTest, MoveBeforeSlotWithSlottedIframe) {
  SetHtmlInnerHTML(R"HTML(
    <div id="host">
      <iframe id="frame"></iframe>
    </div>
  )HTML");
  Element* host = GetElementById("host");
  ASSERT_TRUE(host);
  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id="locked" style="content-visibility: hidden"></div>
    <div id="unlocked"><slot id="slot"></slot></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* locked = shadow_root.getElementById(AtomicString("locked"));
  Element* unlocked = shadow_root.getElementById(AtomicString("unlocked"));
  Element* slot = shadow_root.getElementById(AtomicString("slot"));
  ASSERT_TRUE(locked);
  ASSERT_TRUE(unlocked);
  ASSERT_TRUE(slot);

  EXPECT_FALSE(ChildDocument().View()->IsDisplayLockThrottled());
  EXPECT_FALSE(ChildDocument().View()->ShouldThrottleRenderingForTest());

  locked->moveBefore(slot, nullptr, ASSERT_NO_EXCEPTION);
  EXPECT_TRUE(ChildDocument().View()->IsDisplayLockThrottled());
  EXPECT_TRUE(ChildDocument().View()->ShouldThrottleRenderingForTest());

  unlocked->moveBefore(slot, nullptr, ASSERT_NO_EXCEPTION);
  EXPECT_FALSE(ChildDocument().View()->IsDisplayLockThrottled());
  EXPECT_FALSE(ChildDocument().View()->ShouldThrottleRenderingForTest());
}

TEST_F(DisplayLockUtilitiesTest, InclusiveAncestorsOfRangeDeduplicates) {
  SetHtmlInnerHTML(R"HTML(
    <div id="host">
      <div id="child1">a</div>
      <div id="child2">b</div>
    </div>
  )HTML");
  Element* host = GetElementById("host");
  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes(
      "<slot id='slot' style='display: block; content-visibility: hidden'>"
      "</slot>");
  Element* slot = shadow_root.getElementById(AtomicString("slot"));
  UpdateAllLifecyclePhasesForTest();

  auto* range = Range::Create(GetDocument());
  range->selectNodeContents(host, ASSERT_NO_EXCEPTION);
  HeapHashSet<Member<Element>> unique_ancestors;
  for (Element* element :
       DisplayLockUtilities::InclusiveAncestorsOfRange(*range)) {
    EXPECT_TRUE(unique_ancestors.insert(element).is_new_entry);
  }
  EXPECT_TRUE(unique_ancestors.Contains(slot));
  EXPECT_TRUE(unique_ancestors.Contains(host));
  EXPECT_TRUE(unique_ancestors.Contains(GetElementById("child1")));
  EXPECT_TRUE(unique_ancestors.Contains(GetElementById("child2")));
}

TEST_F(DisplayLockUtilitiesTest, RangeForcedUpdateDoesNotLeakForcedCount) {
  SetHtmlInnerHTML(R"HTML(
    <div id="direct" style="content-visibility: hidden">
      <div style="height: 10px"></div>
    </div>
    <div id="host">
      <div style="height: 10px"></div>
      <div style="height: 10px"></div>
    </div>
  )HTML");
  Element* direct = GetElementById("direct");
  Element* host = GetElementById("host");
  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes(
      "<slot id='slot' style='display: block; content-visibility: hidden'>"
      "</slot>");
  Element* slot = shadow_root.getElementById(AtomicString("slot"));
  UpdateAllLifecyclePhasesForTest();

  auto* direct_range = Range::Create(GetDocument());
  direct_range->selectNode(direct, ASSERT_NO_EXCEPTION);
  direct_range->BoundingRect();
  EXPECT_FALSE(direct->GetDisplayLockContext()->ShouldStyleChildren());
  EXPECT_FALSE(direct->GetDisplayLockContext()->ShouldLayoutChildren());

  auto* slotted_range = Range::Create(GetDocument());
  slotted_range->selectNodeContents(host, ASSERT_NO_EXCEPTION);
  slotted_range->BoundingRect();
  EXPECT_FALSE(slot->GetDisplayLockContext()->ShouldStyleChildren());
  EXPECT_FALSE(slot->GetDisplayLockContext()->ShouldLayoutChildren());
}

}  // namespace blink
