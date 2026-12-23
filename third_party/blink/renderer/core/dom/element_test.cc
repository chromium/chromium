// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/dom/element.h"

#include <memory>

#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "components/viz/common/surfaces/tracked_element_rects.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/frame/user_activation_notification_type.mojom-shared.h"
#include "third_party/blink/public/web/web_plugin.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_scroll_container.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_scroll_into_view_options.h"
#include "third_party/blink/renderer/core/css/css_selector.h"
#include "third_party/blink/renderer/core/css/css_style_declaration.h"
#include "third_party/blink/renderer/core/dom/column_pseudo_element.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/dom_implementation.h"
#include "third_party/blink/renderer/core/dom/dom_token_list.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/dom/focusgroup_flags.h"
#include "third_party/blink/renderer/core/dom/id_target_observer.h"
#include "third_party/blink/renderer/core/dom/id_target_observer_registry.h"
#include "third_party/blink/renderer/core/dom/scroll_marker_group_pseudo_element.h"
#include "third_party/blink/renderer/core/dom/scroll_marker_pseudo_element.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/editing/testing/editing_test_base.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/exported/web_plugin_container_impl.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/visual_viewport.h"
#include "third_party/blink/renderer/core/geometry/dom_rect.h"
#include "third_party/blink/renderer/core/html/forms/html_select_element.h"
#include "third_party/blink/renderer/core/html/html_document.h"
#include "third_party/blink/renderer/core/html/html_html_element.h"
#include "third_party/blink/renderer/core/html/html_plugin_element.h"
#include "third_party/blink/renderer/core/layout/layout_box_model_object.h"
#include "third_party/blink/renderer/core/paint/paint_layer.h"
#include "third_party/blink/renderer/core/paint/paint_property_tree_printer.h"
#include "third_party/blink/renderer/core/style/computed_style_base_constants.h"
#include "third_party/blink/renderer/core/style/computed_style_constants.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/platform/bindings/dom_wrapper_world.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_forbidden_scope.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "ui/accessibility/ax_enums.mojom-blink.h"
#include "v8/include/v8-local-handle.h"

