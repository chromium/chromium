// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/test/gtest_util.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/flat_tree_traversal.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/dom/node_traversal.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/dom/slot_assignment_engine.h"
#include "third_party/blink/renderer/core/dom/slot_assignment_recalc_forbidden_scope.h"
#include "third_party/blink/renderer/core/dom/text.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/html/custom/custom_element_registry_assignment.h"
#include "third_party/blink/renderer/core/html/html_collection.h"
#include "third_party/blink/renderer/core/html/html_div_element.h"
#include "third_party/blink/renderer/core/html/html_slot_element.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/platform/graphics/color.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

namespace {

template <class T>
HeapVector<Member<Node>> CollectFromIterable(T iterable) {
  HeapVector<Member<Node>> nodes;
  for (auto& node : iterable)
    nodes.push_back(&node);
  return nodes;
}

void RemoveWhiteSpaceOnlyTextNode(ContainerNode& container) {
  for (Node* descendant :
       CollectFromIterable(NodeTraversal::InclusiveDescendantsOf(container))) {
    if (auto* text = DynamicTo<Text>(descendant)) {
      if (text->ContainsOnlyWhitespaceOrEmpty())
        text->remove();
    } else if (auto* element = DynamicTo<Element>(descendant)) {
      if (ShadowRoot* shadow_root = element->OpenShadowRoot())
        RemoveWhiteSpaceOnlyTextNode(*shadow_root);
    }
  }
}

}  // namespace

class SlotAssignmentTest : public testing::Test {
 public:
  SlotAssignmentTest() {}

 protected:
  Document& GetDocument() const { return *document_; }
  void SetBody(const char* html);

 private:
  void SetUp() override;

  test::TaskEnvironment task_environment_;
  Persistent<Document> document_;
  std::unique_ptr<DummyPageHolder> dummy_page_holder_;
};

void SlotAssignmentTest::SetUp() {
  dummy_page_holder_ = std::make_unique<DummyPageHolder>(gfx::Size(800, 600));
  document_ = &dummy_page_holder_->GetDocument();
  DCHECK(document_);
}

void SlotAssignmentTest::SetBody(const char* html) {
  Element* body = GetDocument().body();
  body->SetHTMLUnsafeWithoutTrustedTypes(String::FromUtf8(html));
  RemoveWhiteSpaceOnlyTextNode(*body);
}

TEST_F(SlotAssignmentTest, DeclarativeShadowDOM) {
  SetBody(R"HTML(
    <div id=host>
      <template shadowrootmode=open></template>
    </div>
  )HTML");

  Element* host = GetDocument().QuerySelector(AtomicString("#host"));
  ASSERT_NE(nullptr, host);
  ASSERT_NE(nullptr, host->OpenShadowRoot());
}

TEST_F(SlotAssignmentTest, NestedDeclarativeShadowDOM) {
  SetBody(R"HTML(
    <div id=host1>
      <template shadowrootmode=open>
        <div id=host2>
          <template shadowrootmode=open></template>
        </div>
      </template>
    </div>
  )HTML");

  Element* host1 = GetDocument().QuerySelector(AtomicString("#host1"));
  ASSERT_NE(nullptr, host1);
  ShadowRoot* shadow_root1 = host1->OpenShadowRoot();
  ASSERT_NE(nullptr, shadow_root1);

  Element* host2 = shadow_root1->QuerySelector(AtomicString("#host2"));
  ASSERT_NE(nullptr, host2);
  ShadowRoot* shadow_root2 = host2->OpenShadowRoot();
  ASSERT_NE(nullptr, shadow_root2);
}

TEST_F(SlotAssignmentTest, AssignedNodesAreSet) {
  SetBody(R"HTML(
    <div id=host>
      <template shadowrootmode=open>
        <slot></slot>
      </template>
      <div id='host-child'></div>
    </div>
  )HTML");

  Element* host = GetDocument().QuerySelector(AtomicString("#host"));
  Element* host_child =
      GetDocument().QuerySelector(AtomicString("#host-child"));
  ShadowRoot* shadow_root = host->OpenShadowRoot();
  auto* slot = DynamicTo<HTMLSlotElement>(
      shadow_root->QuerySelector(AtomicString("slot")));
  ASSERT_NE(nullptr, slot);

  EXPECT_EQ(slot, host_child->AssignedSlot());
  HeapVector<Member<Node>> expected_nodes;
  expected_nodes.push_back(host_child);
  EXPECT_EQ(expected_nodes, slot->AssignedNodes());
}

TEST_F(SlotAssignmentTest, ScheduleVisualUpdate) {
  SetBody(R"HTML(
    <div id="host">
      <template shadowrootmode=open>
        <slot></slot>
      </template>
      <div></div>
    </div>
  )HTML");

  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  auto* div = MakeGarbageCollected<HTMLDivElement>(GetDocument());
  GetDocument().getElementById(AtomicString("host"))->appendChild(div);
  EXPECT_EQ(DocumentLifecycle::kVisualUpdatePending,
            GetDocument().Lifecycle().GetState());
}

