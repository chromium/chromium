// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/dom/opaque_range.h"

#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/editing/ephemeral_range.h"
#include "third_party/blink/renderer/core/editing/markers/custom_highlight_marker.h"
#include "third_party/blink/renderer/core/editing/markers/document_marker_controller.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/geometry/dom_rect.h"
#include "third_party/blink/renderer/core/geometry/dom_rect_list.h"
#include "third_party/blink/renderer/core/highlight/highlight.h"
#include "third_party/blink/renderer/core/highlight/highlight_registry.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/forms/html_text_area_element.h"
#include "third_party/blink/renderer/core/script/classic_script.h"
#include "third_party/blink/renderer/core/testing/null_execution_context.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"

namespace blink {

class OpaqueRangeTest : public PageTestBase {
 protected:
  void SetUp() override {
    PageTestBase::SetUp();
    ScopedOpaqueRangeForTest scoped_feature(true);
  }

  // Registers an OpaqueRange as a custom highlight, runs the lifecycle, and
  // returns the custom highlight markers on the inner editor's first text node.
  DocumentMarkerVector RegisterHighlightAndGetMarkers(OpaqueRange* range) {
    HeapVector<Member<AbstractRange>> ranges;
    ranges.push_back(range);
    auto* highlight = Highlight::Create(ranges);
    auto* registry = HighlightRegistry::From(*GetDocument().domWindow());
    registry->SetForTesting(AtomicString("test-highlight"), highlight);

    UpdateAllLifecyclePhasesForTest();

    auto* element = range->GetElement();
    if (!element) {
      return {};
    }
    auto* inner_editor = element->InnerEditorElement();
    if (!inner_editor) {
      return {};
    }
    auto* text_node = DynamicTo<Text>(inner_editor->firstChild());
    if (!text_node) {
      return {};
    }
    return GetDocument().Markers().MarkersFor(
        *text_node, DocumentMarker::MarkerTypes::CustomHighlight());
  }
};

TEST_F(OpaqueRangeTest, ConstructionAndInheritance) {
  SetBodyContent("<textarea>Hello</textarea>");
  auto* textarea =
      To<HTMLTextAreaElement>(GetDocument().body()->firstElementChild());
  OpaqueRange* range = OpaqueRange::Create(GetDocument(), textarea, 0, 0);
  EXPECT_NE(range, nullptr);
  AbstractRange* abstract_range = range;
  EXPECT_NE(abstract_range, nullptr);

  EXPECT_FALSE(range->IsStaticRange());
  EXPECT_FALSE(abstract_range->IsStaticRange());
  EXPECT_EQ(&range->OwnerDocument(), &GetDocument());
}

TEST_F(OpaqueRangeTest, InitialStateValidation) {
  SetBodyContent("<textarea>Hello</textarea>");
  auto* textarea =
      To<HTMLTextAreaElement>(GetDocument().body()->firstElementChild());
  OpaqueRange* range = OpaqueRange::Create(GetDocument(), textarea, 0, 0);

  EXPECT_EQ(range->startOffset(), 0u);
  EXPECT_EQ(range->endOffset(), 0u);
  EXPECT_TRUE(range->collapsed());
}

TEST_F(OpaqueRangeTest, TraceAndGarbageCollection) {
  SetBodyContent("<textarea>Hello</textarea>");
  auto* textarea =
      To<HTMLTextAreaElement>(GetDocument().body()->firstElementChild());
  auto* range = OpaqueRange::Create(GetDocument(), textarea, 1, 4);
  // Create a Persistent to hold the range through GC.
  Persistent<OpaqueRange> persistent(range);
  ThreadState::Current()->CollectAllGarbageForTesting();

  // Range should survive garbage collection.
  EXPECT_NE(range, nullptr);
}

TEST_F(OpaqueRangeTest, DocumentOwnership) {
  SetBodyContent("<textarea>Hello</textarea>");
  auto* textarea =
      To<HTMLTextAreaElement>(GetDocument().body()->firstElementChild());
  Document& doc = GetDocument();
  auto* range = OpaqueRange::Create(doc, textarea, 0, 5);
  // The range should belong to the document that created it.
  EXPECT_EQ(&doc, &range->OwnerDocument());

  // Create another document to verify the range stays with its original
  // document.
  ScopedNullExecutionContext execution_context;
  Document* other_doc =
      Document::CreateForTest(execution_context.GetExecutionContext());
  EXPECT_NE(other_doc, &range->OwnerDocument());
}

TEST_F(OpaqueRangeTest, ValidRangeOffsets) {
  SetBodyContent("<textarea>Hello</textarea>");
  auto* textarea =
      To<HTMLTextAreaElement>(GetDocument().body()->firstElementChild());
  auto* range = OpaqueRange::Create(GetDocument(), textarea, 1, 4);
  EXPECT_EQ(range->startOffset(), 1u);
  EXPECT_EQ(range->endOffset(), 4u);
  EXPECT_FALSE(range->collapsed());
}

TEST_F(OpaqueRangeTest, CollapsedRange) {
  SetBodyContent("<textarea>Hello</textarea>");
  auto* textarea =
      To<HTMLTextAreaElement>(GetDocument().body()->firstElementChild());
  auto* range = OpaqueRange::Create(GetDocument(), textarea, 2, 2);
  EXPECT_EQ(range->startOffset(), 2u);
  EXPECT_EQ(range->endOffset(), 2u);
  EXPECT_TRUE(range->collapsed());
}

TEST_F(OpaqueRangeTest, InputElementRange) {
  SetBodyContent("<input type='text' value='Test'>");
  auto* input = To<HTMLInputElement>(GetDocument().body()->firstElementChild());
  auto* range = OpaqueRange::Create(GetDocument(), input, 1, 3);
  EXPECT_EQ(range->startOffset(), 1u);
  EXPECT_EQ(range->endOffset(), 3u);
  EXPECT_FALSE(range->collapsed());
}

TEST_F(OpaqueRangeTest, RemovalClearsOpaqueRanges) {
  SetBodyContent("<textarea>Hello</textarea>");
  auto* textarea =
      To<HTMLTextAreaElement>(GetDocument().body()->firstElementChild());
  OpaqueRange::Create(GetDocument(), textarea, 0, 3);
  OpaqueRange::Create(GetDocument(), textarea, 2, 5);
  EXPECT_EQ(textarea->opaque_range_data_->ranges.size(), 2u);
  textarea->remove();
  EXPECT_FALSE(textarea->HasOpaqueRanges());
}

TEST_F(OpaqueRangeTest, UseCounterFiresForTextarea) {
  SetBodyContent("<textarea>Hello</textarea>");
  auto* textarea =
      To<HTMLTextAreaElement>(GetDocument().body()->firstElementChild());
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kOpaqueRange));
  OpaqueRange::Create(GetDocument(), textarea, 0, 5);
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kOpaqueRange));
}