namespace blink {

class ElementTest : public EditingTestBase {
 private:
  ScopedFocusgroupForTest focusgroup_enabled{true};
};

TEST_F(ElementTest, ParserClassDataReuse) {
  GetDocument().SetParsingState(Document::kParsing);
  Vector<Attribute, kAttributePrealloc> attributes;
  attributes.emplace_back(html_names::kClassAttr,
                          AtomicString("alpha beta alpha"));
  Element* first = GetDocument().CreateElementForBinding(AtomicString("div"));
  Element* second = GetDocument().CreateElementForBinding(AtomicString("div"));
  first->ParserSetAttributes(attributes);
  second->ParserSetAttributes(attributes);
  ASSERT_TRUE(first->SharesSameElementData(*second));
  EXPECT_EQ(2u, second->ClassNames().size());
  EXPECT_EQ(AtomicString("alpha"), second->ClassNames()[0]);
  EXPECT_EQ(AtomicString("beta"), second->ClassNames()[1]);
  EXPECT_TRUE(second->CouldHaveClass(AtomicString("alpha")));
  EXPECT_TRUE(second->CouldHaveClass(AtomicString("beta")));
  EXPECT_TRUE(second->classList().contains(AtomicString("alpha")));

  GetDocument().body()->AppendChild(first);
  GetDocument().body()->AppendChild(second);
  second->setAttribute(html_names::kClassAttr, AtomicString("gamma"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(first->SharesSameElementData(*second));
  EXPECT_TRUE(second->ClassNames().Contains(AtomicString("gamma")));
  EXPECT_FALSE(second->ClassNames().Contains(AtomicString("alpha")));
  EXPECT_TRUE(first->ClassNames().Contains(AtomicString("alpha")));
  EXPECT_TRUE(GetDocument().body()->CouldHaveClass(AtomicString("gamma")));
  EXPECT_EQ(second,
            GetDocument().body()->QuerySelector(AtomicString(".gamma")));
}

TEST_F(ElementTest, ParserClassDataAfterCompatibilityModeChange) {
  GetDocument().SetCompatibilityMode(Document::kQuirksMode);
  GetDocument().SetParsingState(Document::kParsing);
  Vector<Attribute, kAttributePrealloc> attributes;
  attributes.emplace_back(html_names::kClassAttr, AtomicString("Alpha"));
  Element* first = GetDocument().CreateElementForBinding(AtomicString("div"));
  Element* second = GetDocument().CreateElementForBinding(AtomicString("div"));
  first->ParserSetAttributes(attributes);
  second->ParserSetAttributes(attributes);
  ASSERT_TRUE(first->SharesSameElementData(*second));
  ASSERT_TRUE(second->ClassNames().Contains(AtomicString("alpha")));
  EXPECT_TRUE(second->classList().contains(AtomicString("Alpha")));

  GetDocument().SetCompatibilityMode(Document::kNoQuirksMode);
  GetDocument().SetParsingState(Document::kParsing);
  Element* third = GetDocument().CreateElementForBinding(AtomicString("div"));
  third->ParserSetAttributes(attributes);
  ASSERT_TRUE(first->SharesSameElementData(*third));
  EXPECT_TRUE(third->ClassNames().Contains(AtomicString("Alpha")));
  EXPECT_FALSE(third->ClassNames().Contains(AtomicString("alpha")));
}

TEST_F(ElementTest, ClonedClassDataReuse) {
  Element* source = GetDocument().CreateElementForBinding(AtomicString("div"));
  source->setAttribute(html_names::kClassAttr, AtomicString("alpha beta"));
  Element* clone = To<Element>(source->cloneNode(false));
  ASSERT_TRUE(source->SharesSameElementData(*clone));
  EXPECT_TRUE(clone->ClassNames().Contains(AtomicString("alpha")));
  EXPECT_TRUE(clone->CouldHaveClass(AtomicString("alpha")));
  EXPECT_TRUE(clone->classList().contains(AtomicString("alpha")));
  clone->setAttribute(html_names::kClassAttr, AtomicString("gamma"));
  EXPECT_TRUE(source->ClassNames().Contains(AtomicString("alpha")));
  EXPECT_TRUE(clone->ClassNames().Contains(AtomicString("gamma")));
}

TEST_F(ElementTest, ClonedClassDataAfterCompatibilityModeChange) {
  Element* source = GetDocument().CreateElementForBinding(AtomicString("div"));
  source->setAttribute(html_names::kClassAttr, AtomicString("Alpha"));
  GetDocument().SetCompatibilityMode(Document::kQuirksMode);
  Element* clone = To<Element>(source->cloneNode(false));
  EXPECT_TRUE(clone->ClassNames().Contains(AtomicString("alpha")));
  EXPECT_FALSE(clone->ClassNames().Contains(AtomicString("Alpha")));
  EXPECT_TRUE(clone->CouldHaveClass(AtomicString("alpha")));

  GetDocument().SetCompatibilityMode(Document::kNoQuirksMode);
  Element* second_clone = To<Element>(clone->cloneNode(false));
  EXPECT_TRUE(second_clone->ClassNames().Contains(AtomicString("Alpha")));
  EXPECT_FALSE(second_clone->ClassNames().Contains(AtomicString("alpha")));
}

TEST_F(ElementTest, BloomFilterRemovalScansNonElementChildren) {
  SetBodyContent(R"HTML(
    <div>
      <span class="removed"></span>
      text
      <span class="remaining"></span>
    </div>
  )HTML");

  Element* parent = GetDocument().body()->firstElementChild();
  Element* removed = parent->firstElementChild();
  const AtomicString removed_class("removed");
  const AtomicString remaining_class("remaining");
  ASSERT_NE(Element::FilterForString(removed_class) &
                Element::FilterForString(remaining_class),
            Element::FilterForString(removed_class));

  parent->RemoveChild(removed);

  EXPECT_FALSE(parent->CouldHaveClass(removed_class));
  EXPECT_TRUE(parent->CouldHaveClass(remaining_class));
}

TEST_F(ElementTest, BloomFilterRemovalFindsMultipleElementChildren) {
  SetBodyContent(R"HTML(
    <div>
      <span class="removed"></span>
      text
      <span class="first"></span>
      text
      <span class="second"></span>
    </div>
  )HTML");

  Element* parent = GetDocument().body()->firstElementChild();
  Element* removed = parent->firstElementChild();
  const AtomicString first_class("first");
  const AtomicString second_class("second");
  ASSERT_NE(Element::FilterForString(first_class) &
                Element::FilterForString(second_class),
            Element::FilterForString(second_class));

  parent->RemoveChild(removed);

  EXPECT_TRUE(parent->CouldHaveClass(first_class));
  EXPECT_TRUE(parent->CouldHaveClass(second_class));
}

TEST_F(ElementTest, FocusableDesignMode) {
  Document& document = GetDocument();
  DCHECK(IsA<HTMLHtmlElement>(document.documentElement()));
  document.setDesignMode("on");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(document.documentElement()->IsFocusable())
      << "<html> with designMode=on should be focusable.";
}

TEST_F(ElementTest, FocusgroupLastFocusedStorageBasic) {
  Document& document = GetDocument();
  SetBodyContent(R"HTML(
    <div id='container' focusgroup="toolbar">
      <button id='a'>a</button>
      <button id='b'>b</button>
    </div>
  )HTML");

  Element* container = document.getElementById(AtomicString("container"));
  Element* a = document.getElementById(AtomicString("a"));
  Element* b = document.getElementById(AtomicString("b"));

  ASSERT_TRUE(container);
  ASSERT_TRUE(a);
  ASSERT_TRUE(b);

  EXPECT_EQ(nullptr, container->GetFocusgroupLastFocused());

  container->SetFocusgroupLastFocused(*a);
  EXPECT_EQ(a, container->GetFocusgroupLastFocused());

  container->SetFocusgroupLastFocused(*b);
  EXPECT_EQ(b, container->GetFocusgroupLastFocused());
}

TEST_F(ElementTest, FocusgroupLastFocusedUpdatedOnFocus) {
  Document& document = GetDocument();

  SetBodyContent(R"HTML(
    <div id='container' focusgroup="toolbar">
      <button id='a'>a</button>
      <button id='b'>b</button>
    </div>
  )HTML");

  Element* container = document.getElementById(AtomicString("container"));
  Element* a = document.getElementById(AtomicString("a"));
  Element* b = document.getElementById(AtomicString("b"));

  ASSERT_TRUE(container);
  ASSERT_TRUE(a);
  ASSERT_TRUE(b);

  // Initially, no last focused element should be stored.
  EXPECT_EQ(nullptr, container->GetFocusgroupLastFocused());

  // Focus on button 'a' - should update last focused.
  a->Focus();
  EXPECT_EQ(a, container->GetFocusgroupLastFocused());

  // Focus on button 'b' - should update last focused.
  b->Focus();
  EXPECT_EQ(b, container->GetFocusgroupLastFocused());

  // Focus back to button 'a' - should update last focused.
  a->Focus();
  EXPECT_EQ(a, container->GetFocusgroupLastFocused());
}

TEST_F(ElementTest, FocusgroupLastFocusedWeakReference) {
  Document& document = GetDocument();

  SetBodyContent(R"HTML(
    <div id='container' focusgroup="toolbar">
      <button>a</button>
    </div>
  )HTML");

  Element* container = document.getElementById(AtomicString("container"));
  ASSERT_TRUE(container);

  Element* button = document.CreateElementForBinding(AtomicString("button"));
  container->appendChild(button);

  // Set the last focused element.
  container->SetFocusgroupLastFocused(*button);
  EXPECT_EQ(button, container->GetFocusgroupLastFocused());

  // Remove the button from the tree.
  button->remove();
  button = nullptr;

  // Force garbage collection - the weak reference should allow collection.
  ThreadState::Current()->CollectAllGarbageForTesting(
      ThreadState::StackState::kNoHeapPointers);

  // The weak reference should now return nullptr since the element was garbage
  // collected.
  EXPECT_EQ(nullptr, container->GetFocusgroupLastFocused())
      << "WeakMember should not prevent garbage collection of removed elements";
}

TEST_F(ElementTest,
       GetBoundingClientRectCorrectForStickyElementsAfterInsertion) {
  Document& document = GetDocument();
  SetBodyContent(R"HTML(
    <style>body { margin: 0 }
    #scroller { overflow: scroll; height: 100px; width: 100px; }
    #sticky { height: 25px; position: sticky; top: 0; left: 25px; }
    #padding { height: 500px; width: 300px; }</style>
    <div id='scroller'><div id='writer'></div><div id='sticky'></div>
    <div id='padding'></div></div>
  )HTML");

  Element* scroller = document.getElementById(AtomicString("scroller"));
  Element* writer = document.getElementById(AtomicString("writer"));
  Element* sticky = document.getElementById(AtomicString("sticky"));

  ASSERT_TRUE(scroller);
  ASSERT_TRUE(writer);
  ASSERT_TRUE(sticky);

  scroller->scrollToForTesting(50.0, 200.0);

  // The sticky element should remain at (0, 25) relative to the viewport due to
  // the constraints.
  DOMRect* bounding_client_rect = sticky->GetBoundingClientRect();
  EXPECT_EQ(0, bounding_client_rect->top());
  EXPECT_EQ(25, bounding_client_rect->left());

  // Insert a new <div> above the sticky. This will dirty layout and invalidate
  // the sticky constraints.
  writer->SetInnerHTMLWithoutTrustedTypes(
      "<div style='height: 100px; width: 700px;'></div>");
  EXPECT_EQ(DocumentLifecycle::kVisualUpdatePending,
            document.Lifecycle().GetState());

  // Requesting the bounding client rect should cause both layout and
  // compositing inputs clean to be run, and the sticky result shouldn't change.
  bounding_client_rect = sticky->GetBoundingClientRect();
  EXPECT_EQ(DocumentLifecycle::kLayoutClean, document.Lifecycle().GetState());
  EXPECT_EQ(0, bounding_client_rect->top());
  EXPECT_EQ(25, bounding_client_rect->left());
}

TEST_F(ElementTest, OffsetTopAndLeftCorrectForStickyElementsAfterInsertion) {
  Document& document = GetDocument();
  SetBodyContent(R"HTML(
    <style>body { margin: 0 }
    #scroller { overflow: scroll; height: 100px; width: 100px; }
    #sticky { height: 25px; position: sticky; top: 0; left: 25px; }
    #padding { height: 500px; width: 300px; }</style>
    <div id='scroller'><div id='writer'></div><div id='sticky'></div>
    <div id='padding'></div></div>
  )HTML");

  Element* scroller = document.getElementById(AtomicString("scroller"));
  Element* writer = document.getElementById(AtomicString("writer"));
  Element* sticky = document.getElementById(AtomicString("sticky"));

  ASSERT_TRUE(scroller);
  ASSERT_TRUE(writer);
  ASSERT_TRUE(sticky);

  scroller->scrollToForTesting(50.0, 200.0);

  // The sticky element should be offset to stay at (0, 25) relative to the
  // viewport due to the constraints.
  EXPECT_EQ(scroller->scrollTop(), sticky->OffsetTop());
  EXPECT_EQ(scroller->scrollLeft() + 25, sticky->OffsetLeft());

  // Insert a new <div> above the sticky. This will dirty layout and invalidate
  // the sticky constraints.
  writer->SetInnerHTMLWithoutTrustedTypes(
      "<div style='height: 100px; width: 700px;'></div>");
  EXPECT_EQ(DocumentLifecycle::kVisualUpdatePending,
            document.Lifecycle().GetState());

  // Requesting either offset should cause both layout and compositing inputs
  // clean to be run, and the sticky result shouldn't change.
  EXPECT_EQ(scroller->scrollTop(), sticky->OffsetTop());
  EXPECT_EQ(DocumentLifecycle::kLayoutClean, document.Lifecycle().GetState());

  // Dirty layout again, since |OffsetTop| will have cleaned it.
  writer->SetInnerHTMLWithoutTrustedTypes(
      "<div style='height: 100px; width: 700px;'></div>");
  EXPECT_EQ(DocumentLifecycle::kVisualUpdatePending,
            document.Lifecycle().GetState());

  // Again requesting an offset should cause layout and compositing to be clean.
  EXPECT_EQ(scroller->scrollLeft() + 25, sticky->OffsetLeft());
  EXPECT_EQ(DocumentLifecycle::kLayoutClean, document.Lifecycle().GetState());
}

TEST_F(ElementTest, BoundsInWidgetCorrectForStickyElementsAfterInsertion) {
  Document& document = GetDocument();
  SetBodyContent(R"HTML(
    <style>body { margin: 0 }
    #scroller { overflow: scroll; height: 100px; width: 100px; }
    #sticky { height: 25px; position: sticky; top: 0; left: 25px; }
    #padding { height: 500px; width: 300px; }</style>
    <div id='scroller'><div id='writer'></div><div id='sticky'></div>
    <div id='padding'></div></div>
  )HTML");

  Element* scroller = document.getElementById(AtomicString("scroller"));
  Element* writer = document.getElementById(AtomicString("writer"));
  Element* sticky = document.getElementById(AtomicString("sticky"));

  ASSERT_TRUE(scroller);
  ASSERT_TRUE(writer);
  ASSERT_TRUE(sticky);

  scroller->scrollToForTesting(50.0, 200.0);

  // The sticky element should remain at (0, 25) relative to the viewport due to
  // the constraints.
  gfx::Rect bounds_in_viewport = sticky->BoundsInWidget();
  EXPECT_EQ(0, bounds_in_viewport.y());
  EXPECT_EQ(25, bounds_in_viewport.x());

  // Insert a new <div> above the sticky. This will dirty layout and invalidate
  // the sticky constraints.
  writer->SetInnerHTMLWithoutTrustedTypes(
      "<div style='height: 100px; width: 700px;'></div>");
  EXPECT_EQ(DocumentLifecycle::kVisualUpdatePending,
            document.Lifecycle().GetState());

  // Requesting the bounds in viewport should cause both layout and compositing
  // inputs clean to be run, and the sticky result shouldn't change.
  bounds_in_viewport = sticky->BoundsInWidget();
  EXPECT_EQ(DocumentLifecycle::kLayoutClean, document.Lifecycle().GetState());
  EXPECT_EQ(0, bounds_in_viewport.y());
  EXPECT_EQ(25, bounds_in_viewport.x());
}

TEST_F(ElementTest, OutlineRectsIncludesImgChildren) {
  Document& document = GetDocument();
  SetBodyContent(R"HTML(
    <a id='link' href=''><img id='image' width='220' height='147'></a>
  )HTML");

  Element* a = document.getElementById(AtomicString("link"));
  Element* img = document.getElementById(AtomicString("image"));

  ASSERT_TRUE(a);
  ASSERT_TRUE(img);

  // The a element should include the image in computing its bounds.
  gfx::Rect img_bounds_in_viewport = img->BoundsInWidget();
  EXPECT_EQ(220, img_bounds_in_viewport.width());
  EXPECT_EQ(147, img_bounds_in_viewport.height());

  Vector<gfx::Rect> a_outline_rects = a->OutlineRectsInWidget();
  EXPECT_EQ(2u, a_outline_rects.size());

  gfx::Rect a_outline_rect;
  for (auto& r : a_outline_rects)
    a_outline_rect.Union(r);

  EXPECT_EQ(img_bounds_in_viewport.width(), a_outline_rect.width());
  EXPECT_EQ(img_bounds_in_viewport.height(), a_outline_rect.height());
}

TEST_F(ElementTest, GetElementsByClassNameCrash) {
  // Test for a crash in NodeListsNodeData::AddCache().
  GetDocument().SetCompatibilityMode(Document::kQuirksMode);
  ASSERT_TRUE(GetDocument().InQuirksMode());
  GetDocument().body()->getElementsByClassName(AtomicString("ABC DEF"));
  GetDocument().body()->getElementsByClassName(AtomicString("ABC DEF"));
  // The test passes if no crash happens.
}

TEST_F(ElementTest, GetBoundingClientRectForSVG) {
  Document& document = GetDocument();
  SetBodyContent(R"HTML(
    <style>body { margin: 0 }</style>
    <svg width='500' height='500'>
      <rect id='rect' x='10' y='100' width='100' height='71'/>
      <rect id='stroke' x='10' y='100' width='100' height='71'
          stroke-width='7'/>
      <rect id='stroke_transformed' x='10' y='100' width='100' height='71'
          stroke-width='7' transform='translate(3, 5)'/>
      <foreignObject id='foreign' x='10' y='100' width='100' height='71'/>
      <foreignObject id='foreign_transformed' transform='translate(3, 5)'
          x='10' y='100' width='100' height='71'/>
      <svg id='svg' x='10' y='100'>
        <rect width='100' height='71'/>
      </svg>
      <svg id='svg_stroke' x='10' y='100'>
        <rect width='100' height='71' stroke-width='7'/>
      </svg>
    </svg>
  )HTML");

  Element* rect = document.getElementById(AtomicString("rect"));
  DOMRect* rect_bounding_client_rect = rect->GetBoundingClientRect();
  EXPECT_EQ(10, rect_bounding_client_rect->left());
  EXPECT_EQ(100, rect_bounding_client_rect->top());
  EXPECT_EQ(100, rect_bounding_client_rect->width());
  EXPECT_EQ(71, rect_bounding_client_rect->height());
  EXPECT_EQ(gfx::Rect(10, 100, 100, 71), rect->BoundsInWidget());

  // TODO(pdr): Should we should be excluding the stroke (here, and below)?
  // See: https://github.com/w3c/svgwg/issues/339 and Element::ClientQuads.
  Element* stroke = document.getElementById(AtomicString("stroke"));
  DOMRect* stroke_bounding_client_rect = stroke->GetBoundingClientRect();
  EXPECT_EQ(10, stroke_bounding_client_rect->left());
  EXPECT_EQ(100, stroke_bounding_client_rect->top());
  EXPECT_EQ(100, stroke_bounding_client_rect->width());
  EXPECT_EQ(71, stroke_bounding_client_rect->height());
  // TODO(pdr): BoundsInWidget is not web exposed and should include
  // stroke.
  EXPECT_EQ(gfx::Rect(10, 100, 100, 71), stroke->BoundsInWidget());

  Element* stroke_transformed =
      document.getElementById(AtomicString("stroke_transformed"));
  DOMRect* stroke_transformedbounding_client_rect =
      stroke_transformed->GetBoundingClientRect();
  EXPECT_EQ(13, stroke_transformedbounding_client_rect->left());
  EXPECT_EQ(105, stroke_transformedbounding_client_rect->top());
  EXPECT_EQ(100, stroke_transformedbounding_client_rect->width());
  EXPECT_EQ(71, stroke_transformedbounding_client_rect->height());
  // TODO(pdr): BoundsInWidget is not web exposed and should include
  // stroke.
  EXPECT_EQ(gfx::Rect(13, 105, 100, 71), stroke_transformed->BoundsInWidget());

  Element* foreign = document.getElementById(AtomicString("foreign"));
  DOMRect* foreign_bounding_client_rect = foreign->GetBoundingClientRect();
  EXPECT_EQ(10, foreign_bounding_client_rect->left());
  EXPECT_EQ(100, foreign_bounding_client_rect->top());
  EXPECT_EQ(100, foreign_bounding_client_rect->width());
  EXPECT_EQ(71, foreign_bounding_client_rect->height());
  EXPECT_EQ(gfx::Rect(10, 100, 100, 71), foreign->BoundsInWidget());

  Element* foreign_transformed =
      document.getElementById(AtomicString("foreign_transformed"));
  DOMRect* foreign_transformed_bounding_client_rect =
      foreign_transformed->GetBoundingClientRect();
  EXPECT_EQ(13, foreign_transformed_bounding_client_rect->left());
  EXPECT_EQ(105, foreign_transformed_bounding_client_rect->top());
  EXPECT_EQ(100, foreign_transformed_bounding_client_rect->width());
  EXPECT_EQ(71, foreign_transformed_bounding_client_rect->height());
  EXPECT_EQ(gfx::Rect(13, 105, 100, 71), foreign_transformed->BoundsInWidget());

  Element* svg = document.getElementById(AtomicString("svg"));
  DOMRect* svg_bounding_client_rect = svg->GetBoundingClientRect();
  EXPECT_EQ(10, svg_bounding_client_rect->left());
  EXPECT_EQ(100, svg_bounding_client_rect->top());
  EXPECT_EQ(100, svg_bounding_client_rect->width());
  EXPECT_EQ(71, svg_bounding_client_rect->height());
  EXPECT_EQ(gfx::Rect(10, 100, 100, 71), svg->BoundsInWidget());

  Element* svg_stroke = document.getElementById(AtomicString("svg_stroke"));
  DOMRect* svg_stroke_bounding_client_rect =
      svg_stroke->GetBoundingClientRect();
  EXPECT_EQ(10, svg_stroke_bounding_client_rect->left());
  EXPECT_EQ(100, svg_stroke_bounding_client_rect->top());
  EXPECT_EQ(100, svg_stroke_bounding_client_rect->width());
  EXPECT_EQ(71, svg_stroke_bounding_client_rect->height());
  // TODO(pdr): BoundsInWidget is not web exposed and should include
  // stroke.
  EXPECT_EQ(gfx::Rect(10, 100, 100, 71), svg_stroke->BoundsInWidget());
}

TEST_F(ElementTest, PartAttribute) {
  Document& document = GetDocument();
  SetBodyContent(R"HTML(
    <span id='has_one_part' part='partname'></span>
    <span id='has_two_parts' part='partname1 partname2'></span>
    <span id='has_no_part'></span>
  )HTML");

  Element* has_one_part = document.getElementById(AtomicString("has_one_part"));
  Element* has_two_parts =
      document.getElementById(AtomicString("has_two_parts"));
  Element* has_no_part = document.getElementById(AtomicString("has_no_part"));

  ASSERT_TRUE(has_no_part);
  ASSERT_TRUE(has_one_part);
  ASSERT_TRUE(has_two_parts);

  {
    EXPECT_TRUE(has_one_part->HasPart());
    const DOMTokenList* part = has_one_part->GetPart();
    ASSERT_TRUE(part);
    ASSERT_EQ(1UL, part->length());
    ASSERT_EQ("partname", part->value());
  }

  {
    EXPECT_TRUE(has_two_parts->HasPart());
    const DOMTokenList* part = has_two_parts->GetPart();
    ASSERT_TRUE(part);
    ASSERT_EQ(2UL, part->length());
    ASSERT_EQ("partname1 partname2", part->value());
  }

  {
    EXPECT_FALSE(has_no_part->HasPart());
    EXPECT_FALSE(has_no_part->GetPart());

    // Calling the DOM API should force creation of an empty DOMTokenList.
    const DOMTokenList& part = has_no_part->part();
    EXPECT_FALSE(has_no_part->HasPart());
    EXPECT_EQ(&part, has_no_part->GetPart());

    // Now update the attribute value and make sure it's reflected.
    has_no_part->setAttribute(AtomicString("part"), AtomicString("partname"));
    ASSERT_EQ(1UL, part.length());
    ASSERT_EQ("partname", part.value());
  }
}

TEST_F(ElementTest, ExportpartsAttribute) {
  Document& document = GetDocument();
  SetBodyContent(R"HTML(
    <span id='has_one_mapping' exportparts='partname1: partname2'></span>
    <span id='has_two_mappings' exportparts='partname1: partname2, partname3: partname4'></span>
    <span id='has_no_mapping'></span>
  )HTML");

  Element* has_one_mapping =
      document.getElementById(AtomicString("has_one_mapping"));
  Element* has_two_mappings =
      document.getElementById(AtomicString("has_two_mappings"));
  Element* has_no_mapping =
      document.getElementById(AtomicString("has_no_mapping"));

  ASSERT_TRUE(has_no_mapping);
  ASSERT_TRUE(has_one_mapping);
  ASSERT_TRUE(has_two_mappings);

  {
    EXPECT_TRUE(has_one_mapping->HasPartNamesMap());
    const NamesMap* part_names_map = has_one_mapping->PartNamesMap();
    ASSERT_TRUE(part_names_map);
    ASSERT_EQ(1UL, part_names_map->size());
    ASSERT_EQ(
        "partname2",
        part_names_map->Get(AtomicString("partname1"))->SerializeToString());
  }

  {
    EXPECT_TRUE(has_two_mappings->HasPartNamesMap());
    const NamesMap* part_names_map = has_two_mappings->PartNamesMap();
    ASSERT_TRUE(part_names_map);
    ASSERT_EQ(2UL, part_names_map->size());
    ASSERT_EQ(
        "partname2",
        part_names_map->Get(AtomicString("partname1"))->SerializeToString());
    ASSERT_EQ(
        "partname4",
        part_names_map->Get(AtomicString("partname3"))->SerializeToString());
  }

  {
    EXPECT_FALSE(has_no_mapping->HasPartNamesMap());
    EXPECT_FALSE(has_no_mapping->PartNamesMap());

    // Now update the attribute value and make sure it's reflected.
    has_no_mapping->setAttribute(AtomicString("exportparts"),
                                 AtomicString("partname1: partname2"));
    const NamesMap* part_names_map = has_no_mapping->PartNamesMap();
    ASSERT_TRUE(part_names_map);
    ASSERT_EQ(1UL, part_names_map->size());
    ASSERT_EQ(
        "partname2",
        part_names_map->Get(AtomicString("partname1"))->SerializeToString());
  }
}

TEST_F(ElementTest, OptionElementDisplayNoneComputedStyle) {
  Document& document = GetDocument();
  SetBodyContent(R"HTML(
    <optgroup id=group style='display:none'></optgroup>
    <option id=option style='display:none'></option>
    <div style='display:none'>
      <optgroup id=inner-group></optgroup>
      <option id=inner-option></option>
    </div>
  )HTML");

  EXPECT_FALSE(
      document.getElementById(AtomicString("group"))->GetComputedStyle());
  EXPECT_FALSE(
      document.getElementById(AtomicString("option"))->GetComputedStyle());
  EXPECT_FALSE(
      document.getElementById(AtomicString("inner-group"))->GetComputedStyle());
  EXPECT_FALSE(document.getElementById(AtomicString("inner-option"))
                   ->GetComputedStyle());
}

// A fake plugin which will assert that script is forbidden in Destroy.
class ScriptOnDestroyPlugin : public GarbageCollected<ScriptOnDestroyPlugin>,
                              public WebPlugin {
 public:
  bool Initialize(WebPluginContainer* container) override {
    container_ = container;
    return true;
  }
  void Destroy() override {
    destroy_called_ = true;
    ASSERT_TRUE(ScriptForbiddenScope::IsScriptForbidden());
  }
  WebPluginContainer* Container() const override { return container_; }

  void UpdateAllLifecyclePhases(DocumentUpdateReason) override {}
  void Paint(cc::PaintCanvas*, const gfx::Rect&) override {}
  void UpdateGeometry(const gfx::Rect&,
                      const gfx::Rect&,
                      const gfx::Rect&,
                      bool) override {}
  void UpdateFocus(bool, mojom::blink::FocusType) override {}
  void UpdateVisibility(bool) override {}
  WebInputEventResult HandleInputEvent(const WebCoalescedInputEvent&,
                                       ui::Cursor*) override {
    return {};
  }
  void DidReceiveResponse(const WebURLResponse&) override {}
  void DidReceiveData(base::span<const char> data) override {}
  void DidFinishLoading() override {}
  void DidFailLoading(const WebURLError&) override {}

  void Trace(Visitor*) const {}

  bool DestroyCalled() const { return destroy_called_; }

 private:
  raw_ptr<WebPluginContainer, DanglingUntriaged> container_;
  bool destroy_called_ = false;
};

TEST_F(ElementTest, CreateAndAttachShadowRootForbidsScriptDuringPluginDispose) {
  Document& document = GetDocument();
  SetBodyContent(R"HTML(
    <div id=target>
      <embed id=plugin type=application/x-blink-text-plugin></embed>
    </div>
  )HTML");

  // Set the plugin element up to have the ScriptOnDestroy plugin.
  auto* plugin_element = DynamicTo<HTMLPlugInElement>(
      document.getElementById(AtomicString("plugin")));
  ASSERT_TRUE(plugin_element);

  auto* plugin = MakeGarbageCollected<ScriptOnDestroyPlugin>();
  auto* plugin_container =
      MakeGarbageCollected<WebPluginContainerImpl>(*plugin_element, plugin);
  plugin->Initialize(plugin_container);
  plugin_element->SetEmbeddedContentView(plugin_container);

  // Now create a shadow root on target, which should cause the plugin to be
  // destroyed. Test passes if we pass the script forbidden check in the plugin.
  auto* target = document.getElementById(AtomicString("target"));
  target->CreateUserAgentShadowRoot();
  ASSERT_TRUE(plugin->DestroyCalled());
}

TEST_F(ElementTest, ParentComputedStyleForDocumentElement) {
  UpdateAllLifecyclePhasesForTest();

  Element* document_element = GetDocument().documentElement();
  ASSERT_TRUE(document_element);
  EXPECT_FALSE(document_element->ParentComputedStyle());
}

TEST_F(ElementTest, IsFocusableForInertInContentVisibility) {
  InsertStyleElement("div { content-visibility: auto; margin-top: -999px }");
  SetBodyContent("<div><p id='target' tabindex='-1'></p></div>");

  // IsFocusable() lays out the element to provide the correct answer.
  Element* target = GetElementById("target");
  ASSERT_EQ(target->GetLayoutObject(), nullptr);
  ASSERT_TRUE(target->IsFocusable());
  ASSERT_NE(target->GetLayoutObject(), nullptr);

  // Mark the element as inert. Due to content-visibility, the LayoutObject
  // will still think that it's not inert.
  target->SetBooleanAttribute(html_names::kInertAttr, true);
  ASSERT_FALSE(target->GetLayoutObject()->Style().IsInert());

  // IsFocusable() should update the LayoutObject and notice that it's inert.
  ASSERT_FALSE(target->IsFocusable());
  ASSERT_TRUE(target->GetLayoutObject()->Style().IsInert());
}

TEST_F(ElementTest, ParseFocusgroupAttrDefaultValuesWhenEmptyValue) {
  Document& document = GetDocument();
  SetBodyContent(R"HTML(
    <div id=not_fg></div>
    <div id=fg_empty focusgroup></div>
    <div id=fg_toolbar focusgroup="toolbar"></div>
  )HTML");

  // We use this as a "control" to validate that not all elements are treated as
  // Focusgroups.
  auto* not_fg = document.getElementById(AtomicString("not_fg"));
  ASSERT_TRUE(not_fg);

  EXPECT_EQ(
      not_fg->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kNoBehavior, FocusgroupFlags::kNone));

  // Empty focusgroup attribute should be invalid (requires behavior token)
  auto* fg_empty = document.getElementById(AtomicString("fg_empty"));
  ASSERT_TRUE(fg_empty);

  EXPECT_EQ(
      fg_empty->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kNoBehavior, FocusgroupFlags::kNone));

  // Toolbar behavior with default inline axis.
  auto* fg_toolbar = document.getElementById(AtomicString("fg_toolbar"));
  ASSERT_TRUE(fg_toolbar);

  EXPECT_EQ(
      fg_toolbar->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kToolbar, FocusgroupFlags::kInline));
}