// Regression test for crbug.com/520167277.
// Verifies that slot assignment recalculation works safely when triggered
// during layout tree rebuild of slot children.
TEST_F(SlotAssignmentTest, RebuildDistributedChildrenDuringRecalc) {
  SetBody(R"HTML(
    <div id="host">
      <template shadowrootmode="open">
        <slot></slot>
      </template>
      <div id="child1"></div>
      <div id="child2"></div>
    </div>
  )HTML");

  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  Element* host = GetDocument().QuerySelector(AtomicString("#host"));
  ASSERT_NE(nullptr, host);
  ShadowRoot* shadow_root = host->GetShadowRoot();
  ASSERT_NE(nullptr, shadow_root);
  Element* child1 = GetDocument().QuerySelector(AtomicString("#child1"));
  Element* child2 = GetDocument().QuerySelector(AtomicString("#child2"));
  ASSERT_NE(nullptr, child1);
  ASSERT_NE(nullptr, child2);

  // Force layout tree rebuild for children and mark slot assignment dirty.
  child1->SetForceReattachLayoutTree();
  child2->SetForceReattachLayoutTree();
  shadow_root->SetNeedsAssignmentRecalc();

  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_FALSE(shadow_root->NeedsSlotAssignmentRecalc());
}

// Regression test for crbug.com/576736463 and crbug.com/575533210.
// Verifies that moving a node with an author manual slot assignment into a UA
// manual-slotting host (<details>) does not overwrite the node's author manual
// slot assignment or dirty the author shadow root during
// SlotAssignmentEngine::RecalcSlotAssignments().
TEST_F(SlotAssignmentTest,
       UserAgentManualSlottingPreservesAuthorManualAssignment) {
  SetBody(R"HTML(
    <div id="host">
      <div id="c1"></div>
      <div id="n"></div>
    </div>
    <div id="parking" style="display:none"></div>
    <details id="details" open>
      <summary>Summary</summary>
    </details>
  )HTML");

  Element* host = GetDocument().getElementById(AtomicString("host"));
  Element* c1 = GetDocument().getElementById(AtomicString("c1"));
  Element* n = GetDocument().getElementById(AtomicString("n"));
  Element* parking = GetDocument().getElementById(AtomicString("parking"));
  Element* details = GetDocument().getElementById(AtomicString("details"));
  ASSERT_NE(nullptr, host);
  ASSERT_NE(nullptr, c1);
  ASSERT_NE(nullptr, n);
  ASSERT_NE(nullptr, parking);
  ASSERT_NE(nullptr, details);

  ShadowRoot& host_shadow_root = host->AttachShadowRootInternal(
      ShadowRootMode::kOpen, FocusDelegation::kNone,
      SlotAssignmentMode::kManual, CustomElementRegistryAssignment::Inherit(),
      /*serializable=*/false, /*clonable=*/false,
      /*reference_target=*/g_null_atom);
  host_shadow_root.SetInnerHTMLWithoutTrustedTypes(
      "<div style='content-visibility: hidden'><slot id='s1'></slot></div>"
      "<slot id='s2'></slot>");
  auto* s1 =
      To<HTMLSlotElement>(host_shadow_root.getElementById(AtomicString("s1")));
  auto* s2 =
      To<HTMLSlotElement>(host_shadow_root.getElementById(AtomicString("s2")));
  ASSERT_NE(nullptr, s1);
  ASSERT_NE(nullptr, s2);

  s1->Assign(c1);
  s2->Assign(n);
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(s2, n->AssignedSlot());

  // Move `n` out of `host` into `#parking` and update lifecycle so
  // `host_shadow_root` is clean while `n` retains its manual assignment to
  // `s2`.
  parking->appendChild(n);
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(host_shadow_root.NeedsSlotAssignmentRecalc());
  EXPECT_TRUE(s2->ManuallyAssignedNodes().Contains(n));

  // Move `n` from `#parking` into `<details>`. Only `<details>`'s UA shadow
  // root needs slot assignment recalc.
  ShadowRoot* details_shadow_root = details->UserAgentShadowRoot();
  ASSERT_NE(nullptr, details_shadow_root);
  details->appendChild(n);
  EXPECT_FALSE(host_shadow_root.NeedsSlotAssignmentRecalc());
  EXPECT_TRUE(details_shadow_root->NeedsSlotAssignmentRecalc());

  // Recalculating `<details>`'s UA slot assignment must not steal `n`'s author
  // manual slot assignment from `s2` or dirty `host_shadow_root`.
  GetDocument().GetSlotAssignmentEngine().RecalcSlotAssignments();
  EXPECT_FALSE(host_shadow_root.NeedsSlotAssignmentRecalc());
  EXPECT_FALSE(details_shadow_root->NeedsSlotAssignmentRecalc());
  EXPECT_FALSE(GetDocument().IsSlotAssignmentDirty());
  EXPECT_TRUE(s2->ManuallyAssignedNodes().Contains(n));
  EXPECT_EQ(s2, n->ManuallyAssignedSlot());
  ASSERT_NE(nullptr, n->AssignedSlot());
  EXPECT_EQ(details_shadow_root, n->AssignedSlot()->ContainingShadowRoot());

  // Full lifecycle update (including PerformLayout and
  // PropagateFrameRectsRecursively) must complete with clean slot assignments.
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  // Moving `n` back to `host` restores its flat-tree assignment to `s2`.
  host->appendChild(n);
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(s2, n->AssignedSlot());
}