TEST_F(OpaqueRangeTest, UseCounterFiresForTextInput) {
  SetBodyContent("<input type='text' value='Hello'>");
  auto* input = To<HTMLInputElement>(GetDocument().body()->firstElementChild());
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kOpaqueRange));
  OpaqueRange::Create(GetDocument(), input, 0, 5);
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kOpaqueRange));
}

TEST_F(OpaqueRangeTest, UseCounterNotFiredForInvalidOffsets) {
  SetBodyContent("<textarea>Hi</textarea>");
  auto* textarea =
      To<HTMLTextAreaElement>(GetDocument().body()->firstElementChild());
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kOpaqueRange));

  // Attempt to create a range with offsets exceeding value length. The
  // createValueRange method should throw and never call OpaqueRange::Create.
  DummyExceptionStateForTesting exception_state;
  textarea->createValueRange(100, 200, exception_state);
  EXPECT_TRUE(exception_state.HadException());
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kOpaqueRange));
}

TEST_F(OpaqueRangeTest, UseCounterNotFiredForNonTextInput) {
  SetBodyContent("<input type='number' value='42'>");
  auto* input = To<HTMLInputElement>(GetDocument().body()->firstElementChild());
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kOpaqueRange));

  // Number inputs do not support the selection API, so createValueRange
  // should throw without counting.
  DummyExceptionStateForTesting exception_state;
  input->createValueRange(0, 1, exception_state);
  EXPECT_TRUE(exception_state.HadException());
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kOpaqueRange));
}

TEST_F(OpaqueRangeTest, UseCounterFiresForDisconnectFromScript) {
  SetBodyContent("<textarea>Hello</textarea>");
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kOpaqueRangeDisconnect));

  GetDocument().GetSettings()->SetScriptEnabled(true);
  ClassicScript::CreateUnspecifiedScript(
      "document.querySelector('textarea').createValueRange(0, 5).disconnect();")
      ->RunScript(GetDocument().domWindow());
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kOpaqueRangeDisconnect));
}