TEST_F(ElementTest, ParseFocusgroupAttrSupportedAxesAreValid) {
  Document& document = GetDocument();
  SetBodyContent(R"HTML(
    <div id=fg1 focusgroup="toolbar inline"></div>
    <div id=fg2 focusgroup="tablist block"></div>
    <div id=fg3 focusgroup="listbox">
      <div id=fg3_a focusgroup="menu inline"></div>
      <div id=fg3_b focusgroup="menubar block">
        <div id=fg3_b_1 focusgroup="radiogroup"></div>
      </div>
    </div>
  )HTML");

  // 1. Only inline should be supported.
  auto* fg1 = document.getElementById(AtomicString("fg1"));
  ASSERT_TRUE(fg1);

  EXPECT_EQ(
      fg1->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kToolbar, FocusgroupFlags::kInline));

  // 2. Only block should be supported; tablist default wrap applies in block.
  auto* fg2 = document.getElementById(AtomicString("fg2"));
  EXPECT_TRUE(fg2);

  EXPECT_EQ(
      fg2->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kTablist,
                     FocusgroupFlags::kBlock | FocusgroupFlags::kWrapBlock));

  // 3. Listbox defaults to block axis only.
  auto* fg3 = document.getElementById(AtomicString("fg3"));
  ASSERT_TRUE(fg3);

  EXPECT_EQ(
      fg3->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kListbox, FocusgroupFlags::kBlock));

  // 4. Only support inline because it's specified; menu default wrap in inline.
  auto* fg3_a = document.getElementById(AtomicString("fg3_a"));
  ASSERT_TRUE(fg3_a);

  EXPECT_EQ(
      fg3_a->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kMenu,
                     FocusgroupFlags::kInline | FocusgroupFlags::kWrapInline));

  // 5. Only support block because it's specified; menubar default wrap in
  // block.
  auto* fg3_b = document.getElementById(AtomicString("fg3_b"));
  ASSERT_TRUE(fg3_b);

  EXPECT_EQ(
      fg3_b->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kMenubar,
                     FocusgroupFlags::kBlock | FocusgroupFlags::kWrapBlock));

  // 6. Radiogroup defaults to both axes with wrap.
  auto* fg3_b_1 = document.getElementById(AtomicString("fg3_b_1"));
  ASSERT_TRUE(fg3_b_1);

  EXPECT_EQ(fg3_b_1->GetFocusgroupData(),
            FocusgroupData(FocusgroupBehavior::kRadiogroup,
                           FocusgroupFlags::kInline | FocusgroupFlags::kBlock |
                               FocusgroupFlags::kWrapInline |
                               FocusgroupFlags::kWrapBlock));
}