TEST_F(SlotAssignmentTest, AuthorManualAssignOfUserAgentSlottedNode) {
  SetBody(R"HTML(
    <div id="host">
      <div id="c1"></div>
    </div>
    <details id="details" open>
      <div id="details_child"></div>
    </details>
  )HTML");

  Element* host = GetDocument().getElementById(AtomicString("host"));
  Element* c1 = GetDocument().getElementById(AtomicString("c1"));
  Element* details = GetDocument().getElementById(AtomicString("details"));
  Element* details_child =
      GetDocument().getElementById(AtomicString("details_child"));
  ASSERT_NE(nullptr, host);
  ASSERT_NE(nullptr, c1);
  ASSERT_NE(nullptr, details);
  ASSERT_NE(nullptr, details_child);

  ShadowRoot& host_shadow_root = host->AttachShadowRootInternal(
      ShadowRootMode::kOpen, FocusDelegation::kNone,
      SlotAssignmentMode::kManual, CustomElementRegistryAssignment::Inherit(),
      /*serializable=*/false, /*clonable=*/false,
      /*reference_target=*/g_null_atom);
  host_shadow_root.SetInnerHTMLWithoutTrustedTypes(
      "<div style='content-visibility: hidden'><slot id='s1'></slot></div>");
  auto* s1 =
      To<HTMLSlotElement>(host_shadow_root.getElementById(AtomicString("s1")));
  ASSERT_NE(nullptr, s1);

  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  ShadowRoot* details_shadow_root = details->UserAgentShadowRoot();
  ASSERT_NE(nullptr, details_shadow_root);
  ASSERT_NE(nullptr, details_child->AssignedSlot());
  EXPECT_EQ(details_shadow_root,
            details_child->AssignedSlot()->ContainingShadowRoot());

  HeapVector<Member<Node>> assigned;
  assigned.push_back(c1);
  assigned.push_back(details_child);
  s1->Assign(assigned);

  // Assigning `details_child` to an author slot while it is a child of
  // `<details>` must not dirty `<details>`'s UA shadow root or remove
  // `details_child` from `<details>`'s UA slot.
  EXPECT_FALSE(details_shadow_root->NeedsSlotAssignmentRecalc());
  GetDocument().GetSlotAssignmentEngine().RecalcSlotAssignments();
  EXPECT_FALSE(host_shadow_root.NeedsSlotAssignmentRecalc());
  EXPECT_FALSE(details_shadow_root->NeedsSlotAssignmentRecalc());
  EXPECT_FALSE(GetDocument().IsSlotAssignmentDirty());
  ASSERT_NE(nullptr, details_child->AssignedSlot());
  EXPECT_EQ(details_shadow_root,
            details_child->AssignedSlot()->ContainingShadowRoot());
}

TEST_F(SlotAssignmentTest, RemoveManualSlotWithAssignedNodes) {
  SetBody(R"HTML(
    <div id="host">
      <div id="c1">Hello</div>
    </div>
  )HTML");

  Element* host = GetDocument().getElementById(AtomicString("host"));
  Element* c1 = GetDocument().getElementById(AtomicString("c1"));
  ASSERT_NE(nullptr, host);
  ASSERT_NE(nullptr, c1);

  ShadowRoot& shadow_root = host->AttachShadowRootInternal(
      ShadowRootMode::kOpen, FocusDelegation::kNone,
      SlotAssignmentMode::kManual, CustomElementRegistryAssignment::Inherit(),
      /*serializable=*/false, /*clonable=*/false,
      /*reference_target=*/g_null_atom);
  shadow_root.SetInnerHTMLWithoutTrustedTypes(
      "<slot id='s1'></slot><slot id='s2'></slot>");
  auto* s1 =
      To<HTMLSlotElement>(shadow_root.getElementById(AtomicString("s1")));
  ASSERT_NE(nullptr, s1);

  s1->Assign(c1);
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(s1, c1->AssignedSlot());
  EXPECT_NE(nullptr, c1->GetLayoutObject());

  s1->remove();
  EXPECT_TRUE(shadow_root.NeedsSlotAssignmentRecalc());

  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(shadow_root.NeedsSlotAssignmentRecalc());
  EXPECT_EQ(nullptr, c1->AssignedSlot());
  EXPECT_EQ(nullptr, c1->GetLayoutObject());
}