// Automatic disconnection on element removal is not a web-exposed call, so it
// must not be counted as a disconnect() call.
TEST_F(OpaqueRangeTest, UseCounterNotFiredForAutomaticDisconnect) {
  SetBodyContent("<textarea>Hello</textarea>");
  auto* textarea =
      To<HTMLTextAreaElement>(GetDocument().body()->firstElementChild());
  textarea->createValueRange(0, 5, ASSERT_NO_EXCEPTION);

  textarea->remove();
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kOpaqueRangeDisconnect));
}

TEST_F(OpaqueRangeTest, HighlightMarkersCreated) {
  SetBodyContent("<textarea>Hello World</textarea>");
  auto* textarea =
      To<HTMLTextAreaElement>(GetDocument().body()->firstElementChild());
  auto* range = textarea->createValueRange(0, 5, ASSERT_NO_EXCEPTION);

  EXPECT_FALSE(GetDocument().HasRanges());
  DocumentMarkerVector markers = RegisterHighlightAndGetMarkers(range);
  EXPECT_FALSE(GetDocument().HasRanges());
  ASSERT_EQ(markers.size(), 1u);
  auto* marker = To<CustomHighlightMarker>(markers[0].Get());
  EXPECT_EQ(marker->StartOffset(), 0u);
  EXPECT_EQ(marker->EndOffset(), 5u);
}

TEST_F(OpaqueRangeTest, GeometryQueriesDisposeInnerRanges) {
  SetBodyContent("<textarea>Hello World</textarea>");
  auto* textarea =
      To<HTMLTextAreaElement>(GetDocument().body()->firstElementChild());
  auto* range = textarea->createValueRange(0, 5, ASSERT_NO_EXCEPTION);
  auto* collapsed_range = textarea->createValueRange(0, 0, ASSERT_NO_EXCEPTION);

  EXPECT_FALSE(GetDocument().HasRanges());
  range->getClientRects();
  EXPECT_FALSE(GetDocument().HasRanges());
  range->getBoundingClientRect();
  EXPECT_FALSE(GetDocument().HasRanges());
  collapsed_range->getClientRects();
  EXPECT_FALSE(GetDocument().HasRanges());
  collapsed_range->getBoundingClientRect();
  EXPECT_FALSE(GetDocument().HasRanges());
}

TEST_F(OpaqueRangeTest, GeometryAndHighlightsDuringAutofillPreview) {
  SetBodyContent("<textarea>Hello World</textarea>");
  auto* textarea =
      To<HTMLTextAreaElement>(GetDocument().body()->firstElementChild());
  auto* range = textarea->createValueRange(0, 5, ASSERT_NO_EXCEPTION);

  ASSERT_EQ(1u, RegisterHighlightAndGetMarkers(range).size());
  const DOMRect* initial_rect = range->getBoundingClientRect();
  const gfx::PointF center = initial_rect->Center();
  auto* registry = HighlightRegistry::From(*GetDocument().domWindow());
  auto hits_highlight = [&] {
    return !registry->highlightsFromPoint(center.x(), center.y(), nullptr)
                .empty();
  };
  ASSERT_TRUE(hits_highlight());
  ASSERT_EQ(1u, range->getClientRects()->length());

  textarea->SetSuggestedValue("Autofill preview");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(0u, range->getClientRects()->length());
  EXPECT_EQ(*DOMRect::Create(), *range->getBoundingClientRect());
  auto* text_node = To<Text>(textarea->InnerEditorElement()->firstChild());
  EXPECT_TRUE(GetDocument()
                  .Markers()
                  .MarkersFor(*text_node,
                              DocumentMarker::MarkerTypes::CustomHighlight())
                  .empty());
  EXPECT_FALSE(hits_highlight());

  textarea->SetSuggestedValue(String());
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(1u, range->getClientRects()->length());
  EXPECT_EQ(*initial_rect, *range->getBoundingClientRect());
  EXPECT_TRUE(hits_highlight());
}

TEST_F(OpaqueRangeTest, GetRangeForValueResolvesToInnerEditor) {
  SetBodyContent("<textarea>Hello World</textarea>");
  auto* textarea =
      To<HTMLTextAreaElement>(GetDocument().body()->firstElementChild());
  auto* range = textarea->createValueRange(0, 5, ASSERT_NO_EXCEPTION);

  EphemeralRange value_range = range->GetRangeForValue();
  ASSERT_FALSE(value_range.IsNull());
  Node* text_node = textarea->InnerEditorElement()->firstChild();
  EXPECT_EQ(value_range.StartPosition().AnchorNode(), text_node);
  EXPECT_EQ(value_range.StartPosition().OffsetInContainerNode(), 0u);
  EXPECT_EQ(value_range.EndPosition().AnchorNode(), text_node);
  EXPECT_EQ(value_range.EndPosition().OffsetInContainerNode(), 5u);
  // Resolving value offsets must not attach a Range to the document.
  EXPECT_FALSE(GetDocument().HasRanges());
}