TEST_F(ElementTest, ParseFocusgroupAttrWrapIgnoredInDescendantsWithoutOwnWrap) {
  Document& document = GetDocument();
  SetBodyContent(R"HTML(
    <div id=fg1 focusgroup="toolbar">
      <div id=fg2 focusgroup="toolbar inline wrap"></div>
      <div id=fg3 focusgroup="toolbar block wrap"></div>
      <div id=fg4 focusgroup="toolbar wrap"></div>
    </div>
    <div id=fg5 focusgroup="toolbar inline">
      <div id=fg6 focusgroup="toolbar inline wrap"></div>
      <div id=fg7 focusgroup="toolbar block wrap"></div>
      <div id=fg8 focusgroup="toolbar wrap"></div>
    </div>
    <div id=fg9 focusgroup="toolbar block">
      <div id=fg10 focusgroup="toolbar inline wrap"></div>
      <div id=fg11 focusgroup="toolbar block wrap"></div>
      <div id=fg12 focusgroup="toolbar wrap"></div>
    </div>
  )HTML");

  auto* fg1 = document.getElementById(AtomicString("fg1"));
  auto* fg2 = document.getElementById(AtomicString("fg2"));
  auto* fg3 = document.getElementById(AtomicString("fg3"));
  auto* fg4 = document.getElementById(AtomicString("fg4"));
  auto* fg5 = document.getElementById(AtomicString("fg5"));
  auto* fg6 = document.getElementById(AtomicString("fg6"));
  auto* fg7 = document.getElementById(AtomicString("fg7"));
  auto* fg8 = document.getElementById(AtomicString("fg8"));
  auto* fg9 = document.getElementById(AtomicString("fg9"));
  auto* fg10 = document.getElementById(AtomicString("fg10"));
  auto* fg11 = document.getElementById(AtomicString("fg11"));
  auto* fg12 = document.getElementById(AtomicString("fg12"));
  ASSERT_TRUE(fg1);
  ASSERT_TRUE(fg2);
  ASSERT_TRUE(fg3);
  ASSERT_TRUE(fg4);
  ASSERT_TRUE(fg5);
  ASSERT_TRUE(fg6);
  ASSERT_TRUE(fg7);
  ASSERT_TRUE(fg8);
  ASSERT_TRUE(fg9);
  ASSERT_TRUE(fg10);
  ASSERT_TRUE(fg11);
  ASSERT_TRUE(fg12);

  // Parent supports inline (toolbar default) with no wrap.
  EXPECT_EQ(
      fg1->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kToolbar, FocusgroupFlags::kInline));

  EXPECT_EQ(
      fg2->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kToolbar,
                     FocusgroupFlags::kInline | FocusgroupFlags::kWrapInline));

  EXPECT_EQ(
      fg3->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kToolbar,
                     FocusgroupFlags::kBlock | FocusgroupFlags::kWrapBlock));

  // Toolbar wrap with no explicit axis: toolbar default inline + wrap-inline.
  EXPECT_EQ(
      fg4->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kToolbar,
                     FocusgroupFlags::kInline | FocusgroupFlags::kWrapInline));

  // Parent supports only inline axis - children inherit this restriction
  EXPECT_EQ(
      fg5->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kToolbar, FocusgroupFlags::kInline));

  EXPECT_EQ(
      fg6->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kToolbar,
                     FocusgroupFlags::kInline | FocusgroupFlags::kWrapInline));

  EXPECT_EQ(
      fg7->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kToolbar,
                     FocusgroupFlags::kBlock | FocusgroupFlags::kWrapBlock));

  // Toolbar wrap with no explicit axis: toolbar default inline + wrap-inline.
  EXPECT_EQ(
      fg8->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kToolbar,
                     FocusgroupFlags::kInline | FocusgroupFlags::kWrapInline));

  // Parent supports only block axis - children inherit this restriction
  EXPECT_EQ(
      fg9->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kToolbar, FocusgroupFlags::kBlock));

  EXPECT_EQ(
      fg10->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kToolbar,
                     FocusgroupFlags::kInline | FocusgroupFlags::kWrapInline));

  EXPECT_EQ(
      fg11->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kToolbar,
                     FocusgroupFlags::kBlock | FocusgroupFlags::kWrapBlock));

  // Toolbar wrap with no explicit axis: toolbar default inline + wrap-inline.
  EXPECT_EQ(
      fg12->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kToolbar,
                     FocusgroupFlags::kInline | FocusgroupFlags::kWrapInline));
}

TEST_F(ElementTest, ParseFocusgroupAttrGrid) {
  ScopedFocusgroupV2ForTest v2_enabled{true};
  Document& document = GetDocument();
  SetBodyContent(R"HTML(
    <!-- Not an error, since an author might provide the table structure in CSS. -->
    <div id=e1 focusgroup=grid></div>
    <table id=e2 focusgroup=grid></table>
    <table id=e3 focusgroup="grid wrap"></table>
    <table id=e4 focusgroup="grid rowwrap"></table>
    <table id=e5 focusgroup="grid colwrap"></table>
    <table id=e6 focusgroup="grid rowwrap colwrap"></table>
    <table id=e7 focusgroup="grid flow"></table>
    <table id=e8 focusgroup="grid rowflow"></table>
    <table id=e9 focusgroup="grid colflow"></table>
    <table id=e10 focusgroup="grid rowflow colflow"></table>
    <table id=e11 focusgroup="grid rowwrap rowflow"></table>
    <table id=e12 focusgroup="grid rowwrap colflow"></table>
    <table id=e13 focusgroup="grid colwrap colflow"></table>
    <table id=e14 focusgroup="grid colwrap rowflow"></table>
    <div id=e16 focusgroup="grid manual noitemcontrols"></div>
    <table focusgroup=grid></table>
    <div id=e15 focusgroup="flow"></div> <!-- Error -->
  )HTML");

  auto* e1 = document.getElementById(AtomicString("e1"));
  auto* e2 = document.getElementById(AtomicString("e2"));
  auto* e3 = document.getElementById(AtomicString("e3"));
  auto* e4 = document.getElementById(AtomicString("e4"));
  auto* e5 = document.getElementById(AtomicString("e5"));
  auto* e6 = document.getElementById(AtomicString("e6"));
  auto* e7 = document.getElementById(AtomicString("e7"));
  auto* e8 = document.getElementById(AtomicString("e8"));
  auto* e9 = document.getElementById(AtomicString("e9"));
  auto* e10 = document.getElementById(AtomicString("e10"));
  auto* e11 = document.getElementById(AtomicString("e11"));
  auto* e12 = document.getElementById(AtomicString("e12"));
  auto* e13 = document.getElementById(AtomicString("e13"));
  auto* e14 = document.getElementById(AtomicString("e14"));
  auto* e15 = document.getElementById(AtomicString("e15"));
  auto* e16 = document.getElementById(AtomicString("e16"));
  ASSERT_TRUE(e1);
  ASSERT_TRUE(e2);
  ASSERT_TRUE(e3);
  ASSERT_TRUE(e4);
  ASSERT_TRUE(e5);
  ASSERT_TRUE(e6);
  ASSERT_TRUE(e7);
  ASSERT_TRUE(e8);
  ASSERT_TRUE(e9);
  ASSERT_TRUE(e10);
  ASSERT_TRUE(e11);
  ASSERT_TRUE(e12);
  ASSERT_TRUE(e13);
  ASSERT_TRUE(e14);
  ASSERT_TRUE(e15);
  ASSERT_TRUE(e16);

  FocusgroupData e1_data = e1->GetFocusgroupData();
  FocusgroupData e2_data = e2->GetFocusgroupData();
  FocusgroupData e3_data = e3->GetFocusgroupData();
  FocusgroupData e4_data = e4->GetFocusgroupData();
  FocusgroupData e5_data = e5->GetFocusgroupData();
  FocusgroupData e6_data = e6->GetFocusgroupData();
  FocusgroupData e7_data = e7->GetFocusgroupData();
  FocusgroupData e8_data = e8->GetFocusgroupData();
  FocusgroupData e9_data = e9->GetFocusgroupData();
  FocusgroupData e10_data = e10->GetFocusgroupData();
  FocusgroupData e11_data = e11->GetFocusgroupData();
  FocusgroupData e12_data = e12->GetFocusgroupData();
  FocusgroupData e13_data = e13->GetFocusgroupData();
  FocusgroupData e14_data = e14->GetFocusgroupData();
  FocusgroupData e15_data = e15->GetFocusgroupData();
  FocusgroupData e16_data = e16->GetFocusgroupData();

  EXPECT_EQ(e1_data, FocusgroupData(FocusgroupBehavior::kGrid,
                                    FocusgroupFlags::kItemControls));
  EXPECT_EQ(e2_data, FocusgroupData(FocusgroupBehavior::kGrid,
                                    FocusgroupFlags::kItemControls));
  EXPECT_EQ(e3_data, FocusgroupData(FocusgroupBehavior::kGrid,
                                    FocusgroupFlags::kWrapInline |
                                        FocusgroupFlags::kWrapBlock |
                                        FocusgroupFlags::kItemControls));
  EXPECT_EQ(e4_data, FocusgroupData(FocusgroupBehavior::kGrid,
                                    FocusgroupFlags::kWrapInline |
                                        FocusgroupFlags::kItemControls));
  EXPECT_EQ(e5_data, FocusgroupData(FocusgroupBehavior::kGrid,
                                    FocusgroupFlags::kWrapBlock |
                                        FocusgroupFlags::kItemControls));
  EXPECT_EQ(e6_data, FocusgroupData(FocusgroupBehavior::kGrid,
                                    FocusgroupFlags::kWrapInline |
                                        FocusgroupFlags::kWrapBlock |
                                        FocusgroupFlags::kItemControls));
  EXPECT_EQ(e7_data, FocusgroupData(FocusgroupBehavior::kGrid,
                                    FocusgroupFlags::kRowFlow |
                                        FocusgroupFlags::kColFlow |
                                        FocusgroupFlags::kItemControls));
  EXPECT_EQ(e8_data, FocusgroupData(FocusgroupBehavior::kGrid,
                                    FocusgroupFlags::kRowFlow |
                                        FocusgroupFlags::kItemControls));
  EXPECT_EQ(e9_data, FocusgroupData(FocusgroupBehavior::kGrid,
                                    FocusgroupFlags::kColFlow |
                                        FocusgroupFlags::kItemControls));
  EXPECT_EQ(e10_data, FocusgroupData(FocusgroupBehavior::kGrid,
                                     FocusgroupFlags::kRowFlow |
                                         FocusgroupFlags::kColFlow |
                                         FocusgroupFlags::kItemControls));
  // Conflicting modifiers fall back to a hard edge (non-wrapping) only on that
  // axis.
  EXPECT_EQ(e11_data, FocusgroupData(FocusgroupBehavior::kGrid,
                                     FocusgroupFlags::kItemControls));
  EXPECT_EQ(e12_data, FocusgroupData(FocusgroupBehavior::kGrid,
                                     FocusgroupFlags::kWrapInline |
                                         FocusgroupFlags::kColFlow |
                                         FocusgroupFlags::kItemControls));
  EXPECT_EQ(e13_data, FocusgroupData(FocusgroupBehavior::kGrid,
                                     FocusgroupFlags::kItemControls));
  EXPECT_EQ(e14_data, FocusgroupData(FocusgroupBehavior::kGrid,
                                     FocusgroupFlags::kWrapBlock |
                                         FocusgroupFlags::kRowFlow |
                                         FocusgroupFlags::kItemControls));
  // e15 should be invalid since "flow" isn't a behavior token
  EXPECT_EQ(e15_data, FocusgroupData(FocusgroupBehavior::kNoBehavior,
                                     FocusgroupFlags::kNone));
  EXPECT_EQ(e16_data, FocusgroupData(FocusgroupBehavior::kGrid,
                                     FocusgroupFlags::kManual));
}

TEST_F(ElementTest, ParseFocusgroupAttrOptOutNone) {
  Document& document = GetDocument();
  SetBodyContent(R"HTML(
    <div id=a focusgroup=none></div>
    <div id=b focusgroup="none inline"></div>
    <div id=c focusgroup="toolbar"></div>
  )HTML");

  auto* a = document.getElementById(AtomicString("a"));
  auto* b = document.getElementById(AtomicString("b"));
  auto* c = document.getElementById(AtomicString("c"));
  ASSERT_TRUE(a);
  ASSERT_TRUE(b);
  ASSERT_TRUE(c);

  EXPECT_EQ(a->GetFocusgroupData(), FocusgroupData(FocusgroupBehavior::kOptOut,
                                                   FocusgroupFlags::kNone));
  EXPECT_FALSE(focusgroup::IsActualFocusgroup(a->GetFocusgroupData()));

  // 'none' combined with other tokens should still opt-out (others ignored).
  EXPECT_EQ(b->GetFocusgroupData(), FocusgroupData(FocusgroupBehavior::kOptOut,
                                                   FocusgroupFlags::kNone));
  EXPECT_FALSE(focusgroup::IsActualFocusgroup(b->GetFocusgroupData()));

  EXPECT_TRUE(focusgroup::IsActualFocusgroup(c->GetFocusgroupData()));
  EXPECT_NE(c->GetFocusgroupData().behavior, FocusgroupBehavior::kNoBehavior);
}

TEST_F(ElementTest, ParseFocusgroupAttrNoMemoryToken) {
  Document& document = GetDocument();
  SetBodyContent(R"HTML(
    <div id=a focusgroup="toolbar nomemory"></div>
    <div id=b focusgroup="listbox inline nomemory"></div>
  )HTML");

  auto* a = document.getElementById(AtomicString("a"));
  auto* b = document.getElementById(AtomicString("b"));
  ASSERT_TRUE(a);
  ASSERT_TRUE(b);

  // Toolbar default axis (inline) plus nomemory.
  EXPECT_EQ(
      a->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kToolbar,
                     FocusgroupFlags::kInline | FocusgroupFlags::kNoMemory));
  EXPECT_TRUE(focusgroup::IsActualFocusgroup(a->GetFocusgroupData()));

  // Explicit inline axis only + nomemory.
  EXPECT_EQ(
      b->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kListbox,
                     FocusgroupFlags::kInline | FocusgroupFlags::kNoMemory));
  EXPECT_TRUE(focusgroup::IsActualFocusgroup(b->GetFocusgroupData()));
}

TEST_F(ElementTest, ParseFocusgroupAttrFeed) {
  ScopedFocusgroupV2ForTest v2_enabled{true};
  Document& document = GetDocument();
  SetBodyContent(R"HTML(
    <div id=a focusgroup="feed"></div>
    <div id=b focusgroup="feed noitemcontrols"></div>
  )HTML");

  auto* a = document.getElementById(AtomicString("a"));
  auto* b = document.getElementById(AtomicString("b"));
  ASSERT_TRUE(a);
  ASSERT_TRUE(b);

  EXPECT_EQ(
      a->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kFeed,
                     FocusgroupFlags::kBlock | FocusgroupFlags::kItemControls));
  EXPECT_EQ(b->GetFocusgroupData(),
            FocusgroupData(FocusgroupBehavior::kFeed, FocusgroupFlags::kBlock));
}