TEST_F(SlotAssignmentTest, AssignedSlotForBindingDoesNotRecalc) {
  SetBody(R"HTML(
    <div id="host_named">
      <template shadowrootmode="open">
        <slot id="s1"></slot>
      </template>
      <div id="c1"></div>
    </div>
    <div id="host_closed">
      <template shadowrootmode="closed">
        <slot></slot>
      </template>
      <div id="c2"></div>
    </div>
    <div id="host_manual">
      <div id="c3"></div>
    </div>
  )HTML");

  Element* host_named =
      GetDocument().getElementById(AtomicString("host_named"));
  Element* c1 = GetDocument().getElementById(AtomicString("c1"));
  ShadowRoot* named_root = host_named->GetShadowRoot();
  auto* s1 =
      To<HTMLSlotElement>(named_root->getElementById(AtomicString("s1")));

  Element* host_closed =
      GetDocument().getElementById(AtomicString("host_closed"));
  Element* c2 = GetDocument().getElementById(AtomicString("c2"));
  ShadowRoot* closed_root = host_closed->GetShadowRoot();

  Element* host_manual =
      GetDocument().getElementById(AtomicString("host_manual"));
  Element* c3 = GetDocument().getElementById(AtomicString("c3"));
  ShadowRoot& manual_root = host_manual->AttachShadowRootInternal(
      ShadowRootMode::kOpen, FocusDelegation::kNone,
      SlotAssignmentMode::kManual, CustomElementRegistryAssignment::Inherit(),
      /*serializable=*/false, /*clonable=*/false,
      /*reference_target=*/g_null_atom);
  manual_root.SetInnerHTMLWithoutTrustedTypes("<slot id='s3'></slot>");
  auto* s3 =
      To<HTMLSlotElement>(manual_root.getElementById(AtomicString("s3")));
  s3->Assign(c3);

  // All three shadow roots start dirty.
  EXPECT_TRUE(named_root->NeedsSlotAssignmentRecalc());
  EXPECT_TRUE(closed_root->NeedsSlotAssignmentRecalc());
  EXPECT_TRUE(manual_root.NeedsSlotAssignmentRecalc());

  // Named slotting: returns the matching slot without triggering recalc.
  EXPECT_EQ(s1, c1->assignedSlotForBinding());
  EXPECT_TRUE(named_root->NeedsSlotAssignmentRecalc());
  EXPECT_TRUE(closed_root->NeedsSlotAssignmentRecalc());
  EXPECT_TRUE(manual_root.NeedsSlotAssignmentRecalc());

  c1->setAttribute(html_names::kSlotAttr, AtomicString("other"));
  EXPECT_EQ(nullptr, c1->assignedSlotForBinding());
  EXPECT_TRUE(named_root->NeedsSlotAssignmentRecalc());

  s1->setAttribute(html_names::kNameAttr, AtomicString("other"));
  EXPECT_EQ(s1, c1->assignedSlotForBinding());
  EXPECT_TRUE(named_root->NeedsSlotAssignmentRecalc());

  // Closed shadow root: returns nullptr without triggering recalc.
  EXPECT_EQ(nullptr, c2->assignedSlotForBinding());
  EXPECT_TRUE(closed_root->NeedsSlotAssignmentRecalc());

  // Author manual slotting: reflects assignments and slot removal/re-insertion
  // without triggering recalc.
  EXPECT_EQ(s3, c3->assignedSlotForBinding());
  EXPECT_TRUE(manual_root.NeedsSlotAssignmentRecalc());

  s3->remove();
  EXPECT_EQ(nullptr, c3->assignedSlotForBinding());
  EXPECT_TRUE(manual_root.NeedsSlotAssignmentRecalc());

  manual_root.AppendChild(s3);
  EXPECT_EQ(s3, c3->assignedSlotForBinding());
  EXPECT_TRUE(manual_root.NeedsSlotAssignmentRecalc());
}

TEST_F(SlotAssignmentTest, NestedSlotChangeDoesNotDirtyInnerShadowRoot) {
  SetBody(R"HTML(
    <div id="host1">
      <template shadowrootmode="open">
        <div id="host2">
          <template shadowrootmode="open">
            <style>
              slot { color: rgb(255, 0, 0); }
              slot:has-slotted { color: rgb(0, 128, 0); }
            </style>
            <slot id="slot2"></slot>
          </template>
          <slot id="slot1"></slot>
        </div>
      </template>
    </div>
  )HTML");

  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  Element* host1 = GetDocument().getElementById(AtomicString("host1"));
  ShadowRoot* root1 = host1->GetShadowRoot();
  Element* host2 = root1->getElementById(AtomicString("host2"));
  ShadowRoot* root2 = host2->GetShadowRoot();
  auto* slot1 =
      To<HTMLSlotElement>(root1->getElementById(AtomicString("slot1")));
  auto* slot2 =
      To<HTMLSlotElement>(root2->getElementById(AtomicString("slot2")));

  EXPECT_FALSE(root1->NeedsSlotAssignmentRecalc());
  EXPECT_FALSE(root2->NeedsSlotAssignmentRecalc());
  EXPECT_EQ(Color(255, 0, 0), slot2->GetComputedStyle()->VisitedDependentColor(
                                  GetCSSPropertyColor()));

  // Appending a child to host1 dirties root1, but should not dirty root2
  // because slot2's direct assigned nodes ([slot1]) did not change.
  auto* child = MakeGarbageCollected<HTMLDivElement>(GetDocument());
  host1->appendChild(child);
  EXPECT_TRUE(root1->NeedsSlotAssignmentRecalc());
  EXPECT_FALSE(root2->NeedsSlotAssignmentRecalc());

  // Reading slot2's direct assigned nodes does not trigger recalc of root1.
  EXPECT_EQ(1u, slot2->AssignedNodes().size());
  EXPECT_EQ(slot1, slot2->AssignedNodes()[0]);
  EXPECT_TRUE(root1->NeedsSlotAssignmentRecalc());

  // Lifecycle update recalculates root1 and updates :has-slotted on slot2.
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(root1->NeedsSlotAssignmentRecalc());
  EXPECT_FALSE(root2->NeedsSlotAssignmentRecalc());
  EXPECT_EQ(1u, slot2->FlattenedAssignedNodes().size());
  EXPECT_EQ(child, slot2->FlattenedAssignedNodes()[0]);
  EXPECT_EQ(Color(0, 128, 0), slot2->GetComputedStyle()->VisitedDependentColor(
                                  GetCSSPropertyColor()));

  // Removing the child again dirties only root1 and invalidates :has-slotted.
  child->remove();
  EXPECT_TRUE(root1->NeedsSlotAssignmentRecalc());
  EXPECT_FALSE(root2->NeedsSlotAssignmentRecalc());

  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(slot2->FlattenedAssignedNodes().empty());
  EXPECT_EQ(Color(255, 0, 0), slot2->GetComputedStyle()->VisitedDependentColor(
                                  GetCSSPropertyColor()));
}