TEST_F(OpaqueRangeTest, GetRangeForValueNullWhenNotRendered) {
  SetBodyContent("<textarea style='display:none'>Hello World</textarea>");
  auto* textarea =
      To<HTMLTextAreaElement>(GetDocument().body()->firstElementChild());
  auto* range = textarea->createValueRange(0, 5, ASSERT_NO_EXCEPTION);

  EXPECT_TRUE(range->GetRangeForValue().IsNull());
  EXPECT_FALSE(GetDocument().HasRanges());
}

TEST_F(OpaqueRangeTest, GetRangeForValueNullAfterDisconnect) {
  SetBodyContent("<textarea>Hello World</textarea>");
  auto* textarea =
      To<HTMLTextAreaElement>(GetDocument().body()->firstElementChild());
  auto* range = textarea->createValueRange(0, 5, ASSERT_NO_EXCEPTION);

  range->disconnect();
  EXPECT_TRUE(range->GetRangeForValue().IsNull());
  EXPECT_FALSE(GetDocument().HasRanges());
}

TEST_F(OpaqueRangeTest, NoHighlightMarkersAfterDisconnect) {
  SetBodyContent("<input type='text' value='Hello'>");
  auto* input = To<HTMLInputElement>(GetDocument().body()->firstElementChild());
  auto* range = input->createValueRange(0, 5, ASSERT_NO_EXCEPTION);

  range->disconnect();
  DocumentMarkerVector markers = RegisterHighlightAndGetMarkers(range);
  EXPECT_EQ(markers.size(), 0u);
}

TEST_F(OpaqueRangeTest, NoHighlightMarkersAfterElementRemoval) {
  SetBodyContent("<input type='text' value='Hello'>");
  auto* input = To<HTMLInputElement>(GetDocument().body()->firstElementChild());
  auto* range = input->createValueRange(0, 5, ASSERT_NO_EXCEPTION);

  input->remove();
  DocumentMarkerVector markers = RegisterHighlightAndGetMarkers(range);
  EXPECT_EQ(markers.size(), 0u);
}

TEST_F(OpaqueRangeTest, HighlightMarkersMultipleRanges) {
  SetBodyContent("<input type='text' value='Hello World'>");
  auto* input = To<HTMLInputElement>(GetDocument().body()->firstElementChild());
  auto* range1 = input->createValueRange(0, 5, ASSERT_NO_EXCEPTION);
  auto* range2 = input->createValueRange(6, 11, ASSERT_NO_EXCEPTION);

  HeapVector<Member<AbstractRange>> ranges;
  ranges.push_back(range1);
  ranges.push_back(range2);
  auto* highlight = Highlight::Create(ranges);
  auto* registry = HighlightRegistry::From(*GetDocument().domWindow());
  registry->SetForTesting(AtomicString("multi-highlight"), highlight);
  UpdateAllLifecyclePhasesForTest();

  auto* inner_editor = input->InnerEditorElement();
  auto* text_node = DynamicTo<Text>(inner_editor->firstChild());
  DocumentMarkerVector markers = GetDocument().Markers().MarkersFor(
      *text_node, DocumentMarker::MarkerTypes::CustomHighlight());
  ASSERT_EQ(markers.size(), 2u);

  auto* marker1 = To<CustomHighlightMarker>(markers[0].Get());
  EXPECT_EQ(marker1->StartOffset(), 0u);
  EXPECT_EQ(marker1->EndOffset(), 5u);
  EXPECT_EQ(marker1->GetPseudoArgument(), AtomicString("multi-highlight"));

  auto* marker2 = To<CustomHighlightMarker>(markers[1].Get());
  EXPECT_EQ(marker2->StartOffset(), 6u);
  EXPECT_EQ(marker2->EndOffset(), 11u);
  EXPECT_EQ(marker2->GetPseudoArgument(), AtomicString("multi-highlight"));
}

TEST_F(OpaqueRangeTest, NoHighlightMarkersForEmptyValue) {
  SetBodyContent("<input type='text' value=''>");
  auto* input = To<HTMLInputElement>(GetDocument().body()->firstElementChild());
  auto* range = input->createValueRange(0, 0, ASSERT_NO_EXCEPTION);

  DocumentMarkerVector markers = RegisterHighlightAndGetMarkers(range);
  EXPECT_EQ(markers.size(), 0u);
}
}  // namespace blink