TEST_F(ElementTest, ParseFocusgroupAttrValueRecomputedAfterDOMStructureChange) {
  Document& document = GetDocument();
  SetBodyContent(R"HTML(
    <div id=fg1 focusgroup="toolbar wrap">
      <div id=fg2 focusgroup='menu inline wrap'>
      </div>
    </div>
    <div id=not-fg></div>
  )HTML");

  // 1. Validate that the |fg2| and |fg3| focusgroup properties were set
  // correctly initially.
  auto* fg2 = document.getElementById(AtomicString("fg2"));
  ASSERT_TRUE(fg2);

  EXPECT_EQ(
      fg2->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kMenu,
                     FocusgroupFlags::kInline | FocusgroupFlags::kWrapInline));

  // 2. Move |fg2| from |fg1| to |not-fg|.
  auto* not_fg = document.getElementById(AtomicString("not-fg"));
  ASSERT_TRUE(not_fg);

  not_fg->AppendChild(fg2);

  // 3. Validate that the focusgroup properties were updated correctly on |fg2|
  // after they moved to a different ancestor. (No change)
  EXPECT_EQ(
      fg2->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kMenu,
                     FocusgroupFlags::kInline | FocusgroupFlags::kWrapInline));
}

TEST_F(ElementTest, ParseFocusgroupAttrValueClearedAfterNodeRemoved) {
  Document& document = GetDocument();
  SetBodyContent(R"HTML(
    <div id=fg1 focusgroup="toolbar">
      <div id=fg2 focusgroup="menu"></div>
    </div>
  )HTML");

  // 1. Validate that the |fg1| and |fg1| focusgroup properties were set
  // correctly initially.
  auto* fg1 = document.getElementById(AtomicString("fg1"));
  ASSERT_TRUE(fg1);

  EXPECT_NE(fg1->GetFocusgroupData().behavior, FocusgroupBehavior::kNoBehavior);

  auto* fg2 = document.getElementById(AtomicString("fg2"));
  ASSERT_TRUE(fg2);

  EXPECT_NE(fg2->GetFocusgroupData().behavior, FocusgroupBehavior::kNoBehavior);

  // 2. Remove |fg1| from the DOM.
  fg1->remove();

  // 3. Validate that the focusgroup properties were cleared from both
  // focusgroups.
  EXPECT_EQ(
      fg1->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kNoBehavior, FocusgroupFlags::kNone));

  EXPECT_EQ(
      fg2->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kNoBehavior, FocusgroupFlags::kNone));
}

TEST_F(ElementTest, FocusgroupFlagsToString) {
  // Only test flag combinations that the parser can currently produce.
  FocusgroupData none_data{FocusgroupBehavior::kNoBehavior,
                           FocusgroupFlags::kNone};
  EXPECT_EQ("No behavior",
            focusgroup::FocusgroupDataToStringForTesting(none_data));

  // Behavior tokens - toolbar with inline axis.
  FocusgroupData toolbar_inline_data{FocusgroupBehavior::kToolbar,
                                     FocusgroupFlags::kInline};
  EXPECT_EQ("toolbar:(inline)",
            focusgroup::FocusgroupDataToStringForTesting(toolbar_inline_data));

  // Behavior tokens - tablist with inline axis.
  FocusgroupData tablist_inline_data{FocusgroupBehavior::kTablist,
                                     FocusgroupFlags::kInline};
  EXPECT_EQ("tablist:(inline)",
            focusgroup::FocusgroupDataToStringForTesting(tablist_inline_data));

  // Behavior tokens - listbox with block axis.
  FocusgroupData listbox_block_data{FocusgroupBehavior::kListbox,
                                    FocusgroupFlags::kBlock};
  EXPECT_EQ("listbox:(block)",
            focusgroup::FocusgroupDataToStringForTesting(listbox_block_data));

  // Behavior tokens - radiogroup with block axis.
  FocusgroupData radiogroup_block_data{FocusgroupBehavior::kRadiogroup,
                                       FocusgroupFlags::kBlock};
  EXPECT_EQ("radiogroup:(block)", focusgroup::FocusgroupDataToStringForTesting(
                                      radiogroup_block_data));

  // Linear focusgroup with wrap inline only.
  FocusgroupData toolbar_wrap_inline_data{
      FocusgroupBehavior::kToolbar,
      static_cast<FocusgroupFlags>(FocusgroupFlags::kInline |
                                   FocusgroupFlags::kWrapInline)};
  EXPECT_EQ(
      "toolbar:(inline|wrap|rowwrap)",
      focusgroup::FocusgroupDataToStringForTesting(toolbar_wrap_inline_data));

  // Grid basic.
  FocusgroupData grid_basic_data{FocusgroupBehavior::kGrid,
                                 FocusgroupFlags::kNone};
  EXPECT_EQ("grid:()",
            focusgroup::FocusgroupDataToStringForTesting(grid_basic_data));

  // Grid with row wrap only.
  FocusgroupData grid_wrap_inline_data{FocusgroupBehavior::kGrid,
                                       FocusgroupFlags::kWrapInline};
  EXPECT_EQ("grid:(wrap|rowwrap)", focusgroup::FocusgroupDataToStringForTesting(
                                       grid_wrap_inline_data));

  // Grid with row flow only.
  FocusgroupData grid_row_flow_data{FocusgroupBehavior::kGrid,
                                    FocusgroupFlags::kRowFlow};
  EXPECT_EQ("grid:(flow|rowflow)",
            focusgroup::FocusgroupDataToStringForTesting(grid_row_flow_data));

  // Grid with column flow only.
  FocusgroupData grid_col_flow_data{FocusgroupBehavior::kGrid,
                                    FocusgroupFlags::kColFlow};
  EXPECT_EQ("grid:(flow|colflow)",
            focusgroup::FocusgroupDataToStringForTesting(grid_col_flow_data));

  // Opt-out.
  FocusgroupData opt_out_data{FocusgroupBehavior::kOptOut,
                              FocusgroupFlags::kNone};
  EXPECT_EQ("none:()",
            focusgroup::FocusgroupDataToStringForTesting(opt_out_data));

  // No-memory modifier with block axis.
  FocusgroupData toolbar_no_memory_data{
      FocusgroupBehavior::kToolbar,
      static_cast<FocusgroupFlags>(FocusgroupFlags::kBlock |
                                   FocusgroupFlags::kNoMemory)};
  EXPECT_EQ(
      "toolbar:(block|nomemory)",
      focusgroup::FocusgroupDataToStringForTesting(toolbar_no_memory_data));

  FocusgroupData feed_data{
      FocusgroupBehavior::kFeed,
      FocusgroupFlags::kBlock | FocusgroupFlags::kItemControls};
  EXPECT_EQ("feed:(block|itemcontrols)",
            focusgroup::FocusgroupDataToStringForTesting(feed_data));
}

TEST_F(ElementTest, FocusgroupMinimumAriaRole) {
  // Test mapping from focusgroup behavior flags to ARIA roles.
  // Note: FocusgroupMinimumAriaRole requires valid focusgroup flags
  // (kNone and kOptOut are invalid and will cause a CHECK failure)

  // Behavior flags should map to corresponding ARIA roles
  EXPECT_EQ(ax::mojom::blink::Role::kToolbar,
            focusgroup::FocusgroupMinimumAriaRole(
                {FocusgroupBehavior::kToolbar, FocusgroupFlags::kNone}));
  EXPECT_EQ(ax::mojom::blink::Role::kTabList,
            focusgroup::FocusgroupMinimumAriaRole(
                {FocusgroupBehavior::kTablist, FocusgroupFlags::kNone}));
  EXPECT_EQ(ax::mojom::blink::Role::kRadioGroup,
            focusgroup::FocusgroupMinimumAriaRole(
                {FocusgroupBehavior::kRadiogroup, FocusgroupFlags::kNone}));
  EXPECT_EQ(ax::mojom::blink::Role::kListBox,
            focusgroup::FocusgroupMinimumAriaRole(
                {FocusgroupBehavior::kListbox, FocusgroupFlags::kNone}));
  EXPECT_EQ(ax::mojom::blink::Role::kMenu,
            focusgroup::FocusgroupMinimumAriaRole(
                {FocusgroupBehavior::kMenu, FocusgroupFlags::kNone}));
  EXPECT_EQ(ax::mojom::blink::Role::kMenuBar,
            focusgroup::FocusgroupMinimumAriaRole(
                {FocusgroupBehavior::kMenubar, FocusgroupFlags::kNone}));
  EXPECT_EQ(ax::mojom::blink::Role::kFeed,
            focusgroup::FocusgroupMinimumAriaRole(
                {FocusgroupBehavior::kFeed, FocusgroupFlags::kNone}));
  EXPECT_EQ(ax::mojom::blink::Role::kGrid,
            focusgroup::FocusgroupMinimumAriaRole(
                {FocusgroupBehavior::kGrid, FocusgroupFlags::kNone}));

  // Behavior flags combined with navigation modifiers should still return
  // the correct role (navigation modifiers don't change the base role)
  EXPECT_EQ(ax::mojom::blink::Role::kToolbar,
            focusgroup::FocusgroupMinimumAriaRole(
                {FocusgroupBehavior::kToolbar, FocusgroupFlags::kInline}));

  EXPECT_EQ(ax::mojom::blink::Role::kGrid,
            focusgroup::FocusgroupMinimumAriaRole(
                {FocusgroupBehavior::kGrid, FocusgroupFlags::kWrapInline}));
}

TEST_F(ElementTest, FocusgroupFeedItemMinimumAriaRole) {
  EXPECT_EQ(ax::mojom::blink::Role::kArticle,
            focusgroup::FocusgroupItemMinimumAriaRole(
                {FocusgroupBehavior::kFeed,
                 FocusgroupFlags::kBlock | FocusgroupFlags::kItemControls}));
}

TEST_F(ElementTest, MixStyleAttributeAndCSSOMChanges) {
  Document& document = GetDocument();
  SetBodyContent(R"HTML(
    <div id="elmt" style="color: green;"></div>
  )HTML");

  Element* elmt = document.getElementById(AtomicString("elmt"));
  elmt->style()->setProperty(GetDocument().GetExecutionContext(), "color",
                             "red", String(), ASSERT_NO_EXCEPTION);

  // Verify that setting the style attribute back to its initial value is not
  // mistakenly considered as a no-op attribute change and ignored. It would be
  // without proper synchronization of attributes.
  elmt->setAttribute(html_names::kStyleAttr, AtomicString("color: green;"));

  EXPECT_EQ(elmt->getAttribute(html_names::kStyleAttr), "color: green;");
  EXPECT_EQ(elmt->style()->getPropertyValue("color"), "green");
}

TEST_F(ElementTest, GetPseudoElement) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
    #before::before { content:"a"; }
    #after::after { content:"a"; }
    #marker1 { display: list-item; }
    #marker2 { display: flow-root list-item; }
    #marker3 { display: inline flow list-item; }
    #marker4 { display: inline flow-root list-item; }
    </style>
    <div id="before"></div>
    <div id="after">flow</div>
    <div id="marker1"></div>
    <div id="marker2"></div>
    <div id="marker3"></div>
    <div id="marker4"></div>
    )HTML");
  // GetPseudoElement() relies on style recalc.
  GetDocument().UpdateStyleAndLayoutTree();
  struct {
    const char* id_name;
    bool has_before;
    bool has_after;
    bool has_marker;
  } kExpectations[] = {
      {"before", true, false, false},  {"after", false, true, false},
      {"marker1", false, false, true}, {"marker2", false, false, true},
      {"marker3", false, false, true}, {"marker4", false, false, true},
  };
  for (const auto& e : kExpectations) {
    SCOPED_TRACE(e.id_name);
    Element* element = GetElementById(e.id_name);
    EXPECT_EQ(e.has_before, !!element->GetPseudoElement(kPseudoIdBefore));
    EXPECT_EQ(e.has_after, !!element->GetPseudoElement(kPseudoIdAfter));
    EXPECT_EQ(e.has_marker, !!element->GetPseudoElement(kPseudoIdMarker));
  }
}