TEST_F(SlotAssignmentTest, InsertedSlotWithFallbackDirtiesOwnShadowRoot) {
  SetBody(R"HTML(
    <div id="host1">
      <template shadowrootmode="open"></template>
    </div>
  )HTML");

  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  Element* host1 = GetDocument().getElementById(AtomicString("host1"));
  ShadowRoot* root1 = host1->GetShadowRoot();

  EXPECT_FALSE(root1->NeedsSlotAssignmentRecalc());

  // Inserting a <slot> with fallback content (and no assigned host children)
  // calls DidSlotChange(kSuppressSlotChangeEvent) via
  // CheckFallbackAfterInsertedIntoShadowTree(), which must still dirty root1.
  auto* slot1 = MakeGarbageCollected<HTMLSlotElement>(GetDocument());
  auto* fallback = MakeGarbageCollected<HTMLDivElement>(GetDocument());
  slot1->appendChild(fallback);
  root1->AppendChild(slot1);
  EXPECT_TRUE(root1->NeedsSlotAssignmentRecalc());

  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(root1->NeedsSlotAssignmentRecalc());
  EXPECT_EQ(fallback, FlatTreeTraversal::FirstChild(*slot1));
}

// Verifies that moving a <slot> to another document clears its former
// assignees' FlatTreeNodeData so FlatTreeParentForChildDirty() cannot climb
// into the other document.
TEST_F(SlotAssignmentTest, MoveSlotToAnotherDocumentClearsAssignedSlot) {
  SetBody(R"HTML(
    <div id="host">
      <template shadowrootmode="open">
        <slot id="s"></slot>
      </template>
      <div id="child">hello</div>
    </div>
  )HTML");
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  Element* host = GetDocument().getElementById(AtomicString("host"));
  Element* child = GetDocument().getElementById(AtomicString("child"));
  ShadowRoot* shadow_root = host->OpenShadowRoot();
  auto* slot =
      To<HTMLSlotElement>(shadow_root->getElementById(AtomicString("s")));
  ASSERT_EQ(slot, child->AssignedSlotWithoutRecalc());
  ASSERT_EQ(slot, child->FlatTreeParentForChildDirty());

  auto other_holder = std::make_unique<DummyPageHolder>(gfx::Size(800, 600));
  Document& other_doc = other_holder->GetDocument();
  other_doc.body()->appendChild(slot);

  EXPECT_EQ(nullptr, child->AssignedSlotWithoutRecalc());
  EXPECT_EQ(nullptr, child->FlatTreeParentForChildDirty());

  // Dirtying style on the former assignee must not propagate into other_doc.
  child->setAttribute(html_names::kStyleAttr, AtomicString("color: red"));
  EXPECT_FALSE(other_doc.body()->ChildNeedsStyleRecalc());
  EXPECT_FALSE(slot->ChildNeedsStyleRecalc());
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  other_doc.View()->UpdateAllLifecyclePhasesForTest();
}

