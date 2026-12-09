// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/accessibility/testing/internals_accessibility.h"

#include <memory>

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/accessibility/ax_object_cache.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/inspector/inspected_frames.h"
#include "third_party/blink/renderer/core/inspector/inspector_dom_agent.h"
#include "third_party/blink/renderer/core/testing/internals.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/modules/accessibility/inspector_accessibility_agent.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"

namespace blink {

class InternalsAccessibilityTest : public PageTestBase {
 protected:
  Internals* CreateInternals() {
    return MakeGarbageCollected<Internals>(GetDocument().GetExecutionContext());
  }
};

TEST_F(InternalsAccessibilityTest,
       SnapshotFullAXTreeMatchesGetFullAXTreeAndReleasesTemporaryContext) {
  SetBodyInnerHTML(
      R"HTML(<main><h1>Title</h1><button id="btn">Click</button></main>)HTML");
  ASSERT_FALSE(GetDocument().ExistingAXObjectCache());

  Internals* internals = CreateInternals();
  DummyExceptionStateForTesting exception_state;
  const uint32_t snapshot_count = InternalsAccessibility::snapshotFullAXTree(
      *internals, &GetDocument(), exception_state);
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_GT(snapshot_count, 0u);
  // Cold snapshot must not leave a temporary `AXObjectCache` attached.
  EXPECT_FALSE(GetDocument().ExistingAXObjectCache());

  auto* inspected_frames =
      MakeGarbageCollected<InspectedFrames>(GetDocument().GetFrame());
  auto* agent = MakeGarbageCollected<InspectorAccessibilityAgent>(
      inspected_frames,
      MakeGarbageCollected<InspectorDOMAgent>(
          GetDocument().GetExecutionContext()->GetIsolate(), inspected_frames));
  std::unique_ptr<protocol::Array<protocol::Accessibility::AXNode>> nodes;
  ASSERT_TRUE(
      agent->getFullAXTree(std::nullopt, std::nullopt, &nodes).IsSuccess());
  EXPECT_EQ(snapshot_count, nodes->size());
  agent->Dispose();
}

TEST_F(InternalsAccessibilityTest, RetainAndReleaseAXContextReusesWarmCache) {
  SetBodyInnerHTML(R"HTML(<div id="root"><button>One</button></div>)HTML");
  ASSERT_FALSE(GetDocument().ExistingAXObjectCache());

  Internals* internals = CreateInternals();
  DummyExceptionStateForTesting exception_state;

  InternalsAccessibility::retainAXContext(*internals, &GetDocument(),
                                          exception_state);
  EXPECT_FALSE(exception_state.HadException());
  AXObjectCache* retained_cache = GetDocument().ExistingAXObjectCache();
  ASSERT_TRUE(retained_cache);

  // Calling `retainAXContext` again is idempotent and keeps the same cache.
  InternalsAccessibility::retainAXContext(*internals, &GetDocument(),
                                          exception_state);
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_EQ(retained_cache, GetDocument().ExistingAXObjectCache());

  const uint32_t first_count = InternalsAccessibility::snapshotFullAXTree(
      *internals, &GetDocument(), exception_state);
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_GT(first_count, 0u);
  EXPECT_EQ(retained_cache, GetDocument().ExistingAXObjectCache());

  // Mutating DOM without a manual lifecycle pass must still trigger style and
  // layout updates inside `snapshotFullAXTree` and reflect the added node.
  Element* root = GetElementById("root");
  ASSERT_TRUE(root);
  Element* added = GetDocument().CreateRawElement(html_names::kButtonTag);
  added->setTextContent("Two");
  root->AppendChild(added);
  ASSERT_TRUE(GetDocument().NeedsLayoutTreeUpdate());

  const uint32_t second_count = InternalsAccessibility::snapshotFullAXTree(
      *internals, &GetDocument(), exception_state);
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_GT(second_count, first_count);
  EXPECT_EQ(retained_cache, GetDocument().ExistingAXObjectCache());

  // Releasing tears down the cache; a second release is a safe no-op.
  InternalsAccessibility::releaseAXContext(*internals, &GetDocument(),
                                           exception_state);
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_FALSE(GetDocument().ExistingAXObjectCache());

  InternalsAccessibility::releaseAXContext(*internals, &GetDocument(),
                                           exception_state);
  EXPECT_FALSE(exception_state.HadException());
}

TEST_F(InternalsAccessibilityTest, RejectsNullOrInactiveDocument) {
  SetBodyInnerHTML(R"HTML(<button>Ok</button>)HTML");
  Internals* internals = CreateInternals();

  {
    DummyExceptionStateForTesting exception_state;
    EXPECT_EQ(0u, InternalsAccessibility::snapshotFullAXTree(
                      *internals, nullptr, exception_state));
    EXPECT_EQ(ToExceptionCode(DOMExceptionCode::kInvalidAccessError),
              exception_state.Code());
  }
  {
    DummyExceptionStateForTesting exception_state;
    InternalsAccessibility::retainAXContext(*internals, nullptr,
                                            exception_state);
    EXPECT_EQ(ToExceptionCode(DOMExceptionCode::kInvalidAccessError),
              exception_state.Code());
  }
  {
    DummyExceptionStateForTesting exception_state;
    InternalsAccessibility::releaseAXContext(*internals, nullptr,
                                             exception_state);
    EXPECT_EQ(ToExceptionCode(DOMExceptionCode::kInvalidAccessError),
              exception_state.Code());
  }

  Document* detached =
      Document::CreateForTest(*GetDocument().GetExecutionContext());
  ASSERT_TRUE(detached);
  {
    DummyExceptionStateForTesting exception_state;
    EXPECT_EQ(0u, InternalsAccessibility::snapshotFullAXTree(
                      *internals, detached, exception_state));
    EXPECT_EQ(ToExceptionCode(DOMExceptionCode::kInvalidAccessError),
              exception_state.Code());
  }
  {
    DummyExceptionStateForTesting exception_state;
    InternalsAccessibility::retainAXContext(*internals, detached,
                                            exception_state);
    EXPECT_EQ(ToExceptionCode(DOMExceptionCode::kInvalidAccessError),
              exception_state.Code());
  }
}

}  // namespace blink