TEST_F(ElementTest, ColumnPseudoElements) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style id="test-style">
    #test::column { content: "*"; opacity: 0.5; }
    #test::column::scroll-marker { content: "+"; opacity: 0.3; }
    </style>
    <div id="test"></div>
    )HTML");
  // GetPseudoElement() relies on style recalc.
  GetDocument().UpdateStyleAndLayoutTree();

  Element* element = GetElementById("test");

  PhysicalRect dummy_column_rect;
  PseudoElement* first_column_pseudo_element =
      element->GetOrCreateColumnPseudoElementIfNeeded(0u, dummy_column_rect);
  ASSERT_TRUE(first_column_pseudo_element);
  EXPECT_EQ(first_column_pseudo_element->GetComputedStyle()->Opacity(), 0.5f);
  ASSERT_TRUE(
      first_column_pseudo_element->GetPseudoElement(kPseudoIdScrollMarker));
  EXPECT_EQ(first_column_pseudo_element->GetPseudoElement(kPseudoIdScrollMarker)
                ->GetComputedStyle()
                ->Opacity(),
            0.3f);

  PseudoElement* second_column_pseudo_element =
      element->GetOrCreateColumnPseudoElementIfNeeded(1u, dummy_column_rect);
  ASSERT_TRUE(second_column_pseudo_element);
  EXPECT_EQ(second_column_pseudo_element->GetComputedStyle()->Opacity(), 0.5f);
  ASSERT_TRUE(
      second_column_pseudo_element->GetPseudoElement(kPseudoIdScrollMarker));
  EXPECT_EQ(
      second_column_pseudo_element->GetPseudoElement(kPseudoIdScrollMarker)
          ->GetComputedStyle()
          ->Opacity(),
      0.3f);

  PseudoElement* third_column_pseudo_element =
      element->GetOrCreateColumnPseudoElementIfNeeded(2u, dummy_column_rect);
  ASSERT_TRUE(third_column_pseudo_element);
  EXPECT_EQ(third_column_pseudo_element->GetComputedStyle()->Opacity(), 0.5f);
  ASSERT_TRUE(
      third_column_pseudo_element->GetPseudoElement(kPseudoIdScrollMarker));
  EXPECT_EQ(third_column_pseudo_element->GetPseudoElement(kPseudoIdScrollMarker)
                ->GetComputedStyle()
                ->Opacity(),
            0.3f);

  ASSERT_TRUE(element->GetColumnPseudoElements());
  EXPECT_EQ(element->GetColumnPseudoElements()->size(), 3u);

  Element* style = GetElementById("test-style");
  style->SetInnerHTMLWithoutTrustedTypes("");
  GetDocument().UpdateStyleAndLayoutTree();

  EXPECT_EQ(element->GetColumnPseudoElements()->size(), 0u);
}

TEST_F(ElementTest, TheCheckMarkPseudoElement) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .checked::checkmark {
        content: "*";
      }

      .base-button {
        appearance: base-select;
      }

      .base-picker::picker(select) {
        appearance: base-select;
      }
    </style>

    <div class="checked" id="a-div"></div>

    <select class="checked">
      <option id="not-base-option" value="the only option"></option>
    </select>

    <select class="checked base-button">
      <option id="base-button-option" value="the only option"></option>
    </select>

    <select class="checked base-picker">
      <option id="base-picker-option" value="the only option"></option>
    </select>

    <select class="checked base-picker base-button" id="target">
      <option id="target-option" value="the only option"></option>
    </select>
    )HTML");

  // GetPseudoElement() relies on style recalc.
  GetDocument().UpdateStyleAndLayoutTree();

  auto checkmark_pseudo_for = [this](const char* id) -> PseudoElement* {
    Element* e = GetElementById(id);
    return e->GetPseudoElement(kPseudoIdCheckMark);
  };

  // The `::checkmark` pseudo-element should only be created for option
  // elements in an appearance:base-select.
  EXPECT_EQ(nullptr, checkmark_pseudo_for("a-div"));
  EXPECT_EQ(nullptr, checkmark_pseudo_for("not-base-option"));
  EXPECT_EQ(nullptr, checkmark_pseudo_for("base-button-option"));
  EXPECT_EQ(nullptr, checkmark_pseudo_for("base-picker-option"));
  EXPECT_EQ(nullptr, checkmark_pseudo_for("target"));
  EXPECT_EQ(nullptr, checkmark_pseudo_for("target-option"));

  LocalFrame::NotifyUserActivation(
      GetDocument().GetFrame(), mojom::UserActivationNotificationType::kTest);
  To<HTMLSelectElement>(GetElementById("target"))
      ->showPicker(ASSERT_NO_EXCEPTION);
  GetDocument().UpdateStyleAndLayoutTree();

  EXPECT_EQ(nullptr, checkmark_pseudo_for("target"));
  EXPECT_NE(nullptr, checkmark_pseudo_for("target-option"));
}

TEST_F(ElementTest, ThePickerIconPseudoElement) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #a-div::picker-icon {
        content: "*";
      }

      #target::picker-icon {
        content: "*";
      }
    </style>

    <div id="a-div"></div>

    <select id="target">
      <option id="target-option" value="the only option"></option>
    </select>
    )HTML");

  // GetPseudoElement() relies on style recalc.
  GetDocument().UpdateStyleAndLayoutTree();

  Element* div = GetElementById("a-div");
  EXPECT_EQ(nullptr, div->GetPseudoElement(kPseudoIdPickerIcon));

  // The `::picker-icon` pseudo-element should only be created for select
  // elements.
  Element* target = GetElementById("target");
  EXPECT_NE(nullptr, target->GetPseudoElement(kPseudoIdPickerIcon));

  Element* target_option = GetElementById("target-option");
  EXPECT_EQ(nullptr, target_option->GetPseudoElement(kPseudoIdPickerIcon));
}

TEST_F(ElementTest, GenerateScrollMarkerGroup) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style id="test-style">
      #scroller {
        scroll-marker-group: before;
        overflow: scroll;
      }
      #non-scroller {
        scroll-marker-group: before;
      }
    </style>
    <div id="scroller"></div>
    <div id="non-scroller"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* scroller = GetElementById("scroller");
  Element* non_scroller = GetElementById("non-scroller");

  EXPECT_TRUE(scroller->GetPseudoElement(kPseudoIdScrollMarkerGroupBefore));
  EXPECT_FALSE(
      non_scroller->GetPseudoElement(kPseudoIdScrollMarkerGroupBefore));
}

TEST_F(ElementTest, ChangeScrollMarkerGroupPosition) {
  SetBodyContent(R"HTML(
    <style>
      #scroller {
        scroll-marker-group: before;
        overflow: auto;
      }
      #item::scroll-marker {
        content: 'a';
      }
    </style>
    <div id="scroller"><div id="item"></div></div>
  )HTML");

  Element* scroller = GetElementById("scroller");
  Element* item = GetElementById("item");
  UpdateAllLifecyclePhasesForTest();

  PseudoElement* group_before =
      scroller->GetPseudoElement(kPseudoIdScrollMarkerGroupBefore);
  PseudoElement* marker = item->GetPseudoElement(kPseudoIdScrollMarker);
  ASSERT_TRUE(group_before);
  ASSERT_TRUE(marker);
  ASSERT_TRUE(group_before->GetLayoutObject());
  ASSERT_TRUE(marker->GetLayoutObject());
  EXPECT_TRUE(marker->GetLayoutObject()->IsDescendantOf(
      group_before->GetLayoutObject()));

  // Switch to 'after'.
  scroller->SetInlineStyleProperty(CSSPropertyID::kScrollMarkerGroup,
                                   CSSValueID::kAfter);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(scroller->GetPseudoElement(kPseudoIdScrollMarkerGroupBefore));
  PseudoElement* group_after =
      scroller->GetPseudoElement(kPseudoIdScrollMarkerGroupAfter);
  ASSERT_TRUE(group_after);
  ASSERT_TRUE(group_after->GetLayoutObject());
  ASSERT_TRUE(marker->GetLayoutObject());
  EXPECT_TRUE(marker->GetLayoutObject()->IsDescendantOf(
      group_after->GetLayoutObject()));

  // Switch back to 'before'.
  scroller->SetInlineStyleProperty(CSSPropertyID::kScrollMarkerGroup,
                                   CSSValueID::kBefore);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(scroller->GetPseudoElement(kPseudoIdScrollMarkerGroupAfter));
  group_before = scroller->GetPseudoElement(kPseudoIdScrollMarkerGroupBefore);
  ASSERT_TRUE(group_before);
  ASSERT_TRUE(group_before->GetLayoutObject());
  ASSERT_TRUE(marker->GetLayoutObject());
  EXPECT_TRUE(marker->GetLayoutObject()->IsDescendantOf(
      group_before->GetLayoutObject()));

  // Switch to 'none'.
  scroller->SetInlineStyleProperty(CSSPropertyID::kScrollMarkerGroup,
                                   CSSValueID::kNone);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(scroller->GetPseudoElement(kPseudoIdScrollMarkerGroupBefore));
  EXPECT_FALSE(scroller->GetPseudoElement(kPseudoIdScrollMarkerGroupAfter));
  EXPECT_FALSE(item->GetPseudoElement(kPseudoIdScrollMarker));
}

TEST_F(ElementTest, ChangeScrollMarkerGroupMode) {
  SetBodyContent(R"HTML(
    <style>
      #scroller {
        scroll-marker-group: before tabs;
        overflow: auto;
      }
      #item::scroll-marker {
        content: 'a';
      }
    </style>
    <div id="scroller"><div id="item"></div></div>
  )HTML");

  Element* scroller = GetElementById("scroller");
  UpdateAllLifecyclePhasesForTest();

  auto* group = DynamicTo<ScrollMarkerGroupPseudoElement>(
      scroller->GetPseudoElement(kPseudoIdScrollMarkerGroupBefore));
  ASSERT_TRUE(group);
  EXPECT_EQ(ScrollMarkerGroup::ScrollMarkerMode::kTabs,
            group->ScrollMarkerGroupMode());
  LayoutObject* old_layout_object = group->GetLayoutObject();
  ASSERT_TRUE(old_layout_object);

  scroller->SetInlineStyleProperty(CSSPropertyID::kScrollMarkerGroup,
                                   "before links");
  UpdateAllLifecyclePhasesForTest();

  // Ensure a mode change keeps the same pseudo-element.
  ASSERT_EQ(group,
            scroller->GetPseudoElement(kPseudoIdScrollMarkerGroupBefore));
  EXPECT_EQ(ScrollMarkerGroup::ScrollMarkerMode::kLinks,
            group->ScrollMarkerGroupMode());

  // The layout tree is reattached, so the group gets a new layout object.
  EXPECT_TRUE(group->GetLayoutObject());
  EXPECT_NE(old_layout_object, group->GetLayoutObject());
}

TEST_F(ElementTest, ChangeScrollMarkerGroupScrollContainer) {
  SetBodyContent(R"HTML(
    <style>
      #scroller {
        scroll-marker-group: before;
        overflow: visible;
      }
      #item::scroll-marker {
        content: 'a';
      }
    </style>
    <div id="scroller"><div id="item"></div></div>
  )HTML");

  Element* scroller = GetElementById("scroller");
  Element* item = GetElementById("item");
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(scroller->GetPseudoElement(kPseudoIdScrollMarkerGroupBefore));
  EXPECT_FALSE(item->GetPseudoElement(kPseudoIdScrollMarker));

  // Make #scroller a scroll container.
  scroller->SetInlineStyleProperty(CSSPropertyID::kOverflow, CSSValueID::kAuto);
  UpdateAllLifecyclePhasesForTest();

  PseudoElement* group =
      scroller->GetPseudoElement(kPseudoIdScrollMarkerGroupBefore);
  PseudoElement* marker = item->GetPseudoElement(kPseudoIdScrollMarker);
  ASSERT_TRUE(group);
  ASSERT_TRUE(marker);
  ASSERT_TRUE(group->GetLayoutObject());
  ASSERT_TRUE(marker->GetLayoutObject());
  EXPECT_TRUE(
      marker->GetLayoutObject()->IsDescendantOf(group->GetLayoutObject()));

  // Make #scroller no longer a scroll container.
  scroller->SetInlineStyleProperty(CSSPropertyID::kOverflow,
                                   CSSValueID::kVisible);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(scroller->GetPseudoElement(kPseudoIdScrollMarkerGroupBefore));
  EXPECT_FALSE(item->GetPseudoElement(kPseudoIdScrollMarker));
}

TEST_F(ElementTest, TransferScrollMarkerBetweenNestedGroups) {
  SetBodyContent(R"HTML(
    <style>
      #outer {
        scroll-marker-group: before;
        overflow: auto;
      }
      #inner {
        scroll-marker-group: before;
        overflow: visible;
      }
      #item::scroll-marker {
        content: 'a';
      }
    </style>
    <div id="outer"><div id="inner"><div id="item"></div></div></div>
  )HTML");

  Element* outer = GetElementById("outer");
  Element* inner = GetElementById("inner");
  Element* item = GetElementById("item");

  auto expect_marker_in = [&](Element* scroller) {
    auto* group = DynamicTo<ScrollMarkerGroupPseudoElement>(
        scroller->GetPseudoElement(kPseudoIdScrollMarkerGroupBefore));
    auto* marker = DynamicTo<ScrollMarkerPseudoElement>(
        item->GetPseudoElement(kPseudoIdScrollMarker));
    ASSERT_TRUE(group);
    ASSERT_TRUE(marker);
    ASSERT_TRUE(group->GetLayoutObject());
    ASSERT_TRUE(marker->GetLayoutObject());
    EXPECT_EQ(group, marker->ScrollMarkerGroup());
    EXPECT_TRUE(
        marker->GetLayoutObject()->IsDescendantOf(group->GetLayoutObject()));
  };

  UpdateAllLifecyclePhasesForTest();
  expect_marker_in(outer);

  // Make #inner a scroll container. #item's marker moves to #inner's group.
  inner->SetInlineStyleProperty(CSSPropertyID::kOverflow, CSSValueID::kAuto);
  UpdateAllLifecyclePhasesForTest();
  expect_marker_in(inner);

  // Make #inner no longer a scroll container. #item's marker moves back.
  inner->SetInlineStyleProperty(CSSPropertyID::kOverflow, CSSValueID::kVisible);
  UpdateAllLifecyclePhasesForTest();
  expect_marker_in(outer);
}