// Verifies that moveBefore() of a shadow host with dirty slot assignment
// followed by host.remove() clears assigned_slot_ and detaches the slotted
// child's LayoutObject.
TEST_F(SlotAssignmentTest, MoveBeforeHostWithDirtySlotThenRemoveDetachesChild) {
  SetBody(R"HTML(
    <div id="container">
      <div id="host" style="display:contents">
        <template shadowrootmode="open">
          <slot id="s"></slot>
        </template>
        <div id="child">hello</div>
      </div>
      <div id="anchor"></div>
    </div>
  )HTML");
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  Element* container = GetDocument().getElementById(AtomicString("container"));
  Element* host = GetDocument().getElementById(AtomicString("host"));
  Element* child = GetDocument().getElementById(AtomicString("child"));
  ASSERT_NE(nullptr, child->GetLayoutObject());

  // Dirty slot assignment without flushing, then moveBefore(host), then remove.
  host->appendChild(GetDocument().CreateRawElement(html_names::kSpanTag));
  container->moveBefore(host, nullptr, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(nullptr, child->AssignedSlotWithoutRecalc());

  host->remove();
  EXPECT_EQ(nullptr, child->GetLayoutObject());
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
}

// Verifies that moveBefore() of a <slot> (both out of and within its shadow
// root) clears assigned_slot_ so removing the host or a display:block slot
// before lifecycle cleanly detaches the slotted child's LayoutObject.
TEST_F(SlotAssignmentTest, MoveBeforeSlotThenRemoveDetachesChild) {
  SetBody(R"HTML(
    <div id="host1" style="display:contents">
      <template shadowrootmode="open">
        <slot id="s1"></slot>
      </template>
      <div id="child1">hello</div>
    </div>
    <div id="host2">
      <template shadowrootmode="open">
        <slot id="s2" style="display:block"></slot>
        <div id="marker"></div>
      </template>
      <div id="child2">world</div>
    </div>
  )HTML");
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  Element* host1 = GetDocument().getElementById(AtomicString("host1"));
  Element* child1 = GetDocument().getElementById(AtomicString("child1"));
  auto* s1 = To<HTMLSlotElement>(
      host1->OpenShadowRoot()->getElementById(AtomicString("s1")));
  ASSERT_NE(nullptr, child1->GetLayoutObject());

  // Move slot out of shadow root, then remove host1.
  GetDocument().body()->moveBefore(s1, nullptr, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(nullptr, child1->AssignedSlotWithoutRecalc());
  host1->remove();
  EXPECT_EQ(nullptr, child1->GetLayoutObject());

  Element* host2 = GetDocument().getElementById(AtomicString("host2"));
  Element* child2 = GetDocument().getElementById(AtomicString("child2"));
  ShadowRoot* sr2 = host2->OpenShadowRoot();
  auto* s2 = To<HTMLSlotElement>(sr2->getElementById(AtomicString("s2")));
  ASSERT_NE(nullptr, s2->GetLayoutObject());
  ASSERT_NE(nullptr, child2->GetLayoutObject());

  // Move display:block slot within the same shadow root, then remove the slot.
  sr2->moveBefore(s2, nullptr, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(nullptr, child2->AssignedSlotWithoutRecalc());
  s2->remove();
  EXPECT_EQ(nullptr, child2->GetLayoutObject());

  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
}

// Verifies that moving a display:contents <slot> within the same shadow root
// via moveBefore() and then removing its wrapper element before lifecycle
// detaches the slotted child's LayoutObject before destroying the wrapper.
TEST_F(SlotAssignmentTest,
       MoveBeforeDisplayContentsSlotThenRemoveWrapperDetachesChild) {
  SetBody(R"HTML(
    <div id="host">
      <template shadowrootmode="open">
        <div id="wrapper">
          <slot id="s" style="display:contents"></slot>
          <div id="marker"></div>
        </div>
      </template>
      <div id="child">hello</div>
    </div>
  )HTML");
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  Element* host = GetDocument().getElementById(AtomicString("host"));
  Element* child = GetDocument().getElementById(AtomicString("child"));
  ShadowRoot* sr = host->OpenShadowRoot();
  Element* wrapper = sr->getElementById(AtomicString("wrapper"));
  auto* slot = To<HTMLSlotElement>(sr->getElementById(AtomicString("s")));
  ASSERT_EQ(nullptr, slot->GetLayoutObject());
  ASSERT_NE(nullptr, child->GetLayoutObject());

  wrapper->moveBefore(slot, nullptr, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(nullptr, child->AssignedSlotWithoutRecalc());
  wrapper->remove();
  EXPECT_EQ(nullptr, child->GetLayoutObject());

  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
}

// Verifies that DetachAssignedNodesLayoutTree() checks layout-object parenting
// when `assigned_nodes_` is empty (reachable when eager moveBefore() detach is
// disabled): a display:contents child with layout descendants under the
// detached slot is detached, while an unrelated unassigned child parented under
// a different slot is left intact.
TEST_F(SlotAssignmentTest,
       DetachAssignedNodesChecksParentingAndDisplayContents) {
  ScopedMoveBeforeEagerDetachLayoutTreeForTest disable_eager_detach(false);
  SetBody(R"HTML(
    <div id="host">
      <template shadowrootmode="open">
        <slot id="s1" name="a" style="display:block"></slot>
        <slot id="s2" name="b" style="display:block"></slot>
      </template>
      <div id="contents" slot="a" style="display:contents">
        <span id="grandchild">hello</span>
      </div>
      <div id="other" slot="b">world</div>
    </div>
  )HTML");
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  Element* host = GetDocument().getElementById(AtomicString("host"));
  Element* contents = GetDocument().getElementById(AtomicString("contents"));
  Element* grandchild =
      GetDocument().getElementById(AtomicString("grandchild"));
  Element* other = GetDocument().getElementById(AtomicString("other"));
  ShadowRoot* sr = host->OpenShadowRoot();
  auto* s1 = To<HTMLSlotElement>(sr->getElementById(AtomicString("s1")));
  auto* s2 = To<HTMLSlotElement>(sr->getElementById(AtomicString("s2")));
  ASSERT_EQ(nullptr, contents->GetLayoutObject());
  ASSERT_TRUE(contents->HasDisplayContentsStyle());
  ASSERT_NE(nullptr, grandchild->GetLayoutObject());
  ASSERT_NE(nullptr, other->GetLayoutObject());

  sr->moveBefore(s1, nullptr, ASSERT_NO_EXCEPTION);
  sr->moveBefore(s2, nullptr, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(nullptr, contents->AssignedSlotWithoutRecalc());
  EXPECT_EQ(nullptr, other->AssignedSlotWithoutRecalc());

  // Removing s1 detaches the display:contents child's layout descendants
  // parented under s1, without touching `other` parented under s2.
  s1->remove();
  EXPECT_EQ(nullptr, grandchild->GetLayoutObject());
  EXPECT_NE(nullptr, other->GetLayoutObject());

  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
}

// Verifies that with MoveBeforeEagerDetachLayoutTree enabled, moving a slot via
// moveBefore() eagerly detaches only its own assigned nodes (including
// display:contents descendants) without touching nodes assigned to sibling
// slots.
TEST_F(SlotAssignmentTest,
       MoveBeforeSlotEagerlyDetachesAssignedNodesAndDisplayContents) {
  ScopedMoveBeforeEagerDetachLayoutTreeForTest enable_eager_detach(true);
  SetBody(R"HTML(
    <div id="host">
      <template shadowrootmode="open">
        <slot id="s1" name="a" style="display:block"></slot>
        <slot id="s2" name="b" style="display:block"></slot>
      </template>
      <div id="contents" slot="a" style="display:contents">
        <span id="grandchild">hello</span>
      </div>
      <div id="other" slot="b">world</div>
    </div>
  )HTML");
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  Element* host = GetDocument().getElementById(AtomicString("host"));
  Element* contents = GetDocument().getElementById(AtomicString("contents"));
  Element* grandchild =
      GetDocument().getElementById(AtomicString("grandchild"));
  Element* other = GetDocument().getElementById(AtomicString("other"));
  ShadowRoot* sr = host->OpenShadowRoot();
  auto* s1 = To<HTMLSlotElement>(sr->getElementById(AtomicString("s1")));
  auto* s2 = To<HTMLSlotElement>(sr->getElementById(AtomicString("s2")));
  ASSERT_EQ(nullptr, contents->GetLayoutObject());
  ASSERT_TRUE(contents->HasDisplayContentsStyle());
  ASSERT_NE(nullptr, grandchild->GetLayoutObject());
  ASSERT_NE(nullptr, other->GetLayoutObject());

  // Moving s1 eagerly detaches `contents`'s layout descendants without touching
  // `other` assigned to s2.
  sr->moveBefore(s1, nullptr, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(nullptr, grandchild->GetLayoutObject());
  EXPECT_NE(nullptr, other->GetLayoutObject());

  // Moving s2 eagerly detaches `other`.
  sr->moveBefore(s2, nullptr, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(nullptr, other->GetLayoutObject());

  s1->remove();
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
}

using SlotAssignmentDeathTest = SlotAssignmentTest;

// Verifies that SlotAssignmentRecalcForbiddenScope is global across documents,
// so a forbidden scope entered by one document also forbids slot assignment
// recalc in another document.
TEST_F(SlotAssignmentDeathTest, ForbiddenScopeIsGlobalAcrossDocuments) {
  auto other_page_holder =
      std::make_unique<DummyPageHolder>(gfx::Size(800, 600));
  Document& other_doc = other_page_holder->GetDocument();
  other_doc.body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <div id="host">
      <template shadowrootmode="open">
        <slot></slot>
      </template>
      <div id="child"></div>
    </div>
  )HTML");
  Element* child = other_doc.getElementById(AtomicString("child"));
  ASSERT_NE(nullptr, child);
  EXPECT_TRUE(other_doc.IsSlotAssignmentDirty());

  EXPECT_CHECK_DEATH_WITH(
      {
        SlotAssignmentRecalcForbiddenScope forbid_slot_recalc;
        (void)child->AssignedSlot();
      },
      "recalc-forbidden");
}

// Verifies that lazy flat-tree reads (AssignedSlot / AssignedNodes) run pass 1
// only and do not synchronously detach layout trees; pass 2 runs at the
// lifecycle boundary.
TEST_F(SlotAssignmentTest, LazyReadDoesNotDetachLayoutTree) {
  SetBody(R"HTML(
    <div id="host">
      <template shadowrootmode="open">
        <slot name="a"></slot>
      </template>
      <div id="child" slot="a">hello</div>
    </div>
  )HTML");
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  Element* child = GetDocument().getElementById(AtomicString("child"));
  ASSERT_NE(nullptr, child);
  ASSERT_NE(nullptr, child->GetLayoutObject());

  child->setAttribute(html_names::kSlotAttr, AtomicString("unmatched"));
  EXPECT_TRUE(GetDocument().IsSlotAssignmentDirty());

  // Lazy read updates the flat tree (pass 1) without detaching layout (pass 2).
  EXPECT_EQ(nullptr, child->AssignedSlot());
  EXPECT_NE(nullptr, child->GetLayoutObject());
  EXPECT_TRUE(GetDocument().IsSlotAssignmentDirty());

  // Lifecycle update applies pass 2 and detaches the unassigned node.
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(nullptr, child->GetLayoutObject());
  EXPECT_FALSE(GetDocument().IsSlotAssignmentDirty());
}

// Verifies that multiple lazy pass-1 runs before the next lifecycle update
// merge their side effects accurately against the last pass-2 state.
TEST_F(SlotAssignmentTest, MultipleLazyPass1RunsMergedBeforeLifecyclePass2) {
  SetBody(R"HTML(
    <div id="host">
      <template shadowrootmode="open">
        <slot id="s1" name="a"></slot>
        <slot id="s2" name="b"><span id="fb">fallback</span></slot>
      </template>
      <div id="child" slot="a">hello</div>
    </div>
  )HTML");
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  Element* host = GetDocument().getElementById(AtomicString("host"));
  Element* child = GetDocument().getElementById(AtomicString("child"));
  ShadowRoot* shadow_root = host->OpenShadowRoot();
  Element* fb = shadow_root->getElementById(AtomicString("fb"));
  auto* s2 =
      To<HTMLSlotElement>(shadow_root->getElementById(AtomicString("s2")));
  ASSERT_NE(nullptr, child->GetLayoutObject());
  ASSERT_NE(nullptr, fb->GetLayoutObject());

  // Pass 1 #1: unassign child.
  child->setAttribute(html_names::kSlotAttr, AtomicString("none"));
  EXPECT_EQ(nullptr, child->AssignedSlot());
  EXPECT_NE(nullptr, child->GetLayoutObject());
  EXPECT_NE(nullptr, fb->GetLayoutObject());

  // Pass 1 #2: reassign child to s2 (which has rendered fallback).
  child->setAttribute(html_names::kSlotAttr, AtomicString("b"));
  EXPECT_EQ(s2, child->AssignedSlot());
  EXPECT_NE(nullptr, fb->GetLayoutObject());

  // Lifecycle update runs pass 2: child stays attached under s2 and fallback
  // is detached.
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(s2, child->AssignedSlot());
  EXPECT_NE(nullptr, child->GetLayoutObject());
  EXPECT_EQ(nullptr, fb->GetLayoutObject());
  EXPECT_FALSE(GetDocument().IsSlotAssignmentDirty());
}

// Verifies that removing a display:block slot after a lazy pass 1 reassigned
// its child elsewhere still detaches the child's layout object before
// destroying the slot's layout object.
TEST_F(SlotAssignmentTest, RemoveBlockSlotAfterLazyPass1DetachesOldChild) {
  SetBody(R"HTML(
    <div id="host">
      <template shadowrootmode="open">
        <slot id="s1" name="a" style="display:block"></slot>
        <slot id="s2" name="b" style="display:block"></slot>
      </template>
      <div id="child" slot="a">hello</div>
    </div>
  )HTML");
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  Element* host = GetDocument().getElementById(AtomicString("host"));
  Element* child = GetDocument().getElementById(AtomicString("child"));
  ShadowRoot* shadow_root = host->OpenShadowRoot();
  auto* s1 =
      To<HTMLSlotElement>(shadow_root->getElementById(AtomicString("s1")));
  auto* s2 =
      To<HTMLSlotElement>(shadow_root->getElementById(AtomicString("s2")));
  ASSERT_NE(nullptr, s1->GetLayoutObject());
  ASSERT_NE(nullptr, child->GetLayoutObject());

  child->setAttribute(html_names::kSlotAttr, AtomicString("b"));
  EXPECT_EQ(s2, child->AssignedSlot());

  // Removing s1 before pass 2 runs must detach child's layout object cleanly.
  s1->remove();
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(s2, child->AssignedSlot());
  EXPECT_NE(nullptr, child->GetLayoutObject());
}

// Verifies that pending pass-2 side effects from a lazy pass-1 read on a
// disconnected shadow root migrate across cross-document adoption and drain
// cleanly on the new document's lifecycle update once connected.
TEST_F(SlotAssignmentTest,
       DisconnectedLazyPass1DrainsAfterCrossDocumentAdoptAndConnect) {
  auto* host = MakeGarbageCollected<HTMLDivElement>(GetDocument());
  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  auto* slot = MakeGarbageCollected<HTMLSlotElement>(GetDocument());
  slot->setAttribute(html_names::kNameAttr, AtomicString("a"));
  auto* fallback = MakeGarbageCollected<HTMLDivElement>(GetDocument());
  slot->appendChild(fallback);
  shadow_root.appendChild(slot);

  auto* child = MakeGarbageCollected<HTMLDivElement>(GetDocument());
  child->setAttribute(html_names::kSlotAttr, AtomicString("a"));
  host->appendChild(child);

  // Lazy pass-1 read while disconnected queues pending pass-2 side effects.
  EXPECT_EQ(slot, child->AssignedSlot());
  EXPECT_FALSE(shadow_root.NeedsSlotAssignmentRecalc());
  EXPECT_TRUE(shadow_root.HasPendingSlotAssignmentSideEffects());

  // Adopt into another document and connect it; pass 2 must drain on the new
  // document's lifecycle update and leave fallback detached while child is
  // attached.
  auto other_holder = std::make_unique<DummyPageHolder>(gfx::Size(800, 600));
  Document& other_doc = other_holder->GetDocument();
  other_doc.body()->appendChild(host);
  EXPECT_TRUE(shadow_root.HasPendingSlotAssignmentSideEffects());
  EXPECT_TRUE(other_doc.IsSlotAssignmentDirty());

  other_doc.View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(shadow_root.HasPendingSlotAssignmentSideEffects());
  EXPECT_FALSE(other_doc.IsSlotAssignmentDirty());
  EXPECT_NE(nullptr, child->GetLayoutObject());
  EXPECT_EQ(nullptr, fallback->GetLayoutObject());
}

}  // namespace blink