TEST_F(ElementTest, NestedMarkerInheritsFromPseudoParent) {
  ScopedCSSNestedPseudoElementsForTest feature(false);
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
    li {
      list-style-type: none;
    }

    li::before {
      content: '';
      list-style-type: disc;
      list-style-position: inside;
      float: left;
      display: list-item;
    }
    </style>
    <ul>
      <li id="target">Item 1</li>
    </ul>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target");
  Element* before = target->GetPseudoElement(kPseudoIdBefore);
  Element* marker = before->GetPseudoElement(kPseudoIdMarker);

  EXPECT_EQ(marker->GetComputedStyle()->ListStyleType()->GetCounterStyleName(),
            AtomicString("disc"));
}

TEST_F(ElementTest, ScrollIntoViewNearestUseCounted) {
  // Set via setAttribute
  SetBodyInnerHTML(R"HTML(
    <body>
      <div id=target></div>
    </body>
  )HTML");
  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kScrollIntoViewContainerNearest));
  ScrollIntoViewOptions* options = ScrollIntoViewOptions::Create();
  options->setContainer(V8ScrollContainer::Enum::kNearest);
  GetElementById("target")->scrollIntoViewWithOptions(options);
  EXPECT_TRUE(
      GetDocument().IsUseCounted(WebFeature::kScrollIntoViewContainerNearest));
}

TEST_F(ElementTest, ParseFocusgroupAttrBehaviorFirstRequirement) {
  Document& document = GetDocument();
  SetBodyContent(R"HTML(
    <div id=invalid_empty focusgroup></div>
    <div id=invalid_inline_first focusgroup="inline toolbar"></div>
    <div id=invalid_wrap_first focusgroup="wrap menu"></div>
    <div id=valid_toolbar focusgroup="toolbar"></div>
    <div id=valid_tablist focusgroup="tablist inline"></div>
    <div id=valid_radiogroup focusgroup="radiogroup block"></div>
    <div id=valid_listbox focusgroup="listbox wrap"></div>
    <div id=valid_menu focusgroup="menu"></div>
    <div id=valid_menubar focusgroup="menubar"></div>
    <div id=valid_none focusgroup="none"></div>
  )HTML");

  // Empty focusgroup should be invalid
  auto* invalid_empty = document.getElementById(AtomicString("invalid_empty"));
  ASSERT_TRUE(invalid_empty);
  EXPECT_EQ(
      invalid_empty->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kNoBehavior, FocusgroupFlags::kNone));

  // The parser scans the entire token list for the first recognized behavior
  // token, so a modifier before the behavior is valid.
  auto* inline_first =
      document.getElementById(AtomicString("invalid_inline_first"));
  ASSERT_TRUE(inline_first);
  // "inline toolbar": toolbar found as behavior, explicit inline matches
  // toolbar's default axis.
  EXPECT_EQ(
      inline_first->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kToolbar, FocusgroupFlags::kInline));

  auto* wrap_first =
      document.getElementById(AtomicString("invalid_wrap_first"));
  ASSERT_TRUE(wrap_first);
  // "wrap menu": menu found as behavior, explicit wrap applies to menu's
  // default block axis.
  EXPECT_EQ(
      wrap_first->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kMenu,
                     FocusgroupFlags::kBlock | FocusgroupFlags::kWrapBlock));

  // Valid behavior tokens should work
  auto* valid_toolbar = document.getElementById(AtomicString("valid_toolbar"));
  ASSERT_TRUE(valid_toolbar);
  // Toolbar defaults to inline-only axis.
  EXPECT_EQ(
      valid_toolbar->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kToolbar, FocusgroupFlags::kInline));

  auto* valid_tablist = document.getElementById(AtomicString("valid_tablist"));
  ASSERT_TRUE(valid_tablist);
  // Tablist explicit inline + default wrap applies in inline axis.
  EXPECT_EQ(
      valid_tablist->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kTablist,
                     FocusgroupFlags::kInline | FocusgroupFlags::kWrapInline));

  auto* valid_radiogroup =
      document.getElementById(AtomicString("valid_radiogroup"));
  ASSERT_TRUE(valid_radiogroup);
  // Radiogroup explicit block + default wrap applies in block axis.
  EXPECT_EQ(
      valid_radiogroup->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kRadiogroup,
                     FocusgroupFlags::kBlock | FocusgroupFlags::kWrapBlock));

  auto* valid_listbox = document.getElementById(AtomicString("valid_listbox"));
  ASSERT_TRUE(valid_listbox);
  // Listbox default block axis + explicit wrap applies in block axis.
  EXPECT_EQ(
      valid_listbox->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kListbox,
                     FocusgroupFlags::kBlock | FocusgroupFlags::kWrapBlock));

  auto* valid_menu = document.getElementById(AtomicString("valid_menu"));
  ASSERT_TRUE(valid_menu);
  // Menu defaults to block axis + wrap-block.
  EXPECT_EQ(
      valid_menu->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kMenu,
                     FocusgroupFlags::kBlock | FocusgroupFlags::kWrapBlock));

  auto* valid_menubar = document.getElementById(AtomicString("valid_menubar"));
  ASSERT_TRUE(valid_menubar);
  // Menubar defaults to inline axis + wrap-inline.
  EXPECT_EQ(
      valid_menubar->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kMenubar,
                     FocusgroupFlags::kInline | FocusgroupFlags::kWrapInline));

  auto* valid_none = document.getElementById(AtomicString("valid_none"));
  ASSERT_TRUE(valid_none);
  EXPECT_EQ(
      valid_none->GetFocusgroupData(),
      FocusgroupData(FocusgroupBehavior::kOptOut, FocusgroupFlags::kNone));
}

TEST_F(ElementTest, HeuristicCustomPasswordDetectionCSS) {
  SetBodyInnerHTML("<div id='target'>abc</div>");
  auto* target = To<HTMLElement>(GetElementById("target"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(target->HasBeenHeuristicCustomPasswordCSS());

  // Applying -webkit-text-security should trigger detection for any
  // HTMLElement.
  target->setAttribute(html_names::kStyleAttr,
                       AtomicString("-webkit-text-security: disc;"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(target->HasBeenHeuristicCustomPasswordCSS());

  // Removing the style should not clear the "has ever been" state.
  target->removeAttribute(html_names::kStyleAttr);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(target->HasBeenHeuristicCustomPasswordCSS());
}

TEST_F(ElementTest, ShadowRootAdoptedStyleSheetsUseCounter) {
  ScopedShadowRootAdoptedStyleSheetForTest scoped_feature(true);

  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kShadowRootAdoptedStyleSheets));
  GetDocument().documentElement()->SetHTMLUnsafeWithoutTrustedTypes(
      "<body><div>"
      "<template shadowrootmode='open' "
      "shadowrootadoptedstylesheets='foo'></template>"
      "</div></body>");
  EXPECT_TRUE(
      GetDocument().IsUseCounted(WebFeature::kShadowRootAdoptedStyleSheets));
}

TEST_F(ElementTest, ShadowRootAdoptedStyleSheetsNotResolvedForSVGUse) {
  ScopedShadowRootAdoptedStyleSheetForTest scoped_feature(true);

  LocalFrame* const frame = &GetFrame();
  v8::Isolate* const isolate = ToIsolate(frame);
  v8::HandleScope handle_scope(isolate);
  DOMWrapperWorld& main_world = DOMWrapperWorld::MainWorld(isolate);
  ASSERT_TRUE(ToV8ContextMaybeEmpty(frame, main_world).IsEmpty());

  // Parse the clonable declarative shadow host in a frameless document so the
  // active frame's main-world context remains uninitialized.
  Document* inert_doc = GetDocument().implementation().createHTMLDocument();
  ASSERT_TRUE(inert_doc);
  ASSERT_TRUE(inert_doc->body());
  inert_doc->body()->SetHTMLUnsafeWithoutTrustedTypes(
      "<div id='host'>"
      "<template shadowrootmode='open' shadowrootclonable "
      "shadowrootadoptedstylesheets='data:text/css,span{color:rgb(0, 128, 0)}'>"
      "<span>sample</span>"
      "</template>"
      "</div>");
  Element* host = inert_doc->getElementById(AtomicString("host"));
  ASSERT_TRUE(host);
  ASSERT_TRUE(host->GetShadowRoot());
  ASSERT_FALSE(host->GetShadowRoot()->HasAdoptedStyleSheets());
  ASSERT_EQ(AtomicString("data:text/css,span{color:rgb(0, 128, 0)}"),
            host->GetShadowRoot()->AdoptedStylesheetsAttributeValue());

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<svg>"
      "<g id='target'><rect width='10' height='10'/></g>"
      "<use id='use_el' href='#target'></use>"
      "</svg>");
  Element* target = GetElementById("target");
  ASSERT_TRUE(target);
  Node* adopted_node = GetDocument().adoptNode(host, ASSERT_NO_EXCEPTION);
  ASSERT_EQ(adopted_node, host);
  target->AppendChild(host);
  ASSERT_TRUE(ToV8ContextMaybeEmpty(frame, main_world).IsEmpty());

  // Building the <use> shadow tree during style and layout runs under
  // ScriptForbiddenScope and must not initialize the main-world V8 context.
  UpdateAllLifecyclePhasesForTest();
  Element* use_el = GetElementById("use_el");
  ASSERT_TRUE(use_el);
  ASSERT_TRUE(use_el->GetShadowRoot());
  EXPECT_TRUE(use_el->GetShadowRoot()->HasChildren());
  EXPECT_TRUE(ToV8ContextMaybeEmpty(frame, main_world).IsEmpty());

  EXPECT_FALSE(use_el->GetShadowRoot()->getElementById(AtomicString("host")));
}

TEST_F(ElementTest, ShadowRootAdoptedStyleSheetsAfterV8MemoryPurge) {
  ScopedShadowRootAdoptedStyleSheetForTest scoped_feature(true);

  auto purged_holder = std::make_unique<DummyPageHolder>(gfx::Size(800, 600));
  Document& purged_doc = purged_holder->GetDocument();
  purged_doc.documentElement()->SetHTMLUnsafeWithoutTrustedTypes(
      "<body><div id='purged_host'>"
      "<template shadowrootmode='open' shadowrootclonable "
      "shadowrootadoptedstylesheets='data:text/css,span{color:rgb(0, 128, 0)}'>"
      "<span>sample</span>"
      "</template>"
      "</div></body>");
  Element* purged_host = purged_doc.getElementById(AtomicString("purged_host"));
  ASSERT_TRUE(purged_host);
  purged_holder->GetFrame().ForciblyPurgeV8Memory();
  ASSERT_TRUE(purged_doc.domWindow());
  ASSERT_TRUE(purged_doc.domWindow()->GetFrame());
  ASSERT_TRUE(purged_doc.IsActive());
  ASSERT_FALSE(ToScriptStateForMainWorld(purged_doc.domWindow()->GetFrame()));

  auto* purged_clone =
      DynamicTo<Element>(purged_host->cloneNode(/*deep=*/true));
  ASSERT_TRUE(purged_clone);
  ASSERT_TRUE(purged_clone->GetShadowRoot());
  EXPECT_FALSE(purged_clone->GetShadowRoot()->HasAdoptedStyleSheets());

  EXPECT_EQ(AtomicString("data:text/css,span{color:rgb(0, 128, 0)}"),
            purged_clone->GetShadowRoot()->AdoptedStylesheetsAttributeValue());
}

TEST_F(ElementTest, AttributeChangedWithInvalidationsIncrementsDOMTreeVersion) {
  Document& document = GetDocument();
  SetBodyContent(R"HTML(<div id="target"></div>)HTML");
  Element* target = document.getElementById(AtomicString("target"));
  ASSERT_TRUE(target);

  // Adding an attribute should increment DomTreeVersion.
  uint64_t version_before = document.DomTreeVersion();
  target->setAttribute(html_names::kClassAttr, AtomicString("foo"));
  EXPECT_EQ(document.DomTreeVersion(), version_before + 1)
      << "setAttribute (add) should increment DomTreeVersion.";

  // Modifying an attribute should increment DomTreeVersion.
  version_before = document.DomTreeVersion();
  target->setAttribute(html_names::kClassAttr, AtomicString("bar"));
  EXPECT_EQ(document.DomTreeVersion(), version_before + 1)
      << "setAttribute (modify) should increment DomTreeVersion.";

  // Removing an attribute should increment DomTreeVersion.
  version_before = document.DomTreeVersion();
  target->removeAttribute(html_names::kClassAttr);
  EXPECT_EQ(document.DomTreeVersion(), version_before + 1)
      << "removeAttribute should increment DomTreeVersion.";
}

// Provide assertion-prettify function for gtest.
namespace focusgroup {
void PrintTo(FocusgroupFlags flags, std::ostream* os) {
  *os << FocusgroupFlagsToStringForTesting(flags).Utf8().c_str();
}
void PrintTo(FocusgroupData data, std::ostream* os) {
  *os << FocusgroupDataToStringForTesting(data).Utf8().c_str();
}
}  // namespace focusgroup

TEST_F(ElementTest, TrackPasswordTrackingElementRectCSSHeuristic) {
  ScopedAIPageContentTrackedElementsPasswordForTest scoped_feature(true);

  viz::TrackedElementFeature tracking_feature =
      viz::TrackedElementFeature::kPasswordTracking;

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<div id=test>abc</div>");
  auto* div = To<Element>(GetElementById("test"));
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_FALSE(div->GetTrackedElementSubRect(tracking_feature));

  // Applying -webkit-text-security should trigger tracking.
  div->setAttribute(html_names::kStyleAttr,
                    AtomicString("-webkit-text-security: disc;"));
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_TRUE(div->GetTrackedElementSubRect(tracking_feature));

  // Removing the style should not clear the "has ever been" state.
  div->removeAttribute(html_names::kStyleAttr);
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_TRUE(div->GetTrackedElementSubRect(tracking_feature));
}

TEST_F(ElementTest, CloneKeepsPasswordTrackingCSSHeuristic) {
  ScopedAIPageContentTrackedElementsPasswordForTest scoped_feature(true);

  viz::TrackedElementFeature tracking_feature =
      viz::TrackedElementFeature::kPasswordTracking;

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<div id=test>abc</div><template id=tmpl></template>");
  auto* div = To<Element>(GetElementById("test"));
  auto* tmpl = To<Element>(GetElementById("tmpl"));
  div->SetHasBeenHeuristicCustomPasswordCSS();
  tmpl->SetHasBeenHeuristicCustomPasswordCSS();

  for (Element* source : {div, tmpl}) {
    Element& clone = source->CloneWithoutChildren();
    EXPECT_TRUE(clone.HasBeenHeuristicCustomPasswordCSS());
    EXPECT_TRUE(clone.GetTrackedElementSubRect(tracking_feature));
  }
}

TEST_F(ElementTest, OverscrollBackdropPseudoElement) {
  {
    ScopedOverscrollAreasForTest enabled(true);

    GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
      <style>
      #menu::backdrop { display: block; }
      </style>
      <div id="container" overscrollcontainer>
        <div id="menu" overscrollarea></div>
      </div>
      <button command="toggle-overscroll" commandfor="menu"></button>
      )HTML");

    GetDocument().UpdateStyleAndLayoutTree();

    Element* menu = GetElementById("menu");
    ASSERT_NE(menu, nullptr);

    // ::backdrop should be generated under ::-internal-overscroll-area-parent.
    PseudoElement* backdrop =
        menu->GetPseudoElement(PseudoId::kPseudoIdBackdrop);
    ASSERT_NE(backdrop, nullptr);
    PseudoElement* overscroll_parent =
        menu->GetPseudoElement(PseudoId::kPseudoIdOverscrollAreaParent);
    ASSERT_NE(overscroll_parent, nullptr);
    ASSERT_NE(backdrop->GetLayoutObject(), nullptr);
    EXPECT_EQ(backdrop->GetLayoutObject()->Parent(),
              overscroll_parent->GetLayoutObject());
  }

  {
    ScopedOverscrollAreasForTest disabled(false);

    GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
      <style>
      #menu::backdrop { display: block; }
      </style>
      <div id="container" overscrollcontainer>
        <div id="menu" overscrollarea></div>
      </div>
      <button command="toggle-overscroll" commandfor="menu"></button>
      )HTML");

    GetDocument().UpdateStyleAndLayoutTree();

    Element* menu = GetElementById("menu");
    ASSERT_NE(menu, nullptr);

    // ::backdrop should NOT be generated when OverscrollAreas is disabled.
    EXPECT_EQ(menu->GetPseudoElement(PseudoId::kPseudoIdBackdrop), nullptr);
  }
}

class DetachOriginatingElementListener : public NativeEventListener {
 public:
  explicit DetachOriginatingElementListener(Element* element)
      : element_(element) {}
  void Invoke(ExecutionContext*, Event* event) override { element_->remove(); }
  void Trace(Visitor* visitor) const override {
    visitor->Trace(element_);
    NativeEventListener::Trace(visitor);
  }

 private:
  Member<Element> element_;
};

TEST_F(ElementTest, OverscrollBackdropClickDisposeCrash) {
  ScopedOverscrollAreasForTest enabled(true);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
    #menu::backdrop { display: block; }
    </style>
    <div id="container" overscrollcontainer>
      <div id="menu" overscrollarea></div>
    </div>
    <button command="toggle-overscroll" commandfor="menu"></button>
  )HTML");

  GetDocument().UpdateStyleAndLayoutTree();

  Element* menu = GetElementById("menu");
  ASSERT_NE(menu, nullptr);

  PseudoElement* backdrop = menu->GetPseudoElement(PseudoId::kPseudoIdBackdrop);
  ASSERT_NE(backdrop, nullptr);

  auto* listener = MakeGarbageCollected<DetachOriginatingElementListener>(menu);
  menu->addEventListener(event_type_names::kClick, listener,
                         /*use_capture=*/false);

  Event* event = Event::Create(event_type_names::kClick);

  backdrop->DispatchEvent(*event);
}

TEST_F(ElementTest, DelegatesFocusWasLastFocusFromUserGesture) {
  SetBodyContent("<div id='host'></div>");
  ShadowRoot* shadow_root =
      SetShadowContent("<div id='probe' contenteditable='true'></div>", "host");
  shadow_root->SetDelegatesFocus(true);
  UpdateAllLifecyclePhasesForTest();

  Element* host = GetElementById("host");
  Element* probe = shadow_root->getElementById(AtomicString("probe"));
  ASSERT_TRUE(host);
  ASSERT_TRUE(probe);

  EXPECT_FALSE(probe->WasLastFocusFromUserGesture());

  host->Focus();
  EXPECT_EQ(probe, GetDocument().FocusedElement());
  EXPECT_FALSE(probe->WasLastFocusFromUserGesture());

  probe->blur();
  EXPECT_NE(probe, GetDocument().FocusedElement());

  host->Focus(FocusParams(SelectionBehaviorOnFocus::kRestore,
                          mojom::blink::FocusType::kScript, nullptr));
  EXPECT_EQ(probe, GetDocument().FocusedElement());
  EXPECT_FALSE(probe->WasLastFocusFromUserGesture());

  probe->blur();
  EXPECT_NE(probe, GetDocument().FocusedElement());

  host->Focus(FocusParams(SelectionBehaviorOnFocus::kRestore,
                          mojom::blink::FocusType::kMouse, nullptr));
  EXPECT_EQ(probe, GetDocument().FocusedElement());
  EXPECT_TRUE(probe->WasLastFocusFromUserGesture());
}

TEST_F(ElementTest, FreezeHoverForOpenPopup) {
  SetBodyContent("<select id=owner><option>One</option></select>");
  auto* owner = To<HTMLSelectElement>(GetElementById("owner"));
  ASSERT_NE(owner, nullptr);

  GetDocument().UpdateHoverActiveState(/*is_active=*/false,
                                       /*update_active_chain=*/true, owner);
  EXPECT_TRUE(owner->IsHovered());

  owner->SetFreezeHoverForOpenPopup(true);

  // The cursor moves off the owner (e.g. over the owner window next to the
  // popup); the frozen hover state must survive.
  GetDocument().UpdateHoverActiveState(/*is_active=*/false,
                                       /*update_active_chain=*/true,
                                       GetDocument().body());
  EXPECT_TRUE(owner->IsHovered());

  // Closing the popup re-syncs with the document's hover chain, which no
  // longer contains the owner.
  owner->SetFreezeHoverForOpenPopup(false);
  EXPECT_FALSE(owner->IsHovered());
}

// If the cursor is still over the owner when the popup closes, the hover state
// must be preserved rather than cleared by the re-sync.
TEST_F(ElementTest, FreezeHoverForOpenPopupKeepsHoverWhenStillHovered) {
  SetBodyContent("<input id=owner type=color>");
  auto* owner = To<HTMLFormControlElement>(GetElementById("owner"));
  ASSERT_NE(owner, nullptr);

  GetDocument().UpdateHoverActiveState(/*is_active=*/false,
                                       /*update_active_chain=*/true, owner);
  owner->SetFreezeHoverForOpenPopup(true);
  owner->SetFreezeHoverForOpenPopup(false);
  EXPECT_TRUE(owner->IsHovered());
}

TEST_F(ElementTest,
       FreezeHoverForOpenPopupKeepsHoverWhenStillHoveredDateInput) {
  SetBodyContent("<input id=owner type=date>");
  auto* owner = To<HTMLFormControlElement>(GetElementById("owner"));
  ASSERT_NE(owner, nullptr);

  GetDocument().UpdateHoverActiveState(/*is_active=*/false,
                                       /*update_active_chain=*/true, owner);
  owner->SetFreezeHoverForOpenPopup(true);
  owner->SetFreezeHoverForOpenPopup(false);
  EXPECT_TRUE(owner->IsHovered());
}

namespace {

// Helper observer used in unit tests to simulate re-entrant script execution
// that mutates another element's attributes while an attribute update is
// in-flight (simulating what can happen when pausing at a DOM breakpoint in the
// DevTools debugger).
class AttributeReallocatingIdObserver final : public IdTargetObserver {
 public:
  AttributeReallocatingIdObserver(IdTargetObserverRegistry& registry,
                                  const AtomicString& id,
                                  Element* element)
      : IdTargetObserver(registry, id), element_(element) {}

  void IdTargetChanged() override {
    for (unsigned i = 0; i < 8; ++i) {
      element_->setAttribute(
          QualifiedName(g_null_atom, AtomicString(String::Number(i) + "pad"),
                        g_null_atom),
          AtomicString("1"));
    }
  }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(element_);
    IdTargetObserver::Trace(visitor);
  }

 private:
  Member<Element> element_;
};

}  // namespace

TEST_F(ElementTest, AppendAttributeInternalWithAliasedAttributeValue) {
  SetBodyContent(
      "<div class=init a=1 b=2 c=3 d=4></div>"
      "<img name=named-img>");
  auto* source = To<Element>(GetDocument().body()->firstChild());
  auto* target = To<Element>(source->nextSibling());
  ASSERT_NE(source, nullptr);
  ASSERT_NE(target, nullptr);

  // Appending an attribute from another element's FastGetAttribute() without
  // reallocation preserves the attribute value.
  target->setAttribute(html_names::kTitleAttr,
                       source->FastGetAttribute(html_names::kClassAttr));
  EXPECT_EQ(AtomicString("init"), target->getAttribute(html_names::kTitleAttr));

  // 1. Self-aliased inline-to-heap reallocation (4 -> 8) and heap-to-heap
  // reallocation (8 -> 16) during `Attributes().Append()`.
  Element* element = GetDocument().CreateElementForBinding(AtomicString("div"));
  GetDocument().body()->AppendChild(element);
  element->setAttribute(html_names::kTitleAttr, AtomicString("sample-id"));
  for (const char* name : {"data-a0", "data-a1", "data-a2"}) {
    element->setAttribute(
        QualifiedName(g_null_atom, AtomicString(name), g_null_atom),
        AtomicString("0"));
  }
  ASSERT_EQ(4u, element->AttributesWithoutUpdate().size());

  // Appending `id` from `element->FastGetAttribute(kTitleAttr)` reallocates the
  // 4-element inline buffer to an 8-element heap buffer before
  // `DidAddAttribute()` runs.
  element->setAttribute(html_names::kIdAttr,
                        element->FastGetAttribute(html_names::kTitleAttr));
  EXPECT_EQ(AtomicString("sample-id"), element->GetIdAttribute());
  EXPECT_EQ(AtomicString("sample-id"), element->IdForStyleResolution());
  EXPECT_EQ(element, GetDocument().getElementById(AtomicString("sample-id")));

  for (const char* name : {"data-a3", "data-a4", "data-a5"}) {
    element->setAttribute(
        QualifiedName(g_null_atom, AtomicString(name), g_null_atom),
        AtomicString("1"));
  }
  ASSERT_EQ(8u, element->AttributesWithoutUpdate().size());

  // Appending `class` from `element->FastGetAttribute(kTitleAttr)` reallocates
  // and frees the 8-element heap buffer before `DidAddAttribute()` runs.
  element->setAttribute(html_names::kClassAttr,
                        element->FastGetAttribute(html_names::kTitleAttr));
  EXPECT_EQ(AtomicString("sample-id"),
            element->getAttribute(html_names::kClassAttr));
  EXPECT_TRUE(element->ClassNames().Contains(AtomicString("sample-id")));

  // 2. Cross-element aliased value when an IdTargetObserver reallocates
  // `source`'s heap-allocated UniqueElementData (size == capacity == 5) during
  // `DidAddAttribute()` before named item registration completes.
  // This simulates an in-flight mutation of `source`'s attributes (as can occur
  // when pausing in the DevTools debugger) without requiring a DevTools
  // session.
  MakeGarbageCollected<AttributeReallocatingIdObserver>(
      GetDocument().EnsureIdTargetObserverRegistry(),
      AtomicString("observed-id"), source);
  source->setAttribute(html_names::kClassAttr, AtomicString("observed-id"));
  target->setAttribute(html_names::kIdAttr,
                       source->FastGetAttribute(html_names::kClassAttr));
  EXPECT_EQ(AtomicString("observed-id"), target->GetIdAttribute());
  EXPECT_EQ(target, GetDocument().getElementById(AtomicString("observed-id")));
  EXPECT_TRUE(To<HTMLDocument>(GetDocument())
                  .HasNamedItem(AtomicString("observed-id")));
}

}  // namespace blink
