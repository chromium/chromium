// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/accessibility/ax_object.h"

#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "testing/gmock/include/gmock/gmock-matchers.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/frame/user_activation_notification_type.mojom-shared.h"
#include "third_party/blink/public/web/web_ax_object.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_keyboard_event_init.h"
#include "third_party/blink/renderer/core/css/css_property_names.h"
#include "third_party/blink/renderer/core/css/css_value.h"
#include "third_party/blink/renderer/core/css/properties/css_property.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_utilities.h"
#include "third_party/blink/renderer/core/dom/dom_node_ids.h"
#include "third_party/blink/renderer/core/dom/node-inl.h"
#include "third_party/blink/renderer/core/dom/pseudo_element.h"
#include "third_party/blink/renderer/core/events/keyboard_event.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/fullscreen/fullscreen.h"
#include "third_party/blink/renderer/core/html/custom/element_internals.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/forms/html_option_element.h"
#include "third_party/blink/renderer/core/html/forms/html_select_element.h"
#include "third_party/blink/renderer/core/html/html_dialog_element.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/html/media/html_media_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/keywords.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/modules/accessibility/ax_node_object.h"
#include "third_party/blink/renderer/modules/accessibility/ax_object-inl.h"
#include "third_party/blink/renderer/modules/accessibility/ax_object_cache_impl.h"
#include "third_party/blink/renderer/modules/accessibility/testing/accessibility_selection_test.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "ui/accessibility/ax_action_data.h"
#include "ui/accessibility/ax_mode.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/accessibility/ax_tree_id.h"
#include "ui/gfx/geometry/transform.h"

namespace blink {
namespace test {

using testing::Each;
using testing::Property;
using testing::SafeMatcherCast;

TEST_F(AccessibilityTest, GetClosestElementChecksStartingNode) {
  SetBodyInnerHTML(R"HTML(<button id="button">button</button>)HTML");

  const AXObject* button = GetAXObjectByElementId("button");
  ASSERT_NE(nullptr, button);
  const Element* closestElement = button->GetClosestElement();
  ASSERT_NE(nullptr, closestElement);

  EXPECT_TRUE(closestElement == button->GetElement());
}

TEST_F(AccessibilityTest, GetClosestElementSearchesAmongAncestors) {
  SetBodyInnerHTML(R"HTML(
        <style>
        button::before{
            content: "Content";
        }
        </style>
        <button id="button">button</button>
      )HTML");

  AXObject* button = GetAXObjectByElementId("button");
  button->LoadInlineTextBoxes();
  // Guaranteed to have no element since this should be the AX node created from
  // pseudo-element content
  const AXObject* nodeWithNoElement =
      button->DeepestFirstChildIncludingIgnored()->ParentObject();
  ASSERT_EQ(nullptr, nodeWithNoElement->GetElement());

  EXPECT_EQ(nodeWithNoElement->GetClosestElement(),
            button->GetElement()->GetPseudoElement(kPseudoIdBefore));
}

TEST_F(AccessibilityTest, IsEditableInTextField) {
  SetBodyInnerHTML(R"HTML(
      <input type="text" id="input" value="Test">
      <textarea id="textarea">
        Test
      </textarea>)HTML");

  const AXObject* root = GetAXRootObject();
  ASSERT_NE(nullptr, root);
  const AXObject* input = GetAXObjectByElementId("input");
  ASSERT_NE(nullptr, input);
  const AXObject* input_text =
      input->FirstChildIncludingIgnored()->UnignoredChildAtSlow(0);
  ASSERT_NE(nullptr, input_text);
  ASSERT_EQ(ax::mojom::blink::Role::kStaticText, input_text->RoleValue());
  const AXObject* textarea = GetAXObjectByElementId("textarea");
  ASSERT_NE(nullptr, textarea);
  const AXObject* textarea_text =
      textarea->FirstChildIncludingIgnored()->UnignoredChildAtSlow(0);
  ASSERT_NE(nullptr, textarea_text);
  ASSERT_EQ(ax::mojom::blink::Role::kStaticText, textarea_text->RoleValue());

  EXPECT_FALSE(root->IsEditable());
  EXPECT_TRUE(input->IsEditable());
  EXPECT_TRUE(input_text->IsEditable());
  EXPECT_TRUE(textarea->IsEditable());
  EXPECT_TRUE(textarea_text->IsEditable());

  EXPECT_FALSE(root->IsEditableRoot());
  EXPECT_FALSE(input->IsEditableRoot());
  EXPECT_FALSE(input_text->IsEditableRoot());
  EXPECT_FALSE(textarea->IsEditableRoot());
  EXPECT_FALSE(textarea_text->IsEditableRoot());

  EXPECT_FALSE(root->HasContentEditableAttributeSet());
  EXPECT_FALSE(input->HasContentEditableAttributeSet());
  EXPECT_FALSE(input_text->HasContentEditableAttributeSet());
  EXPECT_FALSE(textarea->HasContentEditableAttributeSet());
  EXPECT_FALSE(textarea_text->HasContentEditableAttributeSet());

  EXPECT_FALSE(root->IsMultiline());
  EXPECT_FALSE(input->IsMultiline());
  EXPECT_FALSE(input_text->IsMultiline());
  EXPECT_TRUE(textarea->IsMultiline());
  EXPECT_FALSE(textarea_text->IsMultiline());

  EXPECT_FALSE(root->IsRichlyEditable());
  EXPECT_FALSE(input->IsRichlyEditable());
  EXPECT_FALSE(input_text->IsRichlyEditable());
  EXPECT_FALSE(textarea->IsRichlyEditable());
  EXPECT_FALSE(textarea_text->IsRichlyEditable());
}

TEST_F(AccessibilityTest, IsEditableInTextFieldInCanvas) {
  // Script is required to create a real LayoutHTMLCanvas, see:
  // `HTMLCanvasElement::CreateLayoutObject`.
  GetDocument().GetSettings()->SetScriptEnabled(true);
  SetBodyInnerHTML(R"HTML(
    <canvas id="canvas" width="300" height="300">
      <input type="text" id="input" value="test"/>
    </canvas>
  )HTML");

  const AXObject* root = GetAXRootObject();
  ASSERT_NE(nullptr, root);
  const AXObject* input = GetAXObjectByElementId("input");
  ASSERT_NE(nullptr, input);
  const AXObject* input_text =
      input->FirstChildIncludingIgnored()->UnignoredChildAtSlow(0);
  ASSERT_NE(nullptr, input_text);
  ASSERT_EQ("test", input_text->GetNode()->nodeValue());
  EXPECT_EQ(ax::mojom::blink::Role::kStaticText, input_text->RoleValue());
}

TEST_F(AccessibilityTest, IsEditableInTextFieldWithContentEditableTrue) {
  SetBodyInnerHTML(R"HTML(
      <!-- This is technically an authoring error, but we should still handle
           it correctly. -->
      <input type="text" id="input" value="Test" contenteditable="true">
      <textarea id="textarea" contenteditable="true">
        Test
      </textarea>)HTML");

  const AXObject* root = GetAXRootObject();
  ASSERT_NE(nullptr, root);
  const AXObject* input = GetAXObjectByElementId("input");
  ASSERT_NE(nullptr, input);
  const AXObject* input_text =
      input->FirstChildIncludingIgnored()->UnignoredChildAtSlow(0);
  ASSERT_NE(nullptr, input_text);
  ASSERT_EQ(ax::mojom::blink::Role::kStaticText, input_text->RoleValue());
  const AXObject* textarea = GetAXObjectByElementId("textarea");
  ASSERT_NE(nullptr, textarea);
  const AXObject* textarea_text =
      textarea->FirstChildIncludingIgnored()->UnignoredChildAtSlow(0);
  ASSERT_NE(nullptr, textarea_text);
  ASSERT_EQ(ax::mojom::blink::Role::kStaticText, textarea_text->RoleValue());

  EXPECT_FALSE(root->IsEditable());
  EXPECT_TRUE(input->IsEditable());
  EXPECT_TRUE(input_text->IsEditable());
  EXPECT_TRUE(textarea->IsEditable());
  EXPECT_TRUE(textarea_text->IsEditable());

  EXPECT_FALSE(root->IsEditableRoot());
  EXPECT_FALSE(input->IsEditableRoot());
  EXPECT_FALSE(input_text->IsEditableRoot());
  EXPECT_FALSE(textarea->IsEditableRoot());
  EXPECT_FALSE(textarea_text->IsEditableRoot());

  EXPECT_FALSE(root->HasContentEditableAttributeSet());
  EXPECT_TRUE(input->HasContentEditableAttributeSet());
  EXPECT_FALSE(input_text->HasContentEditableAttributeSet());
  EXPECT_TRUE(textarea->HasContentEditableAttributeSet());
  EXPECT_FALSE(textarea_text->HasContentEditableAttributeSet());

  EXPECT_FALSE(root->IsMultiline());
  EXPECT_FALSE(input->IsMultiline());
  EXPECT_FALSE(input_text->IsMultiline());
  EXPECT_TRUE(textarea->IsMultiline());
  EXPECT_FALSE(textarea_text->IsMultiline());

  EXPECT_FALSE(root->IsRichlyEditable());
  EXPECT_FALSE(input->IsRichlyEditable());
  EXPECT_FALSE(input_text->IsRichlyEditable());
  EXPECT_FALSE(textarea->IsRichlyEditable());
  EXPECT_FALSE(textarea_text->IsRichlyEditable());
}

TEST_F(AccessibilityTest, IsEditableInContentEditable) {
  // On purpose, also add the textbox role to ensure that it won't affect the
  // contenteditable state.
  SetBodyInnerHTML(R"HTML(
      <div role="textbox" contenteditable="true" id="outerContenteditable">
        Test
        <div contenteditable="plaintext-only" id="innerContenteditable">
          Test
        </div>
      </div>)HTML");

  const AXObject* root = GetAXRootObject();
  ASSERT_NE(nullptr, root);
  const AXObject* outer_contenteditable =
      GetAXObjectByElementId("outerContenteditable");
  ASSERT_NE(nullptr, outer_contenteditable);
  const AXObject* outer_contenteditable_text =
      outer_contenteditable->UnignoredChildAtSlow(0);
  ASSERT_NE(nullptr, outer_contenteditable_text);
  ASSERT_EQ(ax::mojom::blink::Role::kStaticText,
            outer_contenteditable_text->RoleValue());
  const AXObject* inner_contenteditable =
      GetAXObjectByElementId("innerContenteditable");
  ASSERT_NE(nullptr, inner_contenteditable);
  const AXObject* inner_contenteditable_text =
      inner_contenteditable->UnignoredChildAtSlow(0);
  ASSERT_NE(nullptr, inner_contenteditable_text);
  ASSERT_EQ(ax::mojom::blink::Role::kStaticText,
            inner_contenteditable_text->RoleValue());

  EXPECT_FALSE(root->IsEditable());
  EXPECT_TRUE(outer_contenteditable->IsEditable());
  EXPECT_TRUE(outer_contenteditable_text->IsEditable());
  EXPECT_TRUE(inner_contenteditable->IsEditable());
  EXPECT_TRUE(inner_contenteditable_text->IsEditable());

  EXPECT_FALSE(root->IsEditableRoot());
  EXPECT_TRUE(outer_contenteditable->IsEditableRoot());
  EXPECT_FALSE(outer_contenteditable_text->IsEditableRoot());
  EXPECT_TRUE(inner_contenteditable->IsEditableRoot());
  EXPECT_FALSE(inner_contenteditable_text->IsEditableRoot());

  EXPECT_FALSE(root->HasContentEditableAttributeSet());
  EXPECT_TRUE(outer_contenteditable->HasContentEditableAttributeSet());
  EXPECT_FALSE(outer_contenteditable_text->HasContentEditableAttributeSet());
  EXPECT_TRUE(inner_contenteditable->HasContentEditableAttributeSet());
  EXPECT_FALSE(inner_contenteditable_text->HasContentEditableAttributeSet());

  EXPECT_FALSE(root->IsMultiline());
  EXPECT_TRUE(outer_contenteditable->IsMultiline());
  EXPECT_FALSE(outer_contenteditable_text->IsMultiline());
  EXPECT_TRUE(inner_contenteditable->IsMultiline());
  EXPECT_FALSE(inner_contenteditable_text->IsMultiline());

  EXPECT_FALSE(root->IsRichlyEditable());
  EXPECT_TRUE(outer_contenteditable->IsRichlyEditable());
  EXPECT_TRUE(outer_contenteditable_text->IsRichlyEditable());
  // contenteditable="plaintext-only".
  EXPECT_FALSE(inner_contenteditable->IsRichlyEditable());
  EXPECT_FALSE(inner_contenteditable_text->IsRichlyEditable());
}

TEST_F(AccessibilityTest, IsEditableInCanvasFallback) {
  // Script is required to create a real LayoutHTMLCanvas, see:
  // `HTMLCanvasElement::CreateLayoutObject`.
  GetDocument().GetSettings()->SetScriptEnabled(true);
  SetBodyInnerHTML(R"HTML(
      <canvas id="canvas" width="300" height="300">
        <input id="input" value="Test">
        <div contenteditable="true" id="outerContenteditable">
          Test
          <div contenteditable="plaintext-only" id="innerContenteditable">
            Test
          </div>
        </div>
      </canvas>)HTML");

  const AXObject* root = GetAXRootObject();
  ASSERT_NE(nullptr, root);
  const AXObject* canvas = GetAXObjectByElementId("canvas");
  ASSERT_NE(nullptr, canvas);
  const AXObject* input = GetAXObjectByElementId("input");
  ASSERT_NE(nullptr, input);
  const AXObject* input_text =
      input->FirstChildIncludingIgnored()->UnignoredChildAtSlow(0);
  ASSERT_NE(nullptr, input_text);
  ASSERT_EQ(ax::mojom::blink::Role::kStaticText, input_text->RoleValue());
  const AXObject* outer_contenteditable =
      GetAXObjectByElementId("outerContenteditable");
  ASSERT_NE(nullptr, outer_contenteditable);
  const AXObject* outer_contenteditable_text =
      outer_contenteditable->UnignoredChildAtSlow(0);
  ASSERT_NE(nullptr, outer_contenteditable_text);
  ASSERT_EQ(ax::mojom::blink::Role::kStaticText,
            outer_contenteditable_text->RoleValue());
  const AXObject* inner_contenteditable =
      GetAXObjectByElementId("innerContenteditable");
  ASSERT_NE(nullptr, inner_contenteditable);
  const AXObject* inner_contenteditable_text =
      inner_contenteditable->UnignoredChildAtSlow(0);
  ASSERT_NE(nullptr, inner_contenteditable_text);
  ASSERT_EQ(ax::mojom::blink::Role::kStaticText,
            inner_contenteditable_text->RoleValue());

  EXPECT_FALSE(root->IsEditable());
  EXPECT_FALSE(canvas->IsEditable());
  EXPECT_TRUE(input->IsEditable());
  EXPECT_TRUE(input_text->IsEditable());
  EXPECT_TRUE(outer_contenteditable->IsEditable());
  EXPECT_TRUE(outer_contenteditable_text->IsEditable());
  EXPECT_TRUE(inner_contenteditable->IsEditable());
  EXPECT_TRUE(inner_contenteditable_text->IsEditable());

  EXPECT_FALSE(root->IsEditableRoot());
  EXPECT_FALSE(canvas->IsEditableRoot());
  EXPECT_FALSE(input->IsEditableRoot());
  EXPECT_FALSE(input_text->IsEditableRoot());
  EXPECT_TRUE(outer_contenteditable->IsEditableRoot());
  EXPECT_FALSE(outer_contenteditable_text->IsEditableRoot());
  EXPECT_TRUE(inner_contenteditable->IsEditableRoot());
  EXPECT_FALSE(inner_contenteditable_text->IsEditableRoot());

  EXPECT_FALSE(root->HasContentEditableAttributeSet());
  EXPECT_FALSE(canvas->HasContentEditableAttributeSet());
  EXPECT_FALSE(input->HasContentEditableAttributeSet());
  EXPECT_FALSE(input_text->HasContentEditableAttributeSet());
  EXPECT_TRUE(outer_contenteditable->HasContentEditableAttributeSet());
  EXPECT_FALSE(outer_contenteditable_text->HasContentEditableAttributeSet());
  EXPECT_TRUE(inner_contenteditable->HasContentEditableAttributeSet());
  EXPECT_FALSE(inner_contenteditable_text->HasContentEditableAttributeSet());

  EXPECT_FALSE(root->IsMultiline());
  EXPECT_FALSE(canvas->IsMultiline());
  EXPECT_FALSE(input->IsMultiline());
  EXPECT_FALSE(input_text->IsMultiline());
  EXPECT_TRUE(outer_contenteditable->IsMultiline());
  EXPECT_FALSE(outer_contenteditable_text->IsMultiline());
  EXPECT_TRUE(inner_contenteditable->IsMultiline());
  EXPECT_FALSE(inner_contenteditable_text->IsMultiline());

  EXPECT_FALSE(root->IsRichlyEditable());
  EXPECT_FALSE(canvas->IsRichlyEditable());
  EXPECT_FALSE(input->IsRichlyEditable());
  EXPECT_FALSE(input_text->IsRichlyEditable());
  EXPECT_TRUE(outer_contenteditable->IsRichlyEditable());
  EXPECT_TRUE(outer_contenteditable_text->IsRichlyEditable());
  EXPECT_FALSE(inner_contenteditable->IsRichlyEditable());
  EXPECT_FALSE(inner_contenteditable_text->IsRichlyEditable());
}

TEST_F(AccessibilityTest, DetachedIsIgnored) {
  SetBodyInnerHTML(R"HTML(<button id="button">button</button>)HTML");

  const AXObject* root = GetAXRootObject();
  ASSERT_NE(nullptr, root);
  AXObject* button = GetAXObjectByElementId("button");
  ASSERT_NE(nullptr, button);

  EXPECT_FALSE(button->IsDetached());
  EXPECT_FALSE(button->IsIgnored());
  GetAXObjectCache().Remove(button->GetNode());
  EXPECT_TRUE(button->IsDetached());
  EXPECT_TRUE(button->IsIgnored());
  EXPECT_FALSE(button->IsIgnoredButIncludedInTree());
}

// Runs with the linear walk in UnignoredChildrenSlow() enabled and disabled, so
// that both walks are checked against the same expected children.
class AccessibilityUnignoredChildrenTest
    : public AccessibilityTest,
      public testing::WithParamInterface<bool> {
 protected:
  AccessibilityUnignoredChildrenTest() : linear_walk_(GetParam()) {}

  // Returns the ids of the elements of `object`'s unignored children.
  static std::vector<std::string> UnignoredChildIds(const AXObject& object) {
    std::vector<std::string> ids;
    for (const auto& child : object.UnignoredChildrenSlow()) {
      const Element* element = child->GetElement();
      ids.push_back(element ? element->GetIdAttribute().GetString().Utf8()
                            : child->ToString().Utf8());
    }
    return ids;
  }

 private:
  ScopedAccessibilityLinearUnignoredChildrenForTest linear_walk_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         AccessibilityUnignoredChildrenTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return std::string(info.param ? "LinearWalk"
                                                         : "SiblingWalk");
                         });

TEST_P(AccessibilityUnignoredChildrenTest, UnignoredChildren) {
  SetBodyInnerHTML(R"HTML(This is a test with
                   <p role="presentation">
                     ignored objects
                   </p>
                   <p>
                     which are at multiple
                   </p>
                   <p role="presentation">
                     <p role="presentation">
                       depth levels
                     </p>
                     in the accessibility tree.
                   </p>)HTML");

  const AXObject* ax_body = GetAXRootObject()->FirstChildIncludingIgnored();
  ASSERT_NE(nullptr, ax_body);

  ASSERT_EQ(5, ax_body->UnignoredChildCountSlow());
  EXPECT_EQ(ax::mojom::blink::Role::kStaticText,
            ax_body->UnignoredChildAtSlow(0)->RoleValue());
  EXPECT_EQ("This is a test with",
            ax_body->UnignoredChildAtSlow(0)->ComputedName());
  EXPECT_EQ(ax::mojom::blink::Role::kStaticText,
            ax_body->UnignoredChildAtSlow(1)->RoleValue());
  EXPECT_EQ("ignored objects", ax_body->UnignoredChildAtSlow(1)->ComputedName());
  EXPECT_EQ(ax::mojom::blink::Role::kParagraph,
            ax_body->UnignoredChildAtSlow(2)->RoleValue());
  EXPECT_EQ(ax::mojom::blink::Role::kStaticText,
            ax_body->UnignoredChildAtSlow(3)->RoleValue());
  EXPECT_EQ("depth levels", ax_body->UnignoredChildAtSlow(3)->ComputedName());
  EXPECT_EQ(ax::mojom::blink::Role::kStaticText,
            ax_body->UnignoredChildAtSlow(4)->RoleValue());
  EXPECT_EQ("in the accessibility tree.",
            ax_body->UnignoredChildAtSlow(4)->ComputedName());
}

TEST_P(AccessibilityUnignoredChildrenTest, NestedIgnoredObjects) {
  SetBodyInnerHTML(R"HTML(
    <div id="first" role="none" lang="en"><button id="a">a</button></div>
    <button id="b">b</button>
    <div id="outer" role="none" lang="en">
      <div id="middle" role="none" lang="en">
        <div id="inner" role="none" lang="en"><button id="c">c</button></div>
        <button id="d">d</button>
      </div>
      <div id="empty" role="none" lang="en"></div>
      <button id="e">e</button>
    </div>
    <div id="hidden" aria-hidden="true" lang="fr"><button>hidden</button></div>
    <div id="last" role="none" lang="en"><button id="f">f</button></div>
  )HTML");

  for (const char* id :
       {"first", "outer", "middle", "inner", "empty", "hidden", "last"}) {
    const AXObject* object = GetAXObjectByElementId(id);
    ASSERT_NE(nullptr, object) << id;
    ASSERT_TRUE(object->IsIgnoredButIncludedInTree()) << id;
  }

  // Each ignored object is replaced by its unignored descendants, in order, at
  // any depth. An empty or hidden ignored subtree contributes nothing.
  EXPECT_THAT(UnignoredChildIds(*GetAXBodyObject()),
              testing::ElementsAre("a", "b", "c", "d", "e", "f"));
  EXPECT_THAT(UnignoredChildIds(*GetAXObjectByElementId("outer")),
              testing::ElementsAre("c", "d", "e"));
  EXPECT_THAT(UnignoredChildIds(*GetAXObjectByElementId("middle")),
              testing::ElementsAre("c", "d"));
  EXPECT_THAT(UnignoredChildIds(*GetAXObjectByElementId("empty")),
              testing::ElementsAre());
  EXPECT_THAT(UnignoredChildIds(*GetAXObjectByElementId("hidden")),
              testing::ElementsAre());
}

TEST_F(AccessibilityTest, SimpleTreeNavigation) {
  SetBodyInnerHTML(R"HTML(<input id="input" type="text" value="value">
                   <div id="ignored_a" aria-hidden="true" lang="en-US"></div>
                   <p id="paragraph">hello<br id="br">there</p>
                   <span id="ignored_b" aria-hidden="true" lang="fr-CA"></span>
                   <button id="button">button</button>)HTML");

  AXObject* body = GetAXBodyObject();
  ASSERT_NE(nullptr, body);
  body->LoadInlineTextBoxes();
  const AXObject* input = GetAXObjectByElementId("input");
  ASSERT_NE(nullptr, input);
  ASSERT_NE(nullptr, GetAXObjectByElementId("ignored_a"));
  ASSERT_TRUE(GetAXObjectByElementId("ignored_a")->IsIgnored());
  const AXObject* paragraph = GetAXObjectByElementId("paragraph");
  ASSERT_NE(nullptr, paragraph);
  const AXObject* br = GetAXObjectByElementId("br");
  ASSERT_NE(nullptr, br);
  ASSERT_NE(nullptr, GetAXObjectByElementId("ignored_b"));
  ASSERT_TRUE(GetAXObjectByElementId("ignored_b")->IsIgnored());
  const AXObject* button = GetAXObjectByElementId("button");
  ASSERT_NE(nullptr, button);

  EXPECT_EQ(input, body->FirstChildIncludingIgnored());
  EXPECT_EQ(button, body->LastChildIncludingIgnored());

  ASSERT_NE(nullptr, paragraph->FirstChildIncludingIgnored());
  EXPECT_EQ(ax::mojom::Role::kStaticText,
            paragraph->FirstChildIncludingIgnored()->RoleValue());
  ASSERT_NE(nullptr, paragraph->LastChildIncludingIgnored());
  EXPECT_EQ(ax::mojom::Role::kStaticText,
            paragraph->LastChildIncludingIgnored()->RoleValue());
  ASSERT_NE(nullptr, paragraph->FirstChildIncludingIgnored()->ParentObject());
  EXPECT_EQ(ax::mojom::Role::kStaticText,
            paragraph->DeepestFirstChildIncludingIgnored()
                ->ParentObject()
                ->RoleValue());
  ASSERT_NE(nullptr,
            paragraph->DeepestLastChildIncludingIgnored()->ParentObject());
  EXPECT_EQ(ax::mojom::Role::kStaticText,
            paragraph->DeepestLastChildIncludingIgnored()
                ->ParentObject()
                ->RoleValue());

  EXPECT_EQ(paragraph->PreviousSiblingIncludingIgnored(),
            GetAXObjectByElementId("ignored_a"));
  EXPECT_EQ(GetAXObjectByElementId("ignored_a"),
            input->NextSiblingIncludingIgnored());
  ASSERT_NE(nullptr, br->NextSiblingIncludingIgnored());
  EXPECT_EQ(ax::mojom::Role::kStaticText,
            br->NextSiblingIncludingIgnored()->RoleValue());
  ASSERT_NE(nullptr, br->PreviousSiblingIncludingIgnored());
  EXPECT_EQ(ax::mojom::Role::kStaticText,
            br->PreviousSiblingIncludingIgnored()->RoleValue());

  EXPECT_EQ(paragraph->UnignoredPreviousSiblingSlow(), input);
  EXPECT_EQ(paragraph, input->UnignoredNextSiblingSlow());
  ASSERT_NE(nullptr, br->UnignoredNextSiblingSlow());
  EXPECT_EQ(ax::mojom::Role::kStaticText,
            br->UnignoredNextSiblingSlow()->RoleValue());
  ASSERT_NE(nullptr, br->UnignoredPreviousSiblingSlow());
  EXPECT_EQ(ax::mojom::Role::kStaticText,
            br->UnignoredPreviousSiblingSlow()->RoleValue());

  ASSERT_NE(nullptr, button->FirstChildIncludingIgnored());
  EXPECT_EQ(ax::mojom::Role::kStaticText,
            button->FirstChildIncludingIgnored()->RoleValue());
  ASSERT_NE(nullptr, button->LastChildIncludingIgnored());
  EXPECT_EQ(ax::mojom::Role::kStaticText,
            button->LastChildIncludingIgnored()->RoleValue());
  ASSERT_NE(nullptr,
            button->DeepestFirstChildIncludingIgnored()->ParentObject());
  EXPECT_EQ(ax::mojom::Role::kStaticText,
            paragraph->DeepestFirstChildIncludingIgnored()
                ->ParentObject()
                ->RoleValue());
}

TEST_F(AccessibilityTest, LangAttrInteresting) {
  SetBodyInnerHTML(R"HTML(
      <div id="A"><span>some text</span></div>
      <div id="B"><span lang='en'>some text</span></div>
      )HTML");

  const AXObject* obj_a = GetAXObjectByElementId("A");
  ASSERT_NE(nullptr, obj_a);
  ASSERT_EQ(obj_a->ChildCountIncludingIgnored(), 1);

  // A.span will be excluded from tree as it isn't semantically interesting.
  // Instead its kStaticText child will be promoted.
  const AXObject* span_1 = obj_a->ChildAtIncludingIgnored(0);
  ASSERT_NE(nullptr, span_1);
  EXPECT_EQ(ax::mojom::Role::kStaticText, span_1->RoleValue());

  const AXObject* obj_b = GetAXObjectByElementId("B");
  ASSERT_NE(nullptr, obj_b);
  ASSERT_EQ(obj_b->ChildCountIncludingIgnored(), 1);

  // B.span will be present as the lang attribute is semantically interesting.
  const AXObject* span_2 = obj_b->ChildAtIncludingIgnored(0);
  ASSERT_NE(nullptr, span_2);
  EXPECT_EQ(ax::mojom::Role::kGenericContainer, span_2->RoleValue());
}

TEST_F(AccessibilityTest, LangAttrInterestingHidden) {
  SetBodyInnerHTML(R"HTML(
      <div id="A"><span lang='en' aria-hidden='true'>some text</span></div>
      )HTML");

  const AXObject* obj_a = GetAXObjectByElementId("A");
  ASSERT_NE(nullptr, obj_a);
  ASSERT_EQ(obj_a->ChildCountIncludingIgnored(), 1);

  // A.span will be present as the lang attribute is semantically interesting.
  const AXObject* span_1 = obj_a->ChildAtIncludingIgnored(0);
  ASSERT_NE(nullptr, span_1);
  EXPECT_EQ(ax::mojom::Role::kGenericContainer, span_1->RoleValue());
  EXPECT_TRUE(span_1->IsIgnoredButIncludedInTree());
}

TEST_F(AccessibilityTest, TreeNavigationWithIgnoredContainer) {
  // Setup the following tree :
  // ++A
  // ++IGNORED
  // ++++B
  // ++C
  // So that nodes [A, B, C] are siblings
  SetBodyInnerHTML(R"HTML(
      <p id="A">some text</p>
      <div>
        <p id="B">nested text</p>
      </div>
      <p id="C">more text</p>
      )HTML");

  AXObject* root = GetAXRootObject();
  root->LoadInlineTextBoxes();
  const AXObject* body = GetAXBodyObject();
  ASSERT_EQ(3, body->ChildCountIncludingIgnored());
  ASSERT_EQ(1, body->ChildAtIncludingIgnored(1)->ChildCountIncludingIgnored());

  ASSERT_FALSE(root->IsIgnored());
  ASSERT_TRUE(body->IsIgnored());
  const AXObject* obj_a = GetAXObjectByElementId("A");
  ASSERT_NE(nullptr, obj_a);
  ASSERT_FALSE(obj_a->IsIgnored());
  const AXObject* obj_a_text = obj_a->FirstChildIncludingIgnored();
  ASSERT_NE(nullptr, obj_a_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, obj_a_text->RoleValue());
  const AXObject* obj_b = GetAXObjectByElementId("B");
  ASSERT_NE(nullptr, obj_b);
  ASSERT_FALSE(obj_b->IsIgnored());
  const AXObject* obj_b_text = obj_b->FirstChildIncludingIgnored();
  ASSERT_NE(nullptr, obj_b_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, obj_b_text->RoleValue());
  const AXObject* obj_c = GetAXObjectByElementId("C");
  ASSERT_NE(nullptr, obj_c);
  ASSERT_FALSE(obj_c->IsIgnored());
  const AXObject* obj_c_text = obj_c->FirstChildIncludingIgnored();
  ASSERT_NE(nullptr, obj_c_text);
  EXPECT_EQ(ax::mojom::Role::kStaticText, obj_c_text->RoleValue());
  const AXObject* obj_ignored = body->ChildAtIncludingIgnored(1);
  ASSERT_NE(nullptr, obj_ignored);
  ASSERT_TRUE(obj_ignored->IsIgnored());

  EXPECT_EQ(root, obj_a->ParentObjectUnignored());
  EXPECT_EQ(body, obj_a->ParentObjectIncludedInTree());
  EXPECT_EQ(root, obj_b->ParentObjectUnignored());
  EXPECT_EQ(obj_ignored, obj_b->ParentObjectIncludedInTree());
  EXPECT_EQ(root, obj_c->ParentObjectUnignored());
  EXPECT_EQ(body, obj_c->ParentObjectIncludedInTree());

  EXPECT_EQ(obj_b, obj_ignored->FirstChildIncludingIgnored());

  EXPECT_EQ(nullptr, obj_a->PreviousSiblingIncludingIgnored());
  EXPECT_EQ(nullptr, obj_a->UnignoredPreviousSiblingSlow());
  EXPECT_EQ(obj_ignored, obj_a->NextSiblingIncludingIgnored());
  EXPECT_EQ(obj_b, obj_a->UnignoredNextSiblingSlow());

  EXPECT_EQ(body, obj_a->PreviousInPreOrderIncludingIgnored());
  EXPECT_EQ(root, obj_a->UnignoredPreviousInPreOrderSlow());
  EXPECT_EQ(obj_a_text, obj_a->NextInPreOrderIncludingIgnored());
  EXPECT_EQ(obj_a_text, obj_a->UnignoredNextInPreOrderSlow());

  EXPECT_EQ(nullptr, obj_b->PreviousSiblingIncludingIgnored());
  EXPECT_EQ(obj_a, obj_b->UnignoredPreviousSiblingSlow());
  EXPECT_EQ(nullptr, obj_b->NextSiblingIncludingIgnored());
  EXPECT_EQ(obj_c, obj_b->UnignoredNextSiblingSlow());

  EXPECT_EQ(obj_ignored, obj_b->PreviousInPreOrderIncludingIgnored());
  EXPECT_EQ(obj_a_text, obj_b->UnignoredPreviousInPreOrderSlow()->ParentObject());
  EXPECT_EQ(obj_b_text, obj_b->NextInPreOrderIncludingIgnored());
  EXPECT_EQ(obj_b_text, obj_b->UnignoredNextInPreOrderSlow());

  EXPECT_EQ(obj_ignored, obj_c->PreviousSiblingIncludingIgnored());
  EXPECT_EQ(obj_b, obj_c->UnignoredPreviousSiblingSlow());
  EXPECT_EQ(nullptr, obj_c->NextSiblingIncludingIgnored());
  EXPECT_EQ(nullptr, obj_c->UnignoredNextSiblingSlow());

  EXPECT_EQ(
      obj_b_text,
      obj_c->PreviousInPreOrderIncludingIgnored()->ParentObjectUnignored());
  EXPECT_EQ(obj_b_text,
            obj_c->UnignoredPreviousInPreOrderSlow()->ParentObjectUnignored());
  EXPECT_EQ(obj_c_text, obj_c->NextInPreOrderIncludingIgnored());
  EXPECT_EQ(obj_c_text, obj_c->UnignoredNextInPreOrderSlow());
}

TEST_F(AccessibilityTest, TreeNavigationWithContinuations) {
  // Continuations found in the layout tree should not appear in the
  // accessibility tree. For example, the following accessibility tree should
  // result from the following HTML.
  //
  // WebArea
  // ++HTMLElement
  // ++++BodyElement
  // ++++++Link
  // ++++++++StaticText "Before block element."
  // ++++++++GenericContainer
  // ++++++++++Paragraph
  // ++++++++++++StaticText "Inside block element."
  // ++++++++StaticText "After block element."
  SetBodyInnerHTML(R"HTML(
      <a id="link" href="#">
        Before block element.
        <div id="div">
          <p id="paragraph">
            Inside block element.
          </p>
        </div>
        After block element.
      </a>
      )HTML");

  const AXObject* ax_root = GetAXRootObject();
  ASSERT_NE(nullptr, ax_root);
  const AXObject* ax_body = GetAXBodyObject();
  ASSERT_NE(nullptr, ax_body);
  const AXObject* ax_link = GetAXObjectByElementId("link");
  ASSERT_NE(nullptr, ax_link);
  const AXObject* ax_text_before = ax_link->FirstChildIncludingIgnored();
  ASSERT_NE(nullptr, ax_text_before);
  ASSERT_EQ(ax::mojom::Role::kStaticText, ax_text_before->RoleValue());
  ASSERT_FALSE(ax_text_before->IsIgnored());
  const AXObject* ax_div = GetAXObjectByElementId("div");
  ASSERT_NE(nullptr, ax_div);
  const AXObject* ax_paragraph = GetAXObjectByElementId("paragraph");
  ASSERT_NE(nullptr, ax_paragraph);
  const AXObject* ax_text_inside = ax_paragraph->FirstChildIncludingIgnored();
  ASSERT_NE(nullptr, ax_text_inside);
  ASSERT_EQ(ax::mojom::Role::kStaticText, ax_text_inside->RoleValue());
  ASSERT_FALSE(ax_text_inside->IsIgnored());
  const AXObject* ax_text_after = ax_link->LastChildIncludingIgnored();
  ASSERT_NE(nullptr, ax_text_after);
  ASSERT_EQ(ax::mojom::Role::kStaticText, ax_text_after->RoleValue());
  ASSERT_FALSE(ax_text_after->IsIgnored());

  //
  // Test parent / child relationships individually. This is easier to debug
  // than printing the whole accessibility tree as a string and comparing with
  // an expected tree.
  //

  // BlockInInline changes |ax_body| not to be ignored. See the design doc at
  // crbug.com/716930 for more details.
  EXPECT_EQ(ax_body, ax_link->ParentObjectUnignored());
  EXPECT_EQ(ax_body, ax_link->ParentObjectIncludedInTree());

  EXPECT_EQ(ax_link, ax_text_before->ParentObjectUnignored());
  EXPECT_EQ(ax_link, ax_text_before->ParentObjectIncludedInTree());
  EXPECT_EQ(ax_link, ax_div->ParentObjectUnignored());
  EXPECT_EQ(ax_link, ax_div->ParentObjectIncludedInTree());
  EXPECT_EQ(ax_link, ax_text_after->ParentObjectUnignored());
  EXPECT_EQ(ax_link, ax_text_after->ParentObjectIncludedInTree());

  EXPECT_EQ(ax_div, ax_link->ChildAtIncludingIgnored(1));
  EXPECT_EQ(ax_div, ax_link->UnignoredChildAtSlow(1));

  EXPECT_EQ(nullptr, ax_text_before->PreviousSiblingIncludingIgnored());
  EXPECT_EQ(nullptr, ax_text_before->UnignoredPreviousSiblingSlow());
  EXPECT_EQ(ax_div, ax_text_before->NextSiblingIncludingIgnored());
  EXPECT_EQ(ax_div, ax_text_before->UnignoredNextSiblingSlow());
  EXPECT_EQ(ax_div, ax_text_after->PreviousSiblingIncludingIgnored());
  EXPECT_EQ(ax_div, ax_text_after->UnignoredPreviousSiblingSlow());
  EXPECT_EQ(nullptr, ax_text_after->NextSiblingIncludingIgnored());
  EXPECT_EQ(nullptr, ax_text_after->UnignoredNextSiblingSlow());

  EXPECT_EQ(ax_paragraph, ax_div->ChildAtIncludingIgnored(0));
  EXPECT_EQ(ax_paragraph, ax_div->UnignoredChildAtSlow(0));

  EXPECT_EQ(ax_div, ax_paragraph->ParentObjectUnignored());
  EXPECT_EQ(ax_div, ax_paragraph->ParentObjectIncludedInTree());
  EXPECT_EQ(ax_paragraph, ax_text_inside->ParentObjectUnignored());
  EXPECT_EQ(ax_paragraph, ax_text_inside->ParentObjectIncludedInTree());
}

TEST_F(AccessibilityTest, TreeNavigationWithInlineTextBoxes) {
  SetBodyInnerHTML(R"HTML(
      Before paragraph element.
      <p id="paragraph">
        Inside paragraph element.
      </p>
      After paragraph element.
      )HTML");

  AXObject* ax_root = GetAXRootObject();
  ASSERT_NE(nullptr, ax_root);
  ax_root->LoadInlineTextBoxes();

  const AXObject* ax_paragraph = GetAXObjectByElementId("paragraph");
  ASSERT_NE(nullptr, ax_paragraph);
  const AXObject* ax_text_inside = ax_paragraph->FirstChildIncludingIgnored();
  ASSERT_NE(nullptr, ax_text_inside);
  ASSERT_EQ(ax::mojom::Role::kStaticText, ax_text_inside->RoleValue());
  const AXObject* ax_text_before = ax_paragraph->UnignoredPreviousSiblingSlow();
  ASSERT_NE(nullptr, ax_text_before);
  ASSERT_EQ(ax::mojom::blink::Role::kStaticText, ax_text_before->RoleValue());
  const AXObject* ax_text_after = ax_paragraph->UnignoredNextSiblingSlow();
  ASSERT_NE(nullptr, ax_text_after);
  ASSERT_EQ(ax::mojom::blink::Role::kStaticText, ax_text_after->RoleValue());

  //
  // Verify parent / child relationships between static text and inline text
  // boxes.
  //

  EXPECT_EQ(1, ax_text_before->ChildCountIncludingIgnored());
  EXPECT_EQ(1, ax_text_before->UnignoredChildCountSlow());
  const AXObject* ax_inline_before =
      ax_text_before->FirstChildIncludingIgnored();
  EXPECT_EQ(ax::mojom::blink::Role::kInlineTextBox,
            ax_inline_before->RoleValue());
  EXPECT_EQ(ax_text_before, ax_inline_before->ParentObjectIncludedInTree());
  EXPECT_EQ(ax_text_before, ax_inline_before->ParentObjectUnignored());

  EXPECT_EQ(1, ax_text_inside->ChildCountIncludingIgnored());
  EXPECT_EQ(1, ax_text_inside->UnignoredChildCountSlow());
  const AXObject* ax_inline_inside =
      ax_text_inside->FirstChildIncludingIgnored();
  EXPECT_EQ(ax::mojom::blink::Role::kInlineTextBox,
            ax_inline_inside->RoleValue());
  EXPECT_EQ(ax_text_inside, ax_inline_inside->ParentObjectIncludedInTree());
  EXPECT_EQ(ax_text_inside, ax_inline_inside->ParentObjectUnignored());

  EXPECT_EQ(1, ax_text_after->ChildCountIncludingIgnored());
  EXPECT_EQ(1, ax_text_after->UnignoredChildCountSlow());
  const AXObject* ax_inline_after = ax_text_after->FirstChildIncludingIgnored();
  EXPECT_EQ(ax::mojom::blink::Role::kInlineTextBox,
            ax_inline_after->RoleValue());
  EXPECT_EQ(ax_text_after, ax_inline_after->ParentObjectIncludedInTree());
  EXPECT_EQ(ax_text_after, ax_inline_after->ParentObjectUnignored());
}

TEST_F(AccessibilityTest, AXObjectComparisonOperators) {
  SetBodyInnerHTML(R"HTML(<input id="input" type="text" value="value">)HTML");

  const AXObject* root = GetAXRootObject();
  ASSERT_NE(nullptr, root);
  const AXObject* input = GetAXObjectByElementId("input");
  ASSERT_NE(nullptr, input);

  EXPECT_TRUE(*root == *root);
  EXPECT_FALSE(*root != *root);
  EXPECT_TRUE(*input != *root);
  EXPECT_FALSE(*input == *root);
}

TEST_F(AccessibilityTest, AXObjectUnignoredAncestorsIterator) {
  SetBodyInnerHTML(
      R"HTML(<p id="paragraph"><b role="none" id="bold"><br id="br"></b></p>)HTML");

  AXObject* root = GetAXRootObject();
  ASSERT_NE(nullptr, root);
  AXObject* paragraph = GetAXObjectByElementId("paragraph");
  ASSERT_NE(nullptr, paragraph);
  AXObject* bold = GetAXObjectByElementId("bold");
  ASSERT_NE(nullptr, bold);
  AXObject* br = GetAXObjectByElementId("br");
  ASSERT_NE(nullptr, br);
  ASSERT_EQ(ax::mojom::Role::kLineBreak, br->RoleValue());

  AXObject::AncestorsIterator iter = br->UnignoredAncestorsBegin();
  EXPECT_EQ(*paragraph, *iter);
  EXPECT_EQ(ax::mojom::Role::kParagraph, iter->RoleValue());
  EXPECT_EQ(*root, *++iter);
  EXPECT_EQ(*root, *iter++);
  EXPECT_EQ(br->UnignoredAncestorsEnd(), ++iter);
}

TEST_F(AccessibilityTest, AxNodeObjectContainsHtmlAnchorElementUrl) {
  SetBodyInnerHTML(R"HTML(<a id="anchor" href="http://test.com">link</a>)HTML");

  const AXObject* root = GetAXRootObject();
  ASSERT_NE(nullptr, root);
  const AXObject* anchor = GetAXObjectByElementId("anchor");
  ASSERT_NE(nullptr, anchor);

  // Passing a malformed string to KURL returns an empty URL, so verify the
  // AXObject's URL is non-empty first to catch errors in the test itself.
  EXPECT_FALSE(anchor->Url().IsEmpty());
  EXPECT_EQ(anchor->Url(), KURL("http://test.com"));
}

TEST_F(AccessibilityTest, AxNodeObjectContainsSvgAnchorElementUrl) {
  SetBodyInnerHTML(R"HTML(
    <svg>
      <a id="anchor" xlink:href="http://test.com"></a>
    </svg>
  )HTML");

  const AXObject* root = GetAXRootObject();
  ASSERT_NE(nullptr, root);
  const AXObject* anchor = GetAXObjectByElementId("anchor");
  ASSERT_NE(nullptr, anchor);

  EXPECT_FALSE(anchor->Url().IsEmpty());
  EXPECT_EQ(anchor->Url(), KURL("http://test.com"));
}

TEST_F(AccessibilityTest, AxNodeObjectContainsImageUrl) {
  SetBodyInnerHTML(R"HTML(<img id="anchor" src="http://test.png" />)HTML");

  const AXObject* root = GetAXRootObject();
  ASSERT_NE(nullptr, root);
  const AXObject* anchor = GetAXObjectByElementId("anchor");
  ASSERT_NE(nullptr, anchor);

  EXPECT_FALSE(anchor->Url().IsEmpty());
  EXPECT_EQ(anchor->Url(), KURL("http://test.png"));
}

// An <img> whose alt contains only whitespace has no text alternative and is
// ignored, like alt="".
TEST_F(AccessibilityTest, ImageWithWhitespaceOnlyAltIsIgnored) {
  ScopedAccessibilityWhitespaceOnlyAltIsEmptyForTest scoped_feature(true);
  SetBodyInnerHTML(R"HTML(
      <img id="empty" alt="">
      <img id="space" alt=" ">
      <img id="tab" alt="&#9;">
      <img id="newline" alt="&#10;">
      <img id="space_src" alt=" " src="data:image/gif;base64,R0lGODlhAQABAIAAAP///wAAACH5BAEAAAAALAAAAAABAAEAAAICRAEAOw==">
      <img id="tab_src" alt="&#9;" src="data:image/gif;base64,R0lGODlhAQABAIAAAP///wAAACH5BAEAAAAALAAAAAABAAEAAAICRAEAOw==">
      <img id="newline_src" alt="&#10;" src="data:image/gif;base64,R0lGODlhAQABAIAAAP///wAAACH5BAEAAAAALAAAAAABAAEAAAICRAEAOw==">
      )HTML");
  ASSERT_NE(nullptr, GetAXRootObject());

  for (const char* id : {"empty", "space", "tab", "newline", "space_src",
                         "tab_src", "newline_src"}) {
    const AXObject* image = GetAXObjectByElementId(id);
    ASSERT_NE(nullptr, image) << id;
    EXPECT_TRUE(image->IsIgnored()) << id;
    AXObject::IgnoredReasons reasons;
    EXPECT_TRUE(image->ComputeIsIgnored(&reasons)) << id;
    ASSERT_EQ(1u, reasons.size()) << id;
    EXPECT_EQ(kAXEmptyAlt, reasons[0].reason) << id;
  }
}

// Images that have a text alternative, an ARIA attribute or are focusable are
// not affected by whitespace in the alt attribute. Only ASCII whitespace makes
// an alt empty, so a non-breaking space still counts as a text alternative.
TEST_F(AccessibilityTest, ImageWithWhitespaceOnlyAltIsNotIgnoredWhenNeeded) {
  ScopedAccessibilityWhitespaceOnlyAltIsEmptyForTest scoped_feature(true);
  SetBodyInnerHTML(R"HTML(
      <img id="missing">
      <img id="padded" alt=" a ">
      <img id="nbsp" alt="&nbsp;">
      <img id="aria_label" alt=" " aria-label="x">
      <img id="focusable" alt=" " tabindex="0">
      )HTML");
  ASSERT_NE(nullptr, GetAXRootObject());

  for (const char* id :
       {"missing", "padded", "nbsp", "aria_label", "focusable"}) {
    const AXObject* image = GetAXObjectByElementId(id);
    ASSERT_NE(nullptr, image) << id;
    EXPECT_FALSE(image->IsIgnored()) << id;
    EXPECT_EQ(ax::mojom::blink::Role::kImage, image->RoleValue()) << id;
  }
  EXPECT_EQ(" a ", GetAXObjectByElementId("padded")->ComputedName());
  EXPECT_EQ("x", GetAXObjectByElementId("aria_label")->ComputedName());
}

// Whitespace-only alt is treated as before (an unlabeled image that is
// exposed) when the feature is disabled.
TEST_F(AccessibilityTest, ImageWithWhitespaceOnlyAltIsNotIgnoredWhenDisabled) {
  ScopedAccessibilityWhitespaceOnlyAltIsEmptyForTest scoped_feature(false);
  SetBodyInnerHTML(R"HTML(
      <img id="empty" alt="">
      <img id="space" alt=" ">
      )HTML");
  ASSERT_NE(nullptr, GetAXRootObject());

  EXPECT_TRUE(GetAXObjectByElementId("empty")->IsIgnored());
  EXPECT_FALSE(GetAXObjectByElementId("space")->IsIgnored());
}

// A link containing a whitespace-only alt image gets the same name as a link
// containing an alt="" image ("foobar"), since an ignored image inside a
// visible link is excluded from the AX tree (ComputeIsIgnoredButIncludedInTree
// is false) and therefore skipped during TextFromDescendants.
TEST_F(AccessibilityTest, LinkNameWithWhitespaceOnlyAltImageMatchesEmptyAlt) {
  ScopedAccessibilityWhitespaceOnlyAltIsEmptyForTest scoped_feature(true);
  SetBodyInnerHTML(R"HTML(
      <a id="link_empty" href="#">foo<img alt="">bar</a>
      <a id="link_space" href="#">foo<img alt=" ">bar</a>
      )HTML");
  ASSERT_NE(nullptr, GetAXRootObject());
  EXPECT_EQ("foobar", GetAXObjectByElementId("link_empty")->ComputedName());
  EXPECT_EQ("foobar", GetAXObjectByElementId("link_space")->ComputedName());
}

// Changing alt between a real text alternative and whitespace flips the
// ignored state.
TEST_F(AccessibilityTest, ImageAltChangedToWhitespaceOnlyBecomesIgnored) {
  ScopedAccessibilityWhitespaceOnlyAltIsEmptyForTest scoped_feature(true);
  SetBodyInnerHTML(R"HTML(<img id="image" alt="x">)HTML");
  ASSERT_NE(nullptr, GetAXRootObject());

  AXObject* image = GetAXObjectByElementId("image");
  ASSERT_NE(nullptr, image);
  EXPECT_FALSE(image->IsIgnored());

  image->GetElement()->setAttribute(html_names::kAltAttr, AtomicString(" "));
  GetAXObjectCache().UpdateAXForAllDocuments();
  image = GetAXObjectByElementId("image");
  ASSERT_NE(nullptr, image);
  EXPECT_TRUE(image->IsIgnored());

  image->GetElement()->setAttribute(html_names::kAltAttr, AtomicString("x"));
  GetAXObjectCache().UpdateAXForAllDocuments();
  image = GetAXObjectByElementId("image");
  ASSERT_NE(nullptr, image);
  EXPECT_FALSE(image->IsIgnored());
}

TEST_F(AccessibilityTest, AxNodeObjectContainsInPageLinkTarget) {
  GetDocument().SetBaseURLOverride(KURL("http://test.com"));
  SetBodyInnerHTML(R"HTML(<a id="anchor" href="#target">link</a>)HTML");

  const AXObject* root = GetAXRootObject();
  ASSERT_NE(nullptr, root);
  const AXObject* anchor = GetAXObjectByElementId("anchor");
  ASSERT_NE(nullptr, anchor);

  EXPECT_FALSE(anchor->Url().IsEmpty());
  EXPECT_EQ(anchor->Url(), KURL("http://test.com/#target"));
}

TEST_F(AccessibilityTest, AxNodeObjectInPageLinkTargetNonAscii) {
  GetDocument().SetURL(KURL("http://test.com"));
  // ö is U+00F6 which URI encodes to %C3%B6
  //
  // This file is forced to be UTF-8 by the build system,
  // the uR"" will create char16_t[] of UTF-16,
  // String will wrap the char16_t* as UTF-16.
  // All this is checked by ensuring a match against u"\u00F6".
  //
  // TODO(1117212): The escaped version currently takes precedence.
  //  <h1 id="%C3%B6">O2</h1>
  SetBodyInnerHTML(
      uR"HTML(
    <a href="#ö" id="anchor">O</a>
    <h1 id="ö">O</h1>"
    <a href="#t%6Fp" id="top_test">top</a>"
    <a href="#" id="empty_test">also top</a>");
  )HTML");

  {
    // anchor
    const AXObject* anchor = GetAXObjectByElementId("anchor");
    ASSERT_NE(nullptr, anchor);

    EXPECT_FALSE(anchor->Url().IsEmpty());
    EXPECT_EQ(anchor->Url(), KURL(u"http://test.com/#\u00F6"));

    const AXObject* target = anchor->InPageLinkTarget();
    ASSERT_NE(nullptr, target);

    auto* targetElement = DynamicTo<Element>(target->GetNode());
    ASSERT_NE(nullptr, target);
    ASSERT_TRUE(targetElement->HasID());
    EXPECT_EQ(targetElement->IdForStyleResolution(), String(u"\u00F6"));
  }

  {
    // top_test
    const AXObject* anchor = GetAXObjectByElementId("top_test");
    ASSERT_NE(nullptr, anchor);

    EXPECT_FALSE(anchor->Url().IsEmpty());
    EXPECT_EQ(anchor->Url(), KURL(u"http://test.com/#t%6Fp"));

    const AXObject* target = anchor->InPageLinkTarget();
    ASSERT_NE(nullptr, target);

    EXPECT_EQ(&GetDocument(), target->GetNode());
  }

  {
    // empty_test
    const AXObject* anchor = GetAXObjectByElementId("empty_test");
    ASSERT_NE(nullptr, anchor);

    EXPECT_FALSE(anchor->Url().IsEmpty());
    EXPECT_EQ(anchor->Url(), KURL(u"http://test.com/#"));

    const AXObject* target = anchor->InPageLinkTarget();
    ASSERT_NE(nullptr, target);

    EXPECT_EQ(&GetDocument(), target->GetNode());
  }
}

TEST_F(AccessibilityTest, NextOnLine) {
  SetBodyInnerHTML(R"HTML(
    <style>
    html {
      font-size: 10px;
    }
    /* TODO(kojii): |NextOnLine| doesn't work for culled-inline.
       Ensure spans are not culled to avoid hitting the case. */
    span {
      background: gray;
    }
    </style>
    <div><span id="span1">a</span><span>b</span></div>
  )HTML");
  const AXObject* span1 = GetAXObjectByElementId("span1");
  ScopedFreezeAXCache freeze(GetAXObjectCache());

  // Force computation of next/previous on line data, since this is not the
  // regular flow.
  GetAXObjectCache().ComputeNodesOnLine(span1->GetLayoutObject());
  ASSERT_NE(nullptr, span1);

  const AXObject* next = span1->NextOnLine();
  ASSERT_NE(nullptr, next);
  EXPECT_EQ("b", next->GetClosestNode()->textContent());
}

TEST_F(AccessibilityTest, NextOnLineInlineBlock) {
  // Note the spans must be in the same line or we could get other unwanted
  // behavior. See https://crbug.com/1511390 for details.
  SetBodyInnerHTML(R"HTML(
    <div contenteditable="true" style="outline: 1px solid;">
        <div>first line</div>
        <span id="this">this line </span><span style="display: inline-block"><span style="display: block;">is</span></span><span> broken.</span>
        <div>last line</div>
    </div>
  )HTML");
  const AXObject* this_object = GetAXObjectByElementId("this");
  ScopedFreezeAXCache freeze(GetAXObjectCache());

  // Force computation of next/previous on line data, since this is not the
  // regular flow.
  GetAXObjectCache().ComputeNodesOnLine(this_object->GetLayoutObject());
  ASSERT_NE(nullptr, this_object);

  const AXObject* next = this_object->NextOnLine();
  ASSERT_NE(nullptr, next);
  EXPECT_EQ("is", next->GetClosestNode()->textContent());

  next = next->NextOnLine();
  ASSERT_NE(nullptr, next);
  EXPECT_EQ(" broken.", next->GetClosestNode()->textContent());

  AXObject* prev = next->PreviousOnLine();
  ASSERT_NE(nullptr, prev);
  EXPECT_EQ("is", prev->GetClosestNode()->textContent());

  prev = prev->PreviousOnLine();
  ASSERT_NE(nullptr, prev);
  EXPECT_EQ("this line ", prev->GetClosestNode()->textContent());
}

TEST_F(AccessibilityTest, NextAndPreviousOnLineInert) {
  // Spans need to be in the same line: see https://crbug.com/1511390.
  SetBodyInnerHTML(R"HTML(
    <div>
    <div>first line</div>
    <span id="span1">go </span><span inert>inert1</span><span inert>inert2</span><span>blue</span>
    <div>last line</div>
    </div>
  )HTML");
  const AXObject* span1 = GetAXObjectByElementId("span1");
  ScopedFreezeAXCache freeze(GetAXObjectCache());

  // Force computation of next/previous on line data, since this is not the
  // regular flow.
  GetAXObjectCache().ComputeNodesOnLine(span1->GetLayoutObject());
  ASSERT_NE(nullptr, span1);
  EXPECT_EQ("go ", span1->GetNode()->textContent());

  const AXObject* next = span1->NextOnLine();
  ASSERT_NE(nullptr, next);
  EXPECT_EQ("blue", next->GetClosestNode()->textContent());

  // Now we go backwards.

  const AXObject* previous = next->PreviousOnLine();
  ASSERT_NE(nullptr, previous);
  EXPECT_EQ("go ", previous->GetClosestNode()->textContent());
}

TEST_F(AccessibilityTest, NextOnLineAriaHidden) {
  // Note the spans must be in the same line or we could get other unwanted
  // behavior. See https://crbug.com/1511390 for details.
  SetBodyInnerHTML(R"HTML(
    <div contenteditable="true" style="outline: 1px solid;">
        <div>first line</div>
        <span id="this">this line </span><span aria-hidden="true">is</span><span> broken.</span>
        <div>last line</div>
    </div>
  )HTML");
  const AXObject* this_object = GetAXObjectByElementId("this");
  ScopedFreezeAXCache freeze(GetAXObjectCache());

  // Force computation of next/previous on line data, since this is not the
  // regular flow.
  GetAXObjectCache().ComputeNodesOnLine(this_object->GetLayoutObject());
  ASSERT_NE(nullptr, this_object);

  const AXObject* next = this_object->NextOnLine();
  ASSERT_NE(nullptr, next);
  EXPECT_EQ(" broken.", next->GetClosestNode()->textContent());

  const AXObject* prev = next->PreviousOnLine();
  ASSERT_NE(nullptr, prev);
  EXPECT_EQ("this line ", prev->GetClosestNode()->textContent());
}

TEST_F(AccessibilityTest, TableRowAndCellIsLineBreakingObject) {
  SetBodyInnerHTML(R"HTML(
      <table id="table">
      <caption>Caption</caption>
        <tr id="row">
          <td id="cell">Cell</td>
        </tr>
      </table>
      )HTML");

  const AXObject* table = GetAXObjectByElementId("table");
  ASSERT_NE(nullptr, table);
  ASSERT_EQ(ax::mojom::Role::kTable, table->RoleValue());
  EXPECT_TRUE(table->IsLineBreakingObject());

  const AXObject* row = GetAXObjectByElementId("row");
  ASSERT_NE(nullptr, row);
  ASSERT_EQ(ax::mojom::Role::kRow, row->RoleValue());
  EXPECT_TRUE(row->IsLineBreakingObject());

  const AXObject* cell = GetAXObjectByElementId("cell");
  ASSERT_NE(nullptr, cell);
  ASSERT_EQ(ax::mojom::Role::kCell, cell->RoleValue());
  EXPECT_TRUE(cell->IsLineBreakingObject());
}

TEST_F(AccessibilityTest, TestSetRangeValueVideoControlSlider) {
  SetBodyInnerHTML(R"HTML(
      <body>
        <video id="vid" src="bear.webm"></video>
      </body>
      )HTML");

  AXObject* video = GetAXObjectByElementId("vid");

  Node* video_node = video->GetNode();
  ASSERT_NE(nullptr, video_node);
  auto* video_element = DynamicTo<HTMLMediaElement>(video_node);
  ASSERT_NE(nullptr, video_node);
  Node* timeline_node =
      video_element->GetMediaControls()->TimelineLayoutObject()->GetNode();
  ASSERT_NE(nullptr, timeline_node);
  AXObjectCache* cache = timeline_node->GetDocument().ExistingAXObjectCache();
  ASSERT_NE(nullptr, cache);
  AXObject* video_slider = cache->ObjectFromAXID(timeline_node->GetDomNodeId());

  ASSERT_NE(nullptr, video_slider);
  ASSERT_EQ(video_slider->RoleValue(), ax::mojom::blink::Role::kSlider);

  float value = 0.0f;
  EXPECT_TRUE(video_slider->ValueForRange(&value));
  EXPECT_EQ(0.0f, value);

  std::string value_to_set("1.0");
  ui::AXActionData action_data;
  action_data.action = ax::mojom::Action::kSetValue;
  action_data.value = value_to_set;
  action_data.target_node_id = video_slider->AXObjectID();

  EXPECT_TRUE(video_slider->PerformAction(action_data));

  EXPECT_TRUE(video_slider->ValueForRange(&value));
  EXPECT_EQ(1.0f, value);
}

TEST_F(AccessibilityTest,
       PreservedWhitespaceWithInitialLineBreakIsLineBreakingObject) {
  SetBodyInnerHTML(R"HTML(
      <span style="white-space: pre-line" id="preserved">
        First Paragraph
        Second Paragraph
        Third Paragraph
      </span>)HTML");

  const AXObject* preserved_span = GetAXObjectByElementId("preserved");
  ASSERT_NE(nullptr, preserved_span);
  ASSERT_EQ(ax::mojom::Role::kGenericContainer, preserved_span->RoleValue());
  ASSERT_EQ(1, preserved_span->UnignoredChildCountSlow());
  EXPECT_FALSE(preserved_span->IsLineBreakingObject());

  AXObject* preserved_text = preserved_span->FirstChildIncludingIgnored();
  ASSERT_NE(nullptr, preserved_text);
  ASSERT_EQ(ax::mojom::Role::kStaticText, preserved_text->RoleValue());
  EXPECT_TRUE(preserved_text->IsLineBreakingObject())
      << "This text node starts with a line break character, so it should be a "
         "paragraph boundary.";

  // Expect 7 kInlineTextBox children.
  // 3 lines of text, and 4 newlines including one a the start of the text.
  preserved_text->LoadInlineTextBoxes();
  ASSERT_EQ(7, preserved_text->UnignoredChildCountSlow());
  ASSERT_THAT(preserved_text->UnignoredChildrenSlow(),
              Each(SafeMatcherCast<AXObject*>(
                  Property("AXObject::RoleValue()", &AXObject::RoleValue,
                           ax::mojom::Role::kInlineTextBox))));

  ASSERT_EQ(preserved_text->UnignoredChildAtSlow(0)->ComputedName(), "\n");
  EXPECT_TRUE(preserved_text->UnignoredChildAtSlow(0)->IsLineBreakingObject());
  ASSERT_EQ(preserved_text->UnignoredChildAtSlow(1)->ComputedName(),
            "First Paragraph");
  EXPECT_FALSE(preserved_text->UnignoredChildAtSlow(1)->IsLineBreakingObject());
  ASSERT_EQ(preserved_text->UnignoredChildAtSlow(2)->ComputedName(), "\n");
  EXPECT_TRUE(preserved_text->UnignoredChildAtSlow(2)->IsLineBreakingObject());
  ASSERT_EQ(preserved_text->UnignoredChildAtSlow(3)->ComputedName(),
            "Second Paragraph");
  EXPECT_FALSE(preserved_text->UnignoredChildAtSlow(3)->IsLineBreakingObject());
  ASSERT_EQ(preserved_text->UnignoredChildAtSlow(4)->ComputedName(), "\n");
  EXPECT_TRUE(preserved_text->UnignoredChildAtSlow(4)->IsLineBreakingObject());
  ASSERT_EQ(preserved_text->UnignoredChildAtSlow(5)->ComputedName(),
            "Third Paragraph");
  EXPECT_FALSE(preserved_text->UnignoredChildAtSlow(5)->IsLineBreakingObject());
  ASSERT_EQ(preserved_text->UnignoredChildAtSlow(6)->ComputedName(), "\n");
  EXPECT_TRUE(preserved_text->UnignoredChildAtSlow(6)->IsLineBreakingObject());
}

TEST_F(AccessibilityTest, DivWithFirstLetterIsLineBreakingObject) {
  SetBodyInnerHTML(R"HTML(
      <style>div::first-letter { color: "red"; }</style>
      <div id="firstLetter">First letter</div>)HTML");

  const AXObject* div = GetAXObjectByElementId("firstLetter");
  ASSERT_NE(nullptr, div);
  ASSERT_EQ(ax::mojom::Role::kGenericContainer, div->RoleValue());
  ASSERT_EQ(1, div->UnignoredChildCountSlow());
  EXPECT_TRUE(div->IsLineBreakingObject());

  AXObject* div_text = div->FirstChildIncludingIgnored();
  ASSERT_NE(nullptr, div_text);
  ASSERT_EQ(ax::mojom::Role::kStaticText, div_text->RoleValue());
  EXPECT_FALSE(div_text->IsLineBreakingObject());

  div_text->LoadInlineTextBoxes();
  ASSERT_EQ(1, div_text->UnignoredChildCountSlow());
  ASSERT_EQ(ax::mojom::Role::kInlineTextBox,
            div_text->UnignoredChildAtSlow(0)->RoleValue());
  ASSERT_EQ(div_text->UnignoredChildAtSlow(0)->ComputedName(), "First letter");
  EXPECT_FALSE(div_text->UnignoredChildAtSlow(0)->IsLineBreakingObject());
}

TEST_F(AccessibilityTest, SlotIsLineBreakingObject) {
  // Even though a <span>, <b> and <i> element are not line-breaking, a
  // paragraph element in the shadow DOM should be.
  const char* body_content = R"HTML(
      <span id="host">
        <b slot="slot1" id="slot1">slot1</b>
        <i slot="slot2" id="slot2">slot2</i>
      </span>)HTML";
  const char* shadow_content = R"HTML(
      <p><slot name="slot1"></slot></p>
      <p><slot name="slot2"></slot></p>
      )HTML";
  SetBodyContent(body_content);
  ShadowRoot& shadow_root =
      GetElementById("host")->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes(String::FromUtf8(shadow_content),
                                              ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();

  const AXObject* host = GetAXObjectByElementId("host");
  ASSERT_NE(nullptr, host);
  ASSERT_EQ(ax::mojom::Role::kGenericContainer, host->RoleValue());
  EXPECT_FALSE(host->IsLineBreakingObject());
  EXPECT_TRUE(host->ParentObjectUnignored()->IsLineBreakingObject());

  const AXObject* slot1 = GetAXObjectByElementId("slot1");
  ASSERT_NE(nullptr, slot1);
  ASSERT_EQ(ax::mojom::Role::kGenericContainer, slot1->RoleValue());
  EXPECT_FALSE(slot1->IsLineBreakingObject());
  EXPECT_TRUE(slot1->ParentObjectUnignored()->IsLineBreakingObject());

  const AXObject* slot2 = GetAXObjectByElementId("slot2");
  ASSERT_NE(nullptr, slot2);
  ASSERT_EQ(ax::mojom::Role::kGenericContainer, slot2->RoleValue());
  EXPECT_FALSE(slot2->IsLineBreakingObject());
  EXPECT_TRUE(slot2->ParentObjectUnignored()->IsLineBreakingObject());
}

TEST_F(AccessibilityTest,
       LineBreakInDisplayLockedWithScreenReaderIsLineBreakingObject) {
  SetBodyInnerHTML(R"HTML(
      <div id="spacer"
          style="height: 30000px; contain-intrinsic-size: 1px 30000px;"></div>
      <p id="lockedContainer" style="content-visibility: auto">
        Line 1
        <br id="br" style="content-visibility: hidden">
        Line 2
      </p>
      )HTML");

  const AXObject* paragraph = GetAXObjectByElementId("lockedContainer");
  ASSERT_NE(nullptr, paragraph);
  ASSERT_EQ(ax::mojom::Role::kParagraph, paragraph->RoleValue());
  ASSERT_EQ(3, paragraph->UnignoredChildCountSlow());
  ASSERT_EQ(paragraph->GetNode(),
            DisplayLockUtilities::LockedInclusiveAncestorPreventingPaint(
                *paragraph->GetNode()))
      << "The <p> element should be display locked.";
  EXPECT_TRUE(paragraph->IsLineBreakingObject());

  const AXObject* br = GetAXObjectByElementId("br");
  ASSERT_NE(nullptr, br);
  ASSERT_EQ(ax::mojom::Role::kGenericContainer, br->RoleValue())
      << "The <br> child should be display locked and thus have a generic "
         "role.";
  ASSERT_EQ(paragraph->GetNode(),
            DisplayLockUtilities::LockedInclusiveAncestorPreventingPaint(
                *br->GetNode()))
      << "The <br> child should be display locked.";
  EXPECT_TRUE(br->IsLineBreakingObject());
}

TEST_F(AccessibilityTest, DisplayLockedContentWithoutScreenReaderIsHidden) {
  ax_context_ = std::make_unique<AXContext>(GetDocument(), ui::kAXModeComplete);
  SetBodyInnerHTML(R"HTML(
      <div id="spacer"
          style="height: 30000px; contain-intrinsic-size: 1px 30000px;"></div>
      <p id="lockedContainer" style="content-visibility: auto">
        Line 1
        <br id="br" style="content-visibility: hidden">
        Line 2
      </p>
      )HTML");

  const AXObject* paragraph = GetAXObjectByElementId("lockedContainer");
  ASSERT_NE(nullptr, paragraph);
  ASSERT_EQ(ax::mojom::Role::kParagraph, paragraph->RoleValue());
  ASSERT_EQ(0, paragraph->UnignoredChildCountSlow());
  ASSERT_EQ(paragraph->GetNode(),
            DisplayLockUtilities::LockedInclusiveAncestorPreventingPaint(
                *paragraph->GetNode()))
      << "The <p> element should be display locked.";
}

TEST_F(AccessibilityTest, ComputedDetailsRelationWithDisplayLockedHintPopover) {
  // A popover="hint" inside content-visibility:hidden is pruned from the AX
  // tree when no screen reader is present (as in kAXModeComplete), so
  // AXObjectCache::Get() returns null while popoverOpen() stays true.
  // Serializing an invoking element with such a target must not dereference
  // that null result.
  ax_context_ = std::make_unique<AXContext>(GetDocument(), ui::kAXModeComplete);
  SetBodyInnerHTML(R"HTML(
      <div style="content-visibility: hidden">
        <div id="popoverTargetHint" popover="hint">tooltip</div>
      </div>
      <button id="popoverTargetButton"
              popovertarget="popoverTargetHint">A</button>
      <div style="content-visibility: hidden">
        <div id="commandForHint" popover="hint">tooltip</div>
      </div>
      <button id="commandForButton" commandfor="commandForHint"
              command="show-popover">B</button>
      )HTML");

  // Returns the button's serialized details relation IDs.
  auto details_ids = [&](const char* button_id) -> std::vector<int32_t> {
    AXObject* ax_button = GetAXObjectByElementId(button_id);
    if (!ax_button) {
      ADD_FAILURE() << "No AXObject for " << button_id;
      return {};
    }
    ScopedFreezeAXCache freeze(GetAXObjectCache());
    ui::AXNodeData node_data;
    ax_button->Serialize(&node_data, ui::kAXModeComplete);
    return base::ToVector(node_data.GetIntListAttribute(
        ax::mojom::IntListAttribute::kDetailsIds));
  };

  // popovertarget: the hint is open in the DOM but absent from the AX tree.
  auto* popover_target_hint =
      To<HTMLElement>(GetElementById("popoverTargetHint"));
  popover_target_hint->showPopover(ASSERT_NO_EXCEPTION);
  ASSERT_TRUE(popover_target_hint->popoverOpen());
  ASSERT_EQ(nullptr, GetAXObjectCache().Get(popover_target_hint));
  EXPECT_TRUE(details_ids("popoverTargetButton").empty());

  // commandfor: the hint is open in the DOM but absent from the AX tree.
  auto* command_for_hint = To<HTMLElement>(GetElementById("commandForHint"));
  command_for_hint->showPopover(ASSERT_NO_EXCEPTION);
  ASSERT_TRUE(command_for_hint->popoverOpen());
  ASSERT_EQ(nullptr, GetAXObjectCache().Get(command_for_hint));
  EXPECT_TRUE(details_ids("commandForButton").empty());
}

TEST_F(AccessibilityTest, ComputedDetailsRelationForPlainContentPopover) {
  // For popovertarget and commandfor invoking elements, a plain-content hint
  // popover is excluded from the details relation, while a plain-content
  // manual popover still establishes the relation.
  SetBodyInnerHTML(R"HTML(
      <div id="hintPopover" popover="hint">tooltip</div>
      <div id="manualPopover" popover="manual">plain</div>
      <button id="popoverTargetHintButton"
              popovertarget="hintPopover">A</button>
      <button id="popoverTargetManualButton"
              popovertarget="manualPopover">B</button>
      <button id="commandForHintButton" commandfor="hintPopover"
              command="show-popover">C</button>
      <button id="commandForManualButton" commandfor="manualPopover"
              command="show-popover">D</button>
      )HTML");

  auto* hint_popover = To<HTMLElement>(GetElementById("hintPopover"));
  hint_popover->showPopover(ASSERT_NO_EXCEPTION);
  auto* manual_popover = To<HTMLElement>(GetElementById("manualPopover"));
  manual_popover->showPopover(ASSERT_NO_EXCEPTION);
  ASSERT_TRUE(hint_popover->popoverOpen());
  ASSERT_TRUE(manual_popover->popoverOpen());
  GetAXObjectCache().UpdateAXForAllDocuments();

  // Both target popovers are present in the AX tree and have plain content,
  // so popover type is the relevant difference within each pair below.
  const AXObject* ax_hint_popover = GetAXObjectByElementId("hintPopover");
  ASSERT_NE(nullptr, ax_hint_popover);
  ASSERT_TRUE(ax_hint_popover->IsPlainContent());
  const AXObject* ax_manual_popover = GetAXObjectByElementId("manualPopover");
  ASSERT_NE(nullptr, ax_manual_popover);
  ASSERT_TRUE(ax_manual_popover->IsPlainContent());

  // Returns the button's serialized details relation IDs.
  auto details_ids = [&](const char* button_id) -> std::vector<int32_t> {
    AXObject* ax_button = GetAXObjectByElementId(button_id);
    if (!ax_button) {
      ADD_FAILURE() << "No AXObject for " << button_id;
      return {};
    }
    ScopedFreezeAXCache freeze(GetAXObjectCache());
    ui::AXNodeData node_data;
    ax_button->Serialize(&node_data, ui::kAXModeComplete);
    return base::ToVector(node_data.GetIntListAttribute(
        ax::mojom::IntListAttribute::kDetailsIds));
  };

  const std::vector<int32_t> manual_popover_ids = {
      static_cast<int32_t>(ax_manual_popover->AXObjectID())};
  EXPECT_TRUE(details_ids("popoverTargetHintButton").empty());
  EXPECT_EQ(manual_popover_ids, details_ids("popoverTargetManualButton"));
  EXPECT_TRUE(details_ids("commandForHintButton").empty());
  EXPECT_EQ(manual_popover_ids, details_ids("commandForManualButton"));
}

TEST_F(AccessibilityTest, ListMarkerIsNotLineBreakingObject) {
  SetBodyInnerHTML(R"HTML(
      <style>
        ul li::marker {
          content: "X";
        }
      </style>
      <ul id="unorderedList">
        <li id="unorderedListItem">.....
          Unordered item 1
        </li>
      </ul>
      <ol id="orderedList">
        <li id="orderedListItem">
          Ordered item 1
        </li>
      </ol>
      )HTML");

  const AXObject* unordered_list = GetAXObjectByElementId("unorderedList");
  ASSERT_NE(nullptr, unordered_list);
  ASSERT_EQ(ax::mojom::Role::kList, unordered_list->RoleValue());
  EXPECT_TRUE(unordered_list->IsLineBreakingObject());

  const AXObject* unordered_list_item =
      GetAXObjectByElementId("unorderedListItem");
  ASSERT_NE(nullptr, unordered_list_item);
  ASSERT_EQ(ax::mojom::Role::kListItem, unordered_list_item->RoleValue());
  EXPECT_TRUE(unordered_list_item->IsLineBreakingObject());

  const AXObject* unordered_list_marker =
      unordered_list_item->UnignoredChildAtSlow(0);
  ASSERT_NE(nullptr, unordered_list_marker);
  ASSERT_EQ(ax::mojom::Role::kListMarker, unordered_list_marker->RoleValue());
  EXPECT_FALSE(unordered_list_marker->IsLineBreakingObject());

  const AXObject* ordered_list = GetAXObjectByElementId("orderedList");
  ASSERT_NE(nullptr, ordered_list);
  ASSERT_EQ(ax::mojom::Role::kList, ordered_list->RoleValue());
  EXPECT_TRUE(ordered_list->IsLineBreakingObject());

  const AXObject* ordered_list_item = GetAXObjectByElementId("orderedListItem");
  ASSERT_NE(nullptr, ordered_list_item);
  ASSERT_EQ(ax::mojom::Role::kListItem, ordered_list_item->RoleValue());
  EXPECT_TRUE(ordered_list_item->IsLineBreakingObject());

  const AXObject* ordered_list_marker = ordered_list_item->UnignoredChildAtSlow(0);
  ASSERT_NE(nullptr, ordered_list_marker);
  ASSERT_EQ(ax::mojom::Role::kListMarker, ordered_list_marker->RoleValue());
  EXPECT_FALSE(ordered_list_marker->IsLineBreakingObject());
}

TEST_F(AccessibilityTest, CheckNoDuplicateChildren) {
  // Clear inline text boxes and refresh the tree.
  ui::AXMode mode(ui::kAXModeDefaultForTests);
  mode.set_mode(ui::AXMode::kInlineTextBoxes, false);
  ax_context_->SetAXMode(mode);
  GetAXObjectCache().MarkDocumentDirty();
  GetAXObjectCache().UpdateAXForAllDocuments();

  SetBodyInnerHTML(R"HTML(
     <select id="sel"><option>1</option></select>
    )HTML");

  AXObject* ax_select = GetAXObjectByElementId("sel");
  ax_select->SetNeedsToUpdateChildren();
  GetAXObjectCache().UpdateAXForAllDocuments();

  ASSERT_EQ(
      ax_select->FirstChildIncludingIgnored()->ChildCountIncludingIgnored(), 1);
}

TEST_F(AccessibilityTest, InitRelationCacheLabelFor) {
  // Most other tests already have accessibility initialized
  // first, but we don't want to in this test.
  //
  // Get rid of the AXContext so the AXObjectCache is destroyed.
  ax_context_.reset(nullptr);

  SetBodyInnerHTML(R"HTML(
      <label for="a"></label>
      <input id="a">
      <input id="b">
    )HTML");

  // Now recreate an AXContext, simulating what happens if accessibility
  // is enabled after the document is loaded.
  ax_context_ =
      std::make_unique<AXContext>(GetDocument(), ui::kAXModeDefaultForTests);

  const AXObject* root = GetAXRootObject();
  ASSERT_NE(nullptr, root);
  const AXObject* input_a = GetAXObjectByElementId("a");
  ASSERT_NE(nullptr, input_a);
  const AXObject* input_b = GetAXObjectByElementId("b");
  ASSERT_NE(nullptr, input_b);
}

TEST_F(AccessibilityTest, InitRelationCacheAriaOwns) {
  // Most other tests already have accessibility initialized
  // first, but we don't want to in this test.
  //
  // Get rid of the AXContext so the AXObjectCache is destroyed.
  ax_context_.reset(nullptr);

  SetBodyInnerHTML(R"HTML(
      <ul id="ul" aria-owns="li"></ul>
      <div role="section" id="div">
        <li id="li"></li>
      </div>
    )HTML");

  // Now recreate an AXContext, simulating what happens if accessibility
  // is enabled after the document is loaded.
  ax_context_ =
      std::make_unique<AXContext>(GetDocument(), ui::kAXModeDefaultForTests);

  const AXObject* root = GetAXRootObject();
  ASSERT_NE(nullptr, root);

  // Note: retrieve the LI first and check that its parent is not
  // the paragraph element. If we were to retrieve the UL element,
  // that would trigger the aria-owns check and wouln't allow us to
  // test whether the relation cache was initialized.
  const AXObject* li = GetAXObjectByElementId("li");
  ASSERT_NE(nullptr, li);

  const AXObject* div = GetAXObjectByElementId("div");
  ASSERT_NE(nullptr, div);
  EXPECT_NE(li->ParentObjectUnignored(), div);

  const AXObject* ul = GetAXObjectByElementId("ul");
  ASSERT_NE(nullptr, ul);

  EXPECT_EQ(li->ParentObjectUnignored(), ul);
}

TEST_F(AccessibilityTest, IsSelectedFromFocusSupported) {
  SetBodyInnerHTML(R"HTML(
      <input role="combobox" type="search" aria-expanded="true"
              aria-haspopup="true" aria-autocomplete="list1" aria-owns="list1">
      <ul id="list1" role="listbox">
        <li id="option1" role="option" tabindex="-1">Apple</li>
      </ul>
      <input role="combobox" type="search" aria-expanded="true"
              aria-haspopup="true" aria-autocomplete="list2" aria-owns="list2">
      <ul id="list2" role="listbox">
        <li id="option2" role="row" tabindex="-1">Apple</li>
      </ul>
      <input role="combobox" type="search" aria-expanded="true"
              aria-haspopup="true" aria-autocomplete="list3" aria-owns="list3">
      <ul id="list3" role="listbox">
        <li id="option3" role="option" tabindex="-1"
            aria-selected="false">Apple</li>
      </ul>
      <input role="combobox" type="search" aria-expanded="true"
              aria-haspopup="true" aria-autocomplete="list4" aria-owns="list4">
      <ul id="list4" role="listbox">
        <li id="option4" role="option" tabindex="-1"
            aria-selected="true">Apple</li>
        <li id="option5" role="option" tabindex="-1">Orange</li>
      </ul>
    )HTML");

  const AXObject* option1 = GetAXObjectByElementId("option1");
  ASSERT_NE(option1, nullptr);
  const AXObject* option2 = GetAXObjectByElementId("option2");
  ASSERT_NE(option2, nullptr);
  const AXObject* option3 = GetAXObjectByElementId("option3");
  ASSERT_NE(option3, nullptr);
  const AXObject* option4 = GetAXObjectByElementId("option4");
  ASSERT_NE(option4, nullptr);
  const AXObject* option5 = GetAXObjectByElementId("option5");
  ASSERT_NE(option5, nullptr);

  EXPECT_TRUE(option1->IsSelectedFromFocusSupported());
  EXPECT_FALSE(option2->IsSelectedFromFocusSupported());
  EXPECT_FALSE(option3->IsSelectedFromFocusSupported());
  EXPECT_FALSE(option4->IsSelectedFromFocusSupported());
  EXPECT_FALSE(option5->IsSelectedFromFocusSupported());
}

TEST_F(AccessibilityTest, GetBoundsInFrameCoordinatesSvgText) {
  SetBodyInnerHTML(R"HTML(
  <svg width="800" height="600" xmlns="http://www.w3.org/2000/svg">
    <text id="t1" x="100">Text1</text>
    <text id="t2" x="50">Text1</text>
  </svg>)HTML");

  AXObject* text1 = GetAXObjectByElementId("t1");
  ASSERT_NE(text1, nullptr);
  AXObject* text2 = GetAXObjectByElementId("t2");
  ASSERT_NE(text2, nullptr);
  PhysicalRect bounds1 = text1->GetBoundsInFrameCoordinates();
  PhysicalRect bounds2 = text2->GetBoundsInFrameCoordinates();

  // Check if bounding boxes for SVG <text> respect to positioning
  // attributes such as 'x'.
  EXPECT_GT(bounds1.X(), bounds2.X());
}

TEST_F(AccessibilityTest, ComputeIsInertReason) {
  NonThrowableExceptionState exception_state;
  SetBodyInnerHTML(R"HTML(
    <div id="div1" inert>inert</div>
    <dialog id="dialog1">dialog</dialog>
    <dialog id="dialog2" inert>inert dialog</dialog>
    <p id="p1">fullscreen</p>
    <p id="p2" inert>inert fullscreen</p>
  )HTML");

  Document& document = GetDocument();
  Element* body = document.body();
  Element* div1 = GetElementById("div1");
  Node* div1_text = div1->firstChild();
  auto* dialog1 = To<HTMLDialogElement>(GetElementById("dialog1"));
  Node* dialog1_text = dialog1->firstChild();
  auto* dialog2 = To<HTMLDialogElement>(GetElementById("dialog2"));
  Node* dialog2_text = dialog2->firstChild();
  Element* p1 = GetElementById("p1");
  Node* p1_text = p1->firstChild();
  Element* p2 = GetElementById("p2");
  Node* p2_text = p2->firstChild();

  auto AssertInertReasons = [&](Node* node, AXIgnoredReason expectation) {
    AXObject* object = GetAXObjectCache().Get(node);
    ASSERT_NE(object, nullptr);
    AXObject::IgnoredReasons reasons;
    ASSERT_TRUE(object->ComputeIsInert(&reasons));
    ASSERT_EQ(reasons.size(), 1u);
    ASSERT_EQ(reasons[0].reason, expectation);
  };
  auto AssertNotInert = [&](Node* node) {
    AXObject* object = GetAXObjectCache().Get(node);
    ASSERT_NE(object, nullptr);
    AXObject::IgnoredReasons reasons;
    ASSERT_FALSE(object->ComputeIsInert(&reasons));
    ASSERT_EQ(reasons.size(), 0u);
  };
  auto EnterFullscreen = [&](Element* element) {
    LocalFrame::NotifyUserActivation(
        document.GetFrame(), mojom::UserActivationNotificationType::kTest);
    Fullscreen::RequestFullscreen(*element);
    Fullscreen::DidResolveEnterFullscreenRequest(document, /*granted*/ true);
  };
  auto ExitFullscreen = [&]() {
    Fullscreen::FullyExitFullscreen(document);
    Fullscreen::DidExitFullscreen(document);
  };

  AssertNotInert(body);
  AssertInertReasons(div1, kAXInertStyle);
  AssertInertReasons(div1_text, kAXInertStyle);
  AssertNotInert(dialog1);
  AssertNotInert(dialog1_text);
  AssertNotInert(dialog2);
  AssertNotInert(dialog2_text);
  AssertNotInert(p1);
  AssertNotInert(p1_text);
  AssertInertReasons(p2, kAXInertStyle);
  AssertInertReasons(p2_text, kAXInertStyle);

  dialog1->showModal(exception_state);

  AssertInertReasons(body, kAXActiveModalDialog);
  AssertInertReasons(div1, kAXActiveModalDialog);
  AssertInertReasons(div1_text, kAXActiveModalDialog);
  AssertNotInert(dialog1);
  AssertNotInert(dialog1_text);
  AssertInertReasons(dialog2, kAXActiveModalDialog);
  AssertInertReasons(dialog2_text, kAXActiveModalDialog);
  AssertInertReasons(p1, kAXActiveModalDialog);
  AssertInertReasons(p1_text, kAXActiveModalDialog);
  AssertInertReasons(p2, kAXActiveModalDialog);
  AssertInertReasons(p2_text, kAXActiveModalDialog);

  dialog2->showModal(exception_state);

  AssertInertReasons(body, kAXActiveModalDialog);
  AssertInertReasons(div1, kAXActiveModalDialog);
  AssertInertReasons(div1_text, kAXActiveModalDialog);
  AssertInertReasons(dialog1, kAXActiveModalDialog);
  AssertInertReasons(dialog1_text, kAXActiveModalDialog);
  AssertInertReasons(dialog2, kAXInertStyle);
  AssertInertReasons(dialog2_text, kAXInertStyle);
  AssertInertReasons(p1, kAXActiveModalDialog);
  AssertInertReasons(p1_text, kAXActiveModalDialog);
  AssertInertReasons(p2, kAXActiveModalDialog);
  AssertInertReasons(p2_text, kAXActiveModalDialog);

  EnterFullscreen(p1);

  AssertInertReasons(body, kAXActiveModalDialog);
  AssertInertReasons(div1, kAXActiveModalDialog);
  AssertInertReasons(div1_text, kAXActiveModalDialog);
  AssertInertReasons(dialog1, kAXActiveModalDialog);
  AssertInertReasons(dialog1_text, kAXActiveModalDialog);
  AssertInertReasons(dialog2, kAXInertStyle);
  AssertInertReasons(dialog2_text, kAXInertStyle);
  AssertInertReasons(p1, kAXActiveModalDialog);
  AssertInertReasons(p1_text, kAXActiveModalDialog);
  AssertInertReasons(p2, kAXActiveModalDialog);
  AssertInertReasons(p2_text, kAXActiveModalDialog);

  dialog1->close();
  dialog2->close();

  AssertInertReasons(body, kAXActiveFullscreenElement);
  AssertInertReasons(div1, kAXActiveFullscreenElement);
  AssertInertReasons(div1_text, kAXActiveFullscreenElement);
  AssertInertReasons(dialog1, kAXActiveFullscreenElement);
  AssertInertReasons(dialog1_text, kAXActiveFullscreenElement);
  AssertInertReasons(dialog2, kAXActiveFullscreenElement);
  AssertInertReasons(dialog2_text, kAXActiveFullscreenElement);
  AssertNotInert(p1);
  AssertNotInert(p1_text);
  AssertInertReasons(p2, kAXActiveFullscreenElement);
  AssertInertReasons(p2_text, kAXActiveFullscreenElement);

  ExitFullscreen();
  EnterFullscreen(p2);

  AssertInertReasons(body, kAXActiveFullscreenElement);
  AssertInertReasons(div1, kAXActiveFullscreenElement);
  AssertInertReasons(div1_text, kAXActiveFullscreenElement);
  AssertInertReasons(dialog1, kAXActiveFullscreenElement);
  AssertInertReasons(dialog1_text, kAXActiveFullscreenElement);
  AssertInertReasons(dialog2, kAXActiveFullscreenElement);
  AssertInertReasons(dialog2_text, kAXActiveFullscreenElement);
  AssertInertReasons(p1, kAXActiveFullscreenElement);
  AssertInertReasons(p1_text, kAXActiveFullscreenElement);
  AssertInertReasons(p2, kAXInertStyle);
  AssertInertReasons(p2_text, kAXInertStyle);

  ExitFullscreen();

  AssertNotInert(body);
  AssertInertReasons(div1, kAXInertStyle);
  AssertInertReasons(div1_text, kAXInertStyle);
  AssertNotInert(dialog1);
  AssertNotInert(dialog1_text);
  AssertNotInert(dialog2);
  AssertNotInert(dialog2_text);
  AssertNotInert(p1);
  AssertNotInert(p1_text);
  AssertInertReasons(p2, kAXInertStyle);
  AssertInertReasons(p2_text, kAXInertStyle);
}

TEST_F(AccessibilityTest, CanSetFocusInCanvasFallbackContent) {
  // Script is required to create a real LayoutHTMLCanvas, see:
  // `HTMLCanvasElement::CreateLayoutObject`.
  GetDocument().GetSettings()->SetScriptEnabled(true);
  SetBodyInnerHTML(R"HTML(
    <canvas>
      <section>
        <div tabindex="-1" id="div"></div>
        <span tabindex="-1" id="span"></div>
        <a tabindex="-1" id="a"></a>
      </section>
      <section hidden>
        <div tabindex="-1" id="div-hidden"></div>
        <span tabindex="-1" id="span-hidden"></div>
        <a tabindex="-1" id="a-hidden"></a>
      </section>
      <section inert>
        <div tabindex="-1" id="div-inert"></div>
        <span tabindex="-1" id="span-inert"></div>
        <a tabindex="-1" id="a-inert"></a>
      </section>
      <section hidden inert>
        <div tabindex="-1" id="div-hidden-inert"></div>
        <span tabindex="-1" id="span-hidden-inert"></div>
        <a tabindex="-1" id="a-hidden-inert"></a>
      </section>
    </div>
  )HTML");

  // Elements being used as relevant canvas fallback content can be focusable.
  ASSERT_TRUE(GetAXObjectByElementId("div")->CanSetFocusAttribute());
  ASSERT_TRUE(GetAXObjectByElementId("span")->CanSetFocusAttribute());
  ASSERT_TRUE(GetAXObjectByElementId("a")->CanSetFocusAttribute());

  // But they are not focusable if in a display:none subtree...
  ASSERT_FALSE(GetAXObjectByElementId("div-hidden")->CanSetFocusAttribute());
  ASSERT_FALSE(GetAXObjectByElementId("span-hidden")->CanSetFocusAttribute());
  ASSERT_FALSE(GetAXObjectByElementId("a-hidden")->CanSetFocusAttribute());

  // ...nor if inert...
  ASSERT_FALSE(GetAXObjectByElementId("div-inert")->CanSetFocusAttribute());
  ASSERT_FALSE(GetAXObjectByElementId("span-inert")->CanSetFocusAttribute());
  ASSERT_FALSE(GetAXObjectByElementId("a-inert")->CanSetFocusAttribute());

  // ...nor a combination of both.
  ASSERT_FALSE(
      GetAXObjectByElementId("div-hidden-inert")->CanSetFocusAttribute());
  ASSERT_FALSE(
      GetAXObjectByElementId("span-hidden-inert")->CanSetFocusAttribute());
  ASSERT_FALSE(
      GetAXObjectByElementId("a-hidden-inert")->CanSetFocusAttribute());
}

TEST_F(AccessibilityTest, ScrollerFocusability) {
  SetBodyInnerHTML(R"HTML(
    <div id=scroller style="overflow:scroll;height:50px;">
      <div id=content style="height:1000px"></div>
    </div>
  )HTML");
  auto* scroller = GetAXObjectByElementId("scroller");
  auto* scroller_node = scroller->GetNode();
  EXPECT_TRUE(scroller_node);
  ASSERT_FALSE(scroller_node->IsFocused());

  ui::AXActionData action_data;
  action_data.action = ax::mojom::blink::Action::kDoDefault;
  const ui::AXTreeID div_child_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  action_data.target_node_id = scroller->AXObjectID();
  action_data.child_tree_id = div_child_tree_id;
  scroller->PerformAction(action_data);

  ASSERT_TRUE(scroller_node->IsFocused());
}

TEST_F(AccessibilityTest, ScrollButtonPseudoElement) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #scroller::scroll-button(block-end) {
      content: "Scroll down";
    }
    </style>
    <div id=scroller style="overflow:scroll;height:50px;">
      <div id=content style="height:1000px"></div>
    </div>
  )HTML");
  auto* scroller = GetElementById("scroller");
  auto* scrollButton = GetAXObjectByElementId(
      "scroller", PseudoId::kPseudoIdScrollButtonBlockEnd);
  ui::AXActionData action_data;
  action_data.action = ax::mojom::blink::Action::kDoDefault;
  const ui::AXTreeID div_child_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  action_data.target_node_id = scrollButton->AXObjectID();
  action_data.child_tree_id = div_child_tree_id;

  scrollButton->PerformAction(action_data);
  ASSERT_GT(scroller->scrollTop(), 0);
}

TEST_F(AccessibilityTest, ScrollMarkerPseudoElement) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #scroller {
      scroll-marker-group: before;
    }
    #scroller::scroll-marker-group {
      height: 100px;
      width: 50px;
    }
    .marker::scroll-marker {
      content: "Target";
      height: 50px;
      width: 50px;
    }
    </style>
    <div id=scroller style="overflow:scroll;height:50px;">
      <div class=marker></div>
      <div id=content style="height:1000px"></div>
      <div id=target class=marker></div>
    </div>
  )HTML");
  auto* scroller = GetElementById("scroller");
  auto* scrollMarker =
      GetAXObjectByElementId("target", PseudoId::kPseudoIdScrollMarker);
  ui::AXActionData action_data;
  action_data.action = ax::mojom::blink::Action::kDoDefault;
  const ui::AXTreeID div_child_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  action_data.target_node_id = scrollMarker->AXObjectID();
  action_data.child_tree_id = div_child_tree_id;

  scrollMarker->PerformAction(action_data);
  ASSERT_GT(scroller->scrollTop(), 0);
}

TEST_F(AccessibilityTest, ScrollToMakeVisible) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #scroller {
      overflow: auto;
      height: 300px;
      width: 300px;
    }
    #target {
      margin-top: 250px;
      height: 200px;
      width: 100px;
      background-color: blue;
      scroll-margin: 0px;
    }
    #inline_container {
      margin-top: -450px;
    }
    .inline_pusher {
      display: inline-block;
      width: 100%;
      height: 800px;
    }
    .spacer {
      height: 1000px;
    }
    </style>
    <div id="scroller">
      <div id="target"></div>
      <div id="inline_container">
        <span class="inline_pusher"></span>
        <span id="inline_target">Inline target text</span>
      </div>
      <div class="spacer"></div>
    </div>
  )HTML");

  Element* scroller = GetElementById("scroller");
  Element* target = GetElementById("target");
  Element* inline_target = GetElementById("inline_target");

  // 1. `ScrollToMakeVisible()` on a `LayoutBox` (`#target`) whose top edge
  // (`250px`) is inside the `300px` scroller but whose bottom (`450px`) extends
  // below the scroller should center `#target` vertically in the scroller
  // (`scrollTop = 250 + 100 - 150 = 200`), rather than stopping as soon as the
  // bottom edge enters the scroller (`scrollTop = 450 - 300 = 150`).
  ASSERT_EQ(scroller->scrollTop(), 0);
  WebAXObject ax_target = WebAXObject::FromWebNode(target);
  ax_target.ScrollToMakeVisible();
  EXPECT_EQ(scroller->scrollTop(), 200);

  // 2. `ScrollToMakeVisible()` on a `LayoutInline` (`#inline_target`) located
  // 800px down inside `#inline_container` (whose own top-left origin is at y=0)
  // should scroll `#inline_target` (y=800) into view (`scrollTop > 500`).
  scroller->setScrollTop(0);
  ASSERT_EQ(scroller->scrollTop(), 0);
  WebAXObject ax_inline_target = WebAXObject::FromWebNode(inline_target);
  ax_inline_target.ScrollToMakeVisible();
  EXPECT_GT(scroller->scrollTop(), 500);
}

TEST_F(AccessibilityTest, ScrollToMakeVisibleCentersPartiallyOffscreenTarget) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #scroller {
      overflow: auto;
      height: 200px;
      width: 200px;
    }
    #target {
      margin-top: 180px;
      height: 60px;
      width: 100px;
      scroll-margin: 0px;
    }
    .spacer {
      height: 1000px;
    }
    </style>
    <div id="scroller">
      <div id="target">Partially offscreen</div>
      <div class="spacer"></div>
    </div>
  )HTML");

  Element* scroller = GetElementById("scroller");
  Element* target = GetElementById("target");
  WebAXObject ax_target = WebAXObject::FromWebNode(target);

  // `#target` spans `[180, 240]` in a `200px` viewport (partially visible at
  // the bottom of the viewport). `ScrollToMakeVisible()` defaults to centering
  // (`scrollTop = 180 + 30 - 100 = 110`), placing `#target` at `[70, 130]` in
  // the middle of the viewport rather than stopping at the bottom edge
  // (`scrollTop = 180 + 60 - 200 = 40`, which would leave `#target` at
  // `[140, 200]`).
  ASSERT_EQ(scroller->scrollTop(), 0);
  ax_target.ScrollToMakeVisible();
  EXPECT_EQ(scroller->scrollTop(), 110);

  // Explicit `kScrollAlignmentClosestEdge` aligns the bottom edge with the
  // bottom of the viewport (`scrollTop = 180 + 60 - 200 = 40`).
  scroller->setScrollTop(0);
  ASSERT_EQ(scroller->scrollTop(), 0);
  ax_target.ScrollToMakeVisible(
      ax::mojom::blink::ScrollAlignment::kScrollAlignmentClosestEdge,
      ax::mojom::blink::ScrollAlignment::kScrollAlignmentClosestEdge,
      ax::mojom::blink::ScrollBehavior::kDoNotScrollIfVisible);
  EXPECT_EQ(scroller->scrollTop(), 40);

  // Single-axis `kNone` on horizontal with `kScrollAlignmentTop` on vertical
  // (used by Read Anything) aligns the top edge (`scrollTop = 180`).
  scroller->setScrollTop(0);
  ASSERT_EQ(scroller->scrollTop(), 0);
  ax_target.ScrollToMakeVisible(
      ax::mojom::blink::ScrollAlignment::kNone,
      ax::mojom::blink::ScrollAlignment::kScrollAlignmentTop,
      ax::mojom::blink::ScrollBehavior::kDoNotScrollIfVisible);
  EXPECT_EQ(scroller->scrollTop(), 180);

  // When `#target` (`[180, 240]`) is already fully visible inside `[110, 310]`,
  // `kDoNotScrollIfVisible` does not scroll, whereas `kScrollIfVisible` scrolls
  // `#target` to the requested alignment (`scrollTop = 180` for
  // `kScrollAlignmentTop`).
  scroller->setScrollTop(110);
  ASSERT_EQ(scroller->scrollTop(), 110);
  ax_target.ScrollToMakeVisible(
      ax::mojom::blink::ScrollAlignment::kScrollAlignmentCenter,
      ax::mojom::blink::ScrollAlignment::kScrollAlignmentTop,
      ax::mojom::blink::ScrollBehavior::kDoNotScrollIfVisible);
  EXPECT_EQ(scroller->scrollTop(), 110);

  ax_target.ScrollToMakeVisible(
      ax::mojom::blink::ScrollAlignment::kScrollAlignmentCenter,
      ax::mojom::blink::ScrollAlignment::kScrollAlignmentTop,
      ax::mojom::blink::ScrollBehavior::kScrollIfVisible);
  EXPECT_EQ(scroller->scrollTop(), 180);
}

TEST_F(AccessibilityTest, ScrollToMakeVisibleWithSubFocus) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #scroller {
      overflow: auto;
      height: 300px;
      width: 300px;
    }
    #target {
      margin-top: 250px;
      height: 200px;
      width: 100px;
      background-color: blue;
      scroll-margin: 0px;
    }
    #inline_container {
      margin-top: -450px;
    }
    .inline_pusher {
      display: inline-block;
      width: 100%;
      height: 800px;
    }
    .spacer {
      height: 1000px;
    }
    </style>
    <div id="scroller">
      <div id="target"></div>
      <div id="inline_container">
        <span class="inline_pusher"></span>
        <span id="inline_target">Inline target text</span>
      </div>
      <div class="spacer"></div>
    </div>
  )HTML");

  Element* scroller = GetElementById("scroller");
  Element* target = GetElementById("target");
  Element* inline_target = GetElementById("inline_target");
  WebAXObject ax_target = WebAXObject::FromWebNode(target);
  WebAXObject ax_inline_target = WebAXObject::FromWebNode(inline_target);

  // 1. Non-empty `(0, 0, w, h)` subfocus rect on `#inline_target` (simulating
  // `AXPlatformNodeBase::ScrollToNode`, `AXPlatformNodeWin::ScrollIntoView`,
  // and `AccessibilityBridgeFuchsiaImpl`, which pass a local bounding box with
  // origin `(0, 0)`).
  ASSERT_EQ(scroller->scrollTop(), 0);
  ax_inline_target.ScrollToMakeVisibleWithSubFocus(gfx::Rect(0, 0, 50, 20));
  EXPECT_GT(scroller->scrollTop(), 500);

  // 2. A non-empty subfocus rectangle (`(0, 0, 100, 200)`) in local coordinates
  // on a `LayoutBox` should scroll that sub-region into view.
  scroller->setScrollTop(0);
  ASSERT_EQ(scroller->scrollTop(), 0);
  ax_target.ScrollToMakeVisibleWithSubFocus(gfx::Rect(0, 0, 100, 200));
  ASSERT_GT(scroller->scrollTop(), 0);

  // 3. Zero-size point/edge subfocus rectangles:
  // - A `(0, 0, 0, 0)` top-left origin subfocus on `#target` (whose top-left
  //   origin at `y = 250px` is already inside the `0..300px` visible viewport)
  //   is already visible when using closest-edge alignment, so it does not
  //   scroll (contrasting with `ScrollToMakeVisible()`).
  scroller->setScrollTop(0);
  ASSERT_EQ(scroller->scrollTop(), 0);
  ax_target.ScrollToMakeVisibleWithSubFocus(
      gfx::Rect(0, 0, 0, 0),
      ax::mojom::blink::ScrollAlignment::kScrollAlignmentClosestEdge,
      ax::mojom::blink::ScrollAlignment::kScrollAlignmentClosestEdge,
      ax::mojom::blink::ScrollBehavior::kDoNotScrollIfVisible);
  ASSERT_EQ(scroller->scrollTop(), 0);

  // - A `(0, 0, 0, 0)` top-left origin subfocus on `#inline_target` is offset
  //   by `LocalBoundingBoxRectForAccessibility().origin()` (`y = 800px`, off
  //   screen) and scrolls `#inline_target` into view.
  ax_inline_target.ScrollToMakeVisibleWithSubFocus(
      gfx::Rect(0, 0, 0, 0),
      ax::mojom::blink::ScrollAlignment::kScrollAlignmentClosestEdge,
      ax::mojom::blink::ScrollAlignment::kScrollAlignmentClosestEdge,
      ax::mojom::blink::ScrollBehavior::kDoNotScrollIfVisible);
  EXPECT_GT(scroller->scrollTop(), 500);

  // - A subfocus point near the top of `#target` (`(0, 10, 0, 0)`, which maps
  //   to `y = 260px` inside the `0..300px` visible viewport) is already visible
  //   when using closest-edge alignment, so it should not scroll.
  scroller->setScrollTop(0);
  ASSERT_EQ(scroller->scrollTop(), 0);
  ax_target.ScrollToMakeVisibleWithSubFocus(
      gfx::Rect(0, 10, 0, 0),
      ax::mojom::blink::ScrollAlignment::kScrollAlignmentClosestEdge,
      ax::mojom::blink::ScrollAlignment::kScrollAlignmentClosestEdge,
      ax::mojom::blink::ScrollBehavior::kDoNotScrollIfVisible);
  ASSERT_EQ(scroller->scrollTop(), 0);

  // - A zero-size bottom-right corner point (`(100, 200, 0, 0)`, which maps to
  //   `y = 450px` below the `300px` viewport) or bottom-edge segment
  //   (`(0, 200, 100, 0)`) must preserve its non-zero local offset and scroll
  //   into view.
  ax_target.ScrollToMakeVisibleWithSubFocus(
      gfx::Rect(100, 200, 0, 0),
      ax::mojom::blink::ScrollAlignment::kScrollAlignmentClosestEdge,
      ax::mojom::blink::ScrollAlignment::kScrollAlignmentClosestEdge,
      ax::mojom::blink::ScrollBehavior::kDoNotScrollIfVisible);
  ASSERT_GT(scroller->scrollTop(), 0);

  scroller->setScrollTop(0);
  ASSERT_EQ(scroller->scrollTop(), 0);
  ax_target.ScrollToMakeVisibleWithSubFocus(
      gfx::Rect(0, 200, 100, 0),
      ax::mojom::blink::ScrollAlignment::kScrollAlignmentClosestEdge,
      ax::mojom::blink::ScrollAlignment::kScrollAlignmentClosestEdge,
      ax::mojom::blink::ScrollBehavior::kDoNotScrollIfVisible);
  ASSERT_GT(scroller->scrollTop(), 0);
}
TEST_F(AccessibilityTest, ScrollToMakeScrollerVisible) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #parent-scroller {
      overflow: auto;
      position: relative;
      height: 300px;
    }
    #scroller {
      overflow: auto;
      position: absolute;
      scroll-padding: 10px;
      /* Scrolling is necessary to see this scroller. */
      top: 2000px;
      width: 400px;
      height: 300px;
    }
    .spacer {
      width: 1600px;
    }
    </style>
    <div id="parent-scroller">
      <div id="scroller">
        <div class="spacer"></div>
      </div>
    </div>
  )HTML");
  Element* parent_scroller = GetElementById("parent-scroller");
  Element* scroller = GetElementById("scroller");
  // Scroll to 800px.
  scroller->scrollToForTesting(800, 0);
  ASSERT_EQ(scroller->scrollLeft(), 800);

  // Scrolling to make the scrolling element visible shouldn't scroll
  // that scrolling element itself - no amount of scrolling itself
  // changes its position on screen. If part of its scrolling content was
  // being targeted, the inner AXObject would be used.
  WebAXObject scrollerAXObject = WebAXObject::FromWebNode(scroller);
  scrollerAXObject.ScrollToMakeVisible();
  ASSERT_EQ(scroller->scrollLeft(), 800);

  // But it still should have scrolled the ancestor scroller down
  // to make the scroller visible.
  ASSERT_GT(parent_scroller->scrollTop(), 1700);
}

TEST_F(AccessibilityTest, CanComputeAsNaturalParent) {
  SetBodyInnerHTML(R"HTML(M<img usemap="#map"><map name="map"><hr><progress>
    <div><input type="range">M)HTML");

  Element* elem = GetDocument().QuerySelector(AtomicString("img"));
  EXPECT_FALSE(AXObject::CanComputeAsNaturalParent(elem));
  elem = GetDocument().QuerySelector(AtomicString("map"));
  EXPECT_FALSE(AXObject::CanComputeAsNaturalParent(elem));
  elem = GetDocument().QuerySelector(AtomicString("hr"));
  EXPECT_FALSE(AXObject::CanComputeAsNaturalParent(elem));
  elem = GetDocument().QuerySelector(AtomicString("progress"));
  EXPECT_FALSE(AXObject::CanComputeAsNaturalParent(elem));
  elem = GetDocument().QuerySelector(AtomicString("input"));
  EXPECT_FALSE(AXObject::CanComputeAsNaturalParent(elem));
  elem = GetDocument().QuerySelector(AtomicString("div"));
  EXPECT_TRUE(AXObject::CanComputeAsNaturalParent(elem));
  elem = GetDocument().QuerySelector(AtomicString("input"));
  EXPECT_FALSE(AXObject::CanComputeAsNaturalParent(elem));
}

TEST_F(AccessibilityTest, StitchChildTree) {
  // Script is required to create a real LayoutHTMLCanvas, see:
  // `HTMLCanvasElement::CreateLayoutObject`.
  GetDocument().GetSettings()->SetScriptEnabled(true);
  // Nodes that are descendants of the node at which a child tree was stitched
  // (the host node) make all descendants accessibility ignored, hence the
  // "ignored text" and "ignoredButton" nomenclature. The child tree will take
  // their place.
  //
  // If the host node is accessibility ignored, it should be altered to become
  // unignored, unless the host node was "ignored but included in tree" whereby
  // a change is not necessary.
  SetBodyInnerHTML(R"HTML(
      <!-- role="banner" so that it is included in the tree. -->
      <div id="div">
        <p id="paragraph">Ignored text.</P>
      </div>
      <input id="button" type="button" value="Test"
          style="display: none;" lang="fr-CA">  <!-- lang includes in tree -->
      <canvas id="canvas" aria-hidden="true" lang="fr-CA">
        <input id="ignoredButton" type="button" aria-hidden="false" value="Test">
        <p aria-hidden="false>More fallback content.</p>
      </canvas>)HTML");

  AXObject* root = GetAXRootObject();
  ASSERT_NE(nullptr, root);
  root->LoadInlineTextBoxes();

  AXObject* div = GetAXObjectByElementId("div");
  ASSERT_NE(nullptr, div);
  AXObject* paragraph = GetAXObjectByElementId("paragraph");
  ASSERT_NE(nullptr, paragraph);
  AXObject* paragraph_text = paragraph->DeepestFirstChildIncludingIgnored();
  ASSERT_NE(nullptr, paragraph_text);
  ASSERT_EQ(paragraph_text->RoleValue(),
            ax::mojom::blink::Role::kInlineTextBox);
  AXObject* button = GetAXObjectByElementId("button");
  ASSERT_NE(nullptr, button);
  AXObject* canvas = GetAXObjectByElementId("canvas");
  ASSERT_NE(nullptr, canvas);
  AXObject* ignored_button = GetAXObjectByElementId("ignoredButton");
  ASSERT_NE(nullptr, ignored_button);

  EXPECT_TRUE(div->IsIncludedInTree());
  EXPECT_TRUE(div->IsVisible());
  EXPECT_EQ(1, div->ChildCountIncludingIgnored());
  EXPECT_TRUE(paragraph->IsIncludedInTree());
  EXPECT_TRUE(paragraph->IsVisible());
  EXPECT_TRUE(paragraph_text->IsIncludedInTree());
  EXPECT_TRUE(paragraph_text->IsVisible());
  EXPECT_TRUE(button->IsIgnored());
  EXPECT_FALSE(button->IsVisible());
  EXPECT_TRUE(canvas->IsIgnored());
  EXPECT_FALSE(canvas->IsVisible());
  EXPECT_EQ(1, canvas->ChildCountIncludingIgnored());
  EXPECT_TRUE(ignored_button->IsIncludedInTree());
  EXPECT_FALSE(ignored_button->IsVisible());

  ui::AXActionData action_data;
  action_data.action = ax::mojom::blink::Action::kStitchChildTree;

  const ui::AXTreeID div_child_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  action_data.target_node_id = div->AXObjectID();
  action_data.child_tree_id = div_child_tree_id;
  div->PerformAction(action_data);

  const ui::AXTreeID button_child_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  action_data.target_node_id = button->AXObjectID();
  action_data.child_tree_id = button_child_tree_id;
  button->PerformAction(action_data);

  const ui::AXTreeID canvas_child_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  action_data.target_node_id = canvas->AXObjectID();
  action_data.child_tree_id = canvas_child_tree_id;
  canvas->PerformAction(action_data);

  ScopedFreezeAXCache freeze(GetAXObjectCache());

  ui::AXNodeData div_node_data;
  div->Serialize(&div_node_data, ui::AXMode::kExtendedProperties);
  ui::AXNodeData button_node_data;
  button->Serialize(&button_node_data, ui::AXMode::kExtendedProperties);
  ui::AXNodeData canvas_node_data;
  canvas->Serialize(&canvas_node_data, ui::AXMode::kExtendedProperties);

  EXPECT_EQ(div_child_tree_id.ToString(),
            div_node_data.GetStringAttribute(
                ax::mojom::blink::StringAttribute::kChildTreeId));
  EXPECT_EQ(button_child_tree_id.ToString(),
            button_node_data.GetStringAttribute(
                ax::mojom::blink::StringAttribute::kChildTreeId));
  EXPECT_EQ(canvas_child_tree_id.ToString(),
            canvas_node_data.GetStringAttribute(
                ax::mojom::blink::StringAttribute::kChildTreeId));

  // Fetch the hosting nodes again to ensure that we have their latest
  // incarnations, if any.
  div = GetAXObjectByElementId("div");
  ASSERT_NE(nullptr, div);
  button = GetAXObjectByElementId("button");
  ASSERT_NE(nullptr, button);
  canvas = GetAXObjectByElementId("canvas");
  ASSERT_NE(nullptr, canvas);

  EXPECT_TRUE(div->IsIncludedInTree());
  EXPECT_TRUE(div->IsVisible());
  EXPECT_EQ(0, div->ChildCountIncludingIgnored());
  EXPECT_TRUE(button->IsIncludedInTree())
      << "`button` should switch from ignored due to `display:none`, to "
         "included in the tree.";
  EXPECT_FALSE(button->IsVisible())
      << "The visibility state should not change, only the inclusion in the "
         "tree.";
  EXPECT_EQ(0, button->ChildCountIncludingIgnored());
  EXPECT_TRUE(canvas->IsIgnoredButIncludedInTree());
  EXPECT_FALSE(canvas->IsVisible())
      << "The visibility state should not change, only the inclusion in the "
         "tree.";
  EXPECT_EQ(0, canvas->ChildCountIncludingIgnored());

  // Try to re-create the pruned objects and check that they are still pruned.
  paragraph = GetAXObjectByElementId("paragraph");
  ASSERT_EQ(nullptr, paragraph);
  ignored_button = GetAXObjectByElementId("ignoredButton");
  ASSERT_EQ(nullptr, ignored_button);
}

TEST_F(AccessibilityTest, UpdateTreeUpdatesInheritedLiveProperty) {
  SetBodyInnerHTML(R"HTML(
      <main id="main">
        <p>some text</p>
        <div>
          <blockquote>
            <mark id="mark">
              nested text
            </mark>
          </blockquote>
        </div>
      </main>
      )HTML");

  AXObject* main = GetAXObjectByElementId("main");
  ASSERT_NE(nullptr, main);

  main->GetElement()->setAttribute(html_names::kAriaLiveAttr,
                                   AtomicString("polite"));
  GetAXObjectCache().UpdateAXForAllDocuments();

  AXObject* mark = GetAXObjectByElementId("mark");
  ASSERT_NE(nullptr, mark);
  // Ensure the new live region status has propagated to a deep descendant.
  ASSERT_NE(nullptr, mark->ContainerLiveRegionStatus());
}

TEST_F(AccessibilityTest, UpdateTreeUpdatesInheritedAriaHiddenProperty) {
  SetBodyInnerHTML(R"HTML(
      <main id="main">
        <p>some text</p>
        <div>
          <blockquote>
            <mark id="mark">
              nested text
            </mark>
          </blockquote>
        </div>
      </main>
      )HTML");

  AXObject* main = GetAXObjectByElementId("main");
  ASSERT_NE(nullptr, main);

  main->GetElement()->setAttribute(html_names::kAriaHiddenAttr,
                                   keywords::kTrue);
  GetAXObjectCache().UpdateAXForAllDocuments();

  AXObject* mark = GetAXObjectByElementId("mark");
  ASSERT_NE(nullptr, mark);
  // Ensure that aria-hidden has propagated to a deep descendant.
  ASSERT_TRUE(mark->IsAriaHidden());

  main = GetAXObjectByElementId("main");
  main->GetElement()->removeAttribute(html_names::kAriaHiddenAttr);
  GetAXObjectCache().UpdateAXForAllDocuments();

  // Ensure that clearing aria-hidden has propagated to a deep descendant.
  mark = GetAXObjectByElementId("mark");
  ASSERT_FALSE(mark->IsAriaHidden());
}

TEST_F(AccessibilityTest, UpdateTreeUpdatesInheritedInertProperty) {
  SetBodyInnerHTML(R"HTML(
      <main id="main">
        <p>some text</p>
        <div>
          <blockquote>
            <mark id="mark">
              nested text
            </mark>
          </blockquote>
        </div>
      </main>
      )HTML");

  AXObject* main = GetAXObjectByElementId("main");
  ASSERT_NE(nullptr, main);

  main->GetElement()->setAttribute(html_names::kInertAttr, keywords::kTrue);
  GetAXObjectCache().UpdateAXForAllDocuments();

  AXObject* mark = GetAXObjectByElementId("mark");
  ASSERT_NE(nullptr, mark);
  // Ensure inertness has propagated to a deep descendant.
  ASSERT_TRUE(mark->IsInert());
}

TEST_F(AccessibilityTest, UpdateTreeUpdatesInheritedDisabledProperty) {
  SetBodyInnerHTML(R"HTML(
      <fieldset id="fieldset">
        <p>some text</p>
        <div>
          <blockquote>
            <mark id="mark">
              nested text
            </mark>
          </blockquote>
        </div>
      </fieldset>
      )HTML");

  AXObject* fieldset = GetAXObjectByElementId("fieldset");
  ASSERT_NE(nullptr, fieldset);

  fieldset->GetElement()->setAttribute(html_names::kAriaDisabledAttr,
                                       keywords::kTrue);
  GetAXObjectCache().UpdateAXForAllDocuments();

  AXObject* mark = GetAXObjectByElementId("mark");
  ASSERT_NE(nullptr, mark);
  // Ensure that "ancestor is disabled" has propagated to a deep descendant.
  ASSERT_TRUE(mark->IsDescendantOfDisabledNode());
}

class RangeGroupAccessibilityTest : public AccessibilityTest {
 protected:
  void ExpectSerializedDisabledState(const char* id,
                                     ax::mojom::Restriction restriction) {
    SCOPED_TRACE(id);
    GetAXObjectCache().UpdateAXForAllDocuments();
    const AXObject* const object = GetAXObjectByElementId(id);
    ASSERT_NE(nullptr, object);
    ScopedFreezeAXCache freeze(GetAXObjectCache());
    ui::AXNodeData data;
    object->Serialize(&data, ui::kAXModeComplete);
    EXPECT_EQ(restriction, data.GetRestriction());
    if (data.role == ax::mojom::Role::kSlider) {
      EXPECT_EQ(restriction == ax::mojom::Restriction::kNone,
                data.HasAction(ax::mojom::Action::kIncrement));
      EXPECT_EQ(restriction == ax::mojom::Restriction::kNone,
                data.HasAction(ax::mojom::Action::kDecrement));
    }
  }

 private:
  ScopedRangeGroupForTest rangegroup_enabled_{true};
};

TEST_F(RangeGroupAccessibilityTest,
       NativeDisablednessPreservesLegendException) {
  SetBodyInnerHTML(R"HTML(
    <rangegroup id="group" role="group" aria-label="Volume" disabled>
      <legend>
        <input id="legend-range" type="range">
        <button id="legend-button">Legend</button>
        <button id="own-disabled" disabled>Disabled</button>
      </legend>
      <div>
        <input id="range" type="range">
        <button id="button">Action</button>
        <a id="link" href="#target">Link</a>
        <div id="focusable" tabindex="0">Focusable</div>
        <rangegroup role="group" aria-label="Nested">
          <legend><button id="nested-legend">Nested legend</button></legend>
          <input id="nested-range" type="range">
        </rangegroup>
      </div>
    </rangegroup>
  )HTML");

  for (const char* id : {"group", "range", "button", "own-disabled",
                         "nested-legend", "nested-range"}) {
    ExpectSerializedDisabledState(id, ax::mojom::Restriction::kDisabled);
  }
  for (const char* id :
       {"legend-range", "legend-button", "link", "focusable"}) {
    ExpectSerializedDisabledState(id, ax::mojom::Restriction::kNone);
  }

  GetElementById("group")->removeAttribute(html_names::kDisabledAttr);
  for (const char* id :
       {"group", "range", "button", "nested-legend", "nested-range"}) {
    ExpectSerializedDisabledState(id, ax::mojom::Restriction::kNone);
  }
  ExpectSerializedDisabledState("own-disabled",
                                ax::mojom::Restriction::kDisabled);
}

TEST_F(RangeGroupAccessibilityTest, AggregateDisablednessDoesNotPropagate) {
  SetBodyInnerHTML(R"HTML(
    <rangegroup id="group" role="group" aria-label="Volume">
      <input id="range" type="range" disabled>
      <div>
        <button id="button">Action</button>
        <textarea id="textarea"></textarea>
        <a id="link" href="#target">Link</a>
        <rangegroup id="nested" role="group" aria-label="Nested">
          <input id="nested-range" type="range">
        </rangegroup>
      </div>
    </rangegroup>
  )HTML");

  ExpectSerializedDisabledState("group", ax::mojom::Restriction::kDisabled);
  ExpectSerializedDisabledState("range", ax::mojom::Restriction::kDisabled);
  for (const char* id :
       {"button", "textarea", "link", "nested", "nested-range"}) {
    ExpectSerializedDisabledState(id, ax::mojom::Restriction::kNone);
  }

  GetElementById("range")->removeAttribute(html_names::kDisabledAttr);
  ExpectSerializedDisabledState("group", ax::mojom::Restriction::kNone);
  ExpectSerializedDisabledState("range", ax::mojom::Restriction::kNone);
  GetElementById("range")->setAttribute(html_names::kDisabledAttr,
                                        g_empty_atom);
  ExpectSerializedDisabledState("group", ax::mojom::Restriction::kDisabled);
  ExpectSerializedDisabledState("button", ax::mojom::Restriction::kNone);
  ExpectSerializedDisabledState("nested-range", ax::mojom::Restriction::kNone);
}

TEST_F(RangeGroupAccessibilityTest, AggregateDisablednessUpdatesFocusability) {
  SetBodyInnerHTML(R"HTML(
    <rangegroup id="group" role="group" aria-label="Volume" tabindex="0">
      <input id="range" type="range">
    </rangegroup>
  )HTML");

  const auto expect_group_state = [&](bool disabled) {
    SCOPED_TRACE(disabled);
    GetAXObjectCache().UpdateAXForAllDocuments();
    const AXObject* const group = GetAXObjectByElementId("group");
    ASSERT_NE(nullptr, group);
    ScopedFreezeAXCache freeze(GetAXObjectCache());
    ui::AXNodeData data;
    group->Serialize(&data, ui::kAXModeComplete);
    EXPECT_EQ(disabled ? ax::mojom::Restriction::kDisabled
                       : ax::mojom::Restriction::kNone,
              data.GetRestriction());
    EXPECT_EQ(!disabled, data.HasState(ax::mojom::State::kFocusable));
  };

  expect_group_state(/*disabled=*/false);
  GetElementById("range")->setAttribute(html_names::kDisabledAttr,
                                        g_empty_atom);
  expect_group_state(/*disabled=*/true);
  GetElementById("range")->removeAttribute(html_names::kDisabledAttr);
  expect_group_state(/*disabled=*/false);
  GetElementById("range")->setAttribute(html_names::kDisabledAttr,
                                        g_empty_atom);
  expect_group_state(/*disabled=*/true);
  GetElementById("range")->remove();
  expect_group_state(/*disabled=*/false);
}

TEST_F(RangeGroupAccessibilityTest, AriaDisabledInheritanceIsPreserved) {
  SetBodyInnerHTML(R"HTML(
    <div id="ancestor" role="group" aria-label="Outer">
      <rangegroup id="group" role="group" aria-label="Volume">
        <legend><button id="legend-button">Legend</button></legend>
        <input id="range" type="range">
        <button id="button">Action</button>
        <a id="link" href="#target">Link</a>
      </rangegroup>
    </div>
  )HTML");

  GetElementById("group")->setAttribute(html_names::kAriaDisabledAttr,
                                        keywords::kTrue);
  for (const char* id : {"legend-button", "range", "button", "link"}) {
    ExpectSerializedDisabledState(id, ax::mojom::Restriction::kDisabled);
  }
  GetElementById("group")->removeAttribute(html_names::kAriaDisabledAttr);
  GetElementById("ancestor")
      ->setAttribute(html_names::kAriaDisabledAttr, keywords::kTrue);
  for (const char* id : {"legend-button", "range", "button", "link"}) {
    ExpectSerializedDisabledState(id, ax::mojom::Restriction::kDisabled);
  }
  GetElementById("group")->setAttribute(html_names::kAriaDisabledAttr,
                                        keywords::kFalse);
  for (const char* id : {"legend-button", "range", "button", "link"}) {
    ExpectSerializedDisabledState(id, ax::mojom::Restriction::kNone);
  }
  GetElementById("group")->setAttribute(html_names::kDisabledAttr,
                                        g_empty_atom);
  ExpectSerializedDisabledState("range", ax::mojom::Restriction::kDisabled);
  ExpectSerializedDisabledState("button", ax::mojom::Restriction::kDisabled);
  ExpectSerializedDisabledState("legend-button", ax::mojom::Restriction::kNone);
  ExpectSerializedDisabledState("link", ax::mojom::Restriction::kNone);
}

class AccessibilityReplaceRangesTest : public AccessibilitySelectionTest {
 protected:
  ui::AXActionData SetSelectionTextAndCreateReplaceAction(
      const std::string& selection_text,
      const Vector<std::string>& replacement_strings) const {
    const Vector<AXSelection> selections =
        SetMultipleSelectionText(selection_text);
    EXPECT_EQ(selections.size(), replacement_strings.size())
        << "Number of selections in text (" << selections.size()
        << ") must match the number of replacement strings ("
        << replacement_strings.size() << ").";

    std::vector<int> start_anchor_ids;
    std::vector<int> start_offsets;
    std::vector<int> end_anchor_ids;
    std::vector<int> end_offsets;

    // Traversing the selections in reverse order so that we can safely apply
    // the replacement strings without interfering with replacements that appear
    // later in document.
    for (const AXSelection& selection : std::views::reverse(selections)) {
      const AXPosition anchor = selection.Anchor();
      EXPECT_TRUE(anchor.IsValid());
      EXPECT_TRUE(anchor.IsTextPosition());
      EXPECT_TRUE(anchor.ContainerObject());
      start_anchor_ids.push_back(anchor.ContainerObject()->AXObjectID());
      start_offsets.push_back(anchor.TextOffset());
      const AXPosition focus = selection.Focus();
      EXPECT_TRUE(focus.IsValid());
      EXPECT_TRUE(focus.IsTextPosition());
      EXPECT_TRUE(focus.ContainerObject());
      end_anchor_ids.push_back(focus.ContainerObject()->AXObjectID());
      end_offsets.push_back(focus.TextOffset());
    }

    ui::AXActionData action_data;
    action_data.action = ax::mojom::blink::Action::kReplaceRanges;
    action_data.AddIntListAttribute(
        ax::mojom::blink::IntListAttribute::kTextOperationStartAnchorIds,
        start_anchor_ids);
    action_data.AddIntListAttribute(
        ax::mojom::blink::IntListAttribute::kTextOperationStartOffsets,
        start_offsets);
    action_data.AddIntListAttribute(
        ax::mojom::blink::IntListAttribute::kTextOperationEndAnchorIds,
        end_anchor_ids);
    action_data.AddIntListAttribute(
        ax::mojom::blink::IntListAttribute::kTextOperationEndOffsets,
        end_offsets);
    action_data.AddStringListAttribute(
        ax::mojom::blink::StringListAttribute::kTextOperationReplacementStrings,
        std::vector<std::string>(replacement_strings.rbegin(),
                                 replacement_strings.rend()));

    return action_data;
  }
};

TEST_F(AccessibilityReplaceRangesTest, NoReplacement) {
  const ui::AXActionData action_data = SetSelectionTextAndCreateReplaceAction(
      R"HTML(<div contenteditable="true">Hello, World!</div>)HTML", {});

  GetAXRootObject()->PerformAction(action_data);

  EXPECT_EQ(R"HTML(<div contenteditable="true">Hello, World!</div>)HTML",
            GetDocument().body()->GetInnerHTMLString());
}

TEST_F(AccessibilityReplaceRangesTest, DeleteRange) {
  const ui::AXActionData action_data = SetSelectionTextAndCreateReplaceAction(
      R"HTML(<div contenteditable="true">Hello^, World|!</div>)HTML", {""});

  GetAXRootObject()->PerformAction(action_data);

  EXPECT_EQ(R"HTML(<div contenteditable="true">Hello!</div>)HTML",
            GetDocument().body()->GetInnerHTMLString());
}

TEST_F(AccessibilityReplaceRangesTest, InsertTextInMiddleOfNode) {
  const ui::AXActionData action_data = SetSelectionTextAndCreateReplaceAction(
      R"HTML(
        <div contenteditable="true">Hello^|, World!</div>
      )HTML",
      {"oooo"});

  GetAXRootObject()->PerformAction(action_data);

  EXPECT_EQ(
      R"HTML(
        <div contenteditable="true">Hellooooo, World!</div>
      )HTML",
      GetDocument().body()->GetInnerHTMLString());
}

TEST_F(AccessibilityReplaceRangesTest, InsertTextBeforeNode) {
  const ui::AXActionData action_data = SetSelectionTextAndCreateReplaceAction(
      R"HTML(
        <div contenteditable="true">Hello, ^|<b>World</b>!</div>
      )HTML",
      {"crazy "});

  GetAXRootObject()->PerformAction(action_data);

  EXPECT_EQ(
      R"HTML(
        <div contenteditable="true">Hello, crazy&nbsp;<b>World</b>!</div>
      )HTML",
      GetDocument().body()->GetInnerHTMLString());
}

TEST_F(AccessibilityReplaceRangesTest, InsertTextFirstPositionInNode) {
  const ui::AXActionData action_data = SetSelectionTextAndCreateReplaceAction(
      R"HTML(
        <div contenteditable="true">Hello, <b>^|World</b>!</div>
      )HTML",
      {"crazy "});

  GetAXRootObject()->PerformAction(action_data);

  // Insertions have upstream affinity and therefore the inserted text must be
  // placed before the <b>.
  EXPECT_EQ(
      R"HTML(
        <div contenteditable="true">Hello, crazy&nbsp;<b>World</b>!</div>
      )HTML",
      GetDocument().body()->GetInnerHTMLString());
}

TEST_F(AccessibilityReplaceRangesTest, InsertTextAfterNode) {
  const ui::AXActionData action_data = SetSelectionTextAndCreateReplaceAction(
      R"HTML(
        <div contenteditable="true"><b>Hello</b>^|, World!</div>
      )HTML",
      {"oooo"});

  GetAXRootObject()->PerformAction(action_data);

  // Insertions have upstream affinity and therefore the inserted text must be
  // contained in <b>.
  EXPECT_EQ(
      R"HTML(
        <div contenteditable="true"><b>Hellooooo</b>, World!</div>
      )HTML",
      GetDocument().body()->GetInnerHTMLString());
}

TEST_F(AccessibilityReplaceRangesTest, InsertTextLastPositionInNode) {
  const ui::AXActionData action_data = SetSelectionTextAndCreateReplaceAction(
      R"HTML(
        <div contenteditable="true"><b>Hello^|</b>, World!</div>
      )HTML",
      {"oooo"});

  GetAXRootObject()->PerformAction(action_data);

  EXPECT_EQ(
      R"HTML(
        <div contenteditable="true"><b>Hellooooo</b>, World!</div>
      )HTML",
      GetDocument().body()->GetInnerHTMLString());
}

TEST_F(AccessibilityReplaceRangesTest, SingleReplacementInContentEditable) {
  const ui::AXActionData action_data = SetSelectionTextAndCreateReplaceAction(
      R"HTML(<div contenteditable="true">^Hello|, World!</div>)HTML", {"Hey"});

  GetAXRootObject()->PerformAction(action_data);

  EXPECT_EQ(R"HTML(<div contenteditable="true">Hey, World!</div>)HTML",
            GetDocument().body()->GetInnerHTMLString());
}

TEST_F(AccessibilityReplaceRangesTest, MultipleReplacementsInContentEditable) {
  const ui::AXActionData action_data = SetSelectionTextAndCreateReplaceAction(
      R"HTML(<div contenteditable="true">^Hello|, ^World|!</div>)HTML",
      {"Hey", "Foo"});

  GetAXRootObject()->PerformAction(action_data);

  EXPECT_EQ(R"HTML(<div contenteditable="true">Hey, Foo!</div>)HTML",
            GetDocument().body()->GetInnerHTMLString());
}

TEST_F(AccessibilityReplaceRangesTest, SingleReplacementInTextArea) {
  const ui::AXActionData action_data = SetSelectionTextAndCreateReplaceAction(
      R"HTML(<textarea>^Hello|, World!</textarea>)HTML", {"Hey"});

  GetAXRootObject()->PerformAction(action_data);

  TextControlElement* textarea = To<TextControlElement>(
      GetDocument().QuerySelector(AtomicString("textarea")));
  EXPECT_EQ("Hey, World!", textarea->Value());
  // The HTML remains unchanged.
  EXPECT_EQ(R"HTML(<textarea>Hello, World!</textarea>)HTML",
            GetDocument().body()->GetInnerHTMLString());
}

TEST_F(AccessibilityReplaceRangesTest, MultipleReplacementsInTextArea) {
  const ui::AXActionData action_data = SetSelectionTextAndCreateReplaceAction(
      R"HTML(<textarea>^Hello|, ^World|!</textarea>)HTML", {"Hey", "Foo"});

  GetAXRootObject()->PerformAction(action_data);

  TextControlElement* textarea = To<TextControlElement>(
      GetDocument().QuerySelector(AtomicString("textarea")));
  EXPECT_EQ("Hey, Foo!", textarea->Value());
  // The HTML remains unchanged.
  EXPECT_EQ(R"HTML(<textarea>Hello, World!</textarea>)HTML",
            GetDocument().body()->GetInnerHTMLString());
}

TEST_F(AccessibilityReplaceRangesTest,
       MultipleReplacementsInTextAreaWithMultilineText) {
  const ui::AXActionData action_data = SetSelectionTextAndCreateReplaceAction(
      "<textarea>^Hello|,\n^World|!</textarea>", {"Hey", "FooBar"});

  GetAXRootObject()->PerformAction(action_data);

  TextControlElement* textarea = To<TextControlElement>(
      GetDocument().QuerySelector(AtomicString("textarea")));
  EXPECT_EQ("Hey,\nFooBar!", textarea->Value());
  // The HTML remains unchanged.
  EXPECT_EQ("<textarea>Hello,\nWorld!</textarea>",
            GetDocument().body()->GetInnerHTMLString());
}

TEST_F(AccessibilityReplaceRangesTest, SingleReplacementInInputField) {
  const ui::AXActionData action_data = SetSelectionTextAndCreateReplaceAction(
      R"HTML(<input value="^Hello|, World!">)HTML", {"Hey"});

  GetAXRootObject()->PerformAction(action_data);

  TextControlElement* input = To<TextControlElement>(
      GetDocument().QuerySelector(AtomicString("input")));
  EXPECT_EQ("Hey, World!", input->Value());
  // The HTML remains unchanged.
  EXPECT_EQ(R"HTML(<input value="Hello, World!">)HTML",
            GetDocument().body()->GetInnerHTMLString());
}

TEST_F(AccessibilityReplaceRangesTest, MultipleReplacementsInInputField) {
  const ui::AXActionData action_data = SetSelectionTextAndCreateReplaceAction(
      R"HTML(<input value="^Hello|, ^World|!">)HTML", {"Hey", "Foo"});

  GetAXRootObject()->PerformAction(action_data);

  TextControlElement* input = To<TextControlElement>(
      GetDocument().QuerySelector(AtomicString("input")));
  EXPECT_EQ("Hey, Foo!", input->Value());
  // The HTML remains unchanged.
  EXPECT_EQ(R"HTML(<input value="Hello, World!">)HTML",
            GetDocument().body()->GetInnerHTMLString());
}

TEST_F(AccessibilityReplaceRangesTest, MultipleReplacementsInMultipleElements) {
  const ui::AXActionData action_data = SetSelectionTextAndCreateReplaceAction(
      R"HTML(
        <div contenteditable="true">^Hello|, ^World|!</div>
        <div contenteditable="true">ab^c<b>d|e^f</b>g|hi</div>
        <input value="^Hello|, World!">
        <textarea>Hello, ^World|!</textarea>
      )HTML",
      {"Hey", "Foo", "CD", "FG", "Hi", "Bar"});

  GetAXRootObject()->PerformAction(action_data);

  TextControlElement* input = To<TextControlElement>(
      GetDocument().QuerySelector(AtomicString("input")));
  EXPECT_EQ("Hi, World!", input->Value());

  TextControlElement* textarea = To<TextControlElement>(
      GetDocument().QuerySelector(AtomicString("textarea")));
  EXPECT_EQ("Hello, Bar!", textarea->Value());

  EXPECT_EQ(
      R"HTML(
        <div contenteditable="true">Hey, Foo!</div>
        <div contenteditable="true">abCD<b>eFG</b>hi</div>
        <input value="Hello, World!">
        <textarea>Hello, World!</textarea>
      )HTML",
      GetDocument().body()->GetInnerHTMLString());
}

TEST_F(AccessibilityReplaceRangesTest, ReplacementRangeMatchesNode) {
  const ui::AXActionData action_data = SetSelectionTextAndCreateReplaceAction(
      R"HTML(<div contenteditable="true">Hello, ^<b>World</b>|!</div>)HTML",
      {"Foo"});

  GetAXRootObject()->PerformAction(action_data);

  // Replacement start position has downstream affinity and the end position
  // has upstream affinity therefore, the replaced text is placed inside <b>.
  EXPECT_EQ(R"HTML(<div contenteditable="true">Hello, <b>Foo</b>!</div>)HTML",
            GetDocument().body()->GetInnerHTMLString());
}

TEST_F(AccessibilityReplaceRangesTest, ReplacementInShadowDOM) {
  const ui::AXActionData action_data = SetSelectionTextAndCreateReplaceAction(
      R"HTML(
        <div>
          <template shadowrootmode="open">
            <slot name="slot"></slot>
          </template>
          <div slot="slot" contenteditable="true">Hello, ^<b>World</b>|!</div>
        </div>
      )HTML",
      {"Foo"});

  GetAXRootObject()->PerformAction(action_data);

  EXPECT_EQ(
      R"HTML(
        <div>
          <template shadowrootmode="open">
            <slot name="slot"></slot>
          </template>
          <div slot="slot" contenteditable="true">Hello, <b>Foo</b>!</div>
        </div>
      )HTML",
      GetDocument().body()->GetInnerHTMLString());
}

TEST_F(AccessibilityReplaceRangesTest, MultipleReplacementsInShadowDOM) {
  const ui::AXActionData action_data = SetSelectionTextAndCreateReplaceAction(
      R"HTML(
        <div>
          <template shadowrootmode="open">
            <slot name="slot1"></slot>
            <slot name="slot2"></slot>
          </template>
          <div slot="slot2" contenteditable="true">^Hello|, <b>World</b>!</div>
          <div slot="slot1" contenteditable="true">Hello, ^<b>World</b>|!</div>
        </div>
      )HTML",
      {"Hey", "Foo"});

  GetAXRootObject()->PerformAction(action_data);

  EXPECT_EQ(
      R"HTML(
        <div>
          <template shadowrootmode="open">
            <slot name="slot1"></slot>
            <slot name="slot2"></slot>
          </template>
          <div slot="slot2" contenteditable="true">Hey, <b>World</b>!</div>
          <div slot="slot1" contenteditable="true">Hello, <b>Foo</b>!</div>
        </div>
      )HTML",
      GetDocument().body()->GetInnerHTMLString());
}

TEST_F(AccessibilityReplaceRangesTest, NonEditableTextRemainsUnchanged) {
  const ui::AXActionData action_data = SetSelectionTextAndCreateReplaceAction(
      R"HTML(<div>^Hello|, World!</div>)HTML", {"Hey"});

  GetAXRootObject()->PerformAction(action_data);

  EXPECT_EQ(R"HTML(<div>Hello, World!</div>)HTML",
            GetDocument().body()->GetInnerHTMLString());
}
TEST_F(AccessibilityTest, OrphanedRolesFallback) {
  SetBodyInnerHTML(R"HTML(
    <div id="container">
      <div id="orphaned_listitem" role="listitem">x</div>
      <p id="orphaned_listitem_p" role="listitem">x</p>
      <nav id="orphaned_option" role="option">x</nav>
    </div>
  )HTML");

  const AXObject* orphaned_listitem =
      GetAXObjectByElementId("orphaned_listitem");
  ASSERT_NE(nullptr, orphaned_listitem);
  EXPECT_EQ(ax::mojom::blink::Role::kGenericContainer,
            orphaned_listitem->RoleValue());

  const AXObject* orphaned_listitem_p =
      GetAXObjectByElementId("orphaned_listitem_p");
  ASSERT_NE(nullptr, orphaned_listitem_p);
  EXPECT_EQ(ax::mojom::blink::Role::kParagraph,
            orphaned_listitem_p->RoleValue());

  const AXObject* orphaned_option = GetAXObjectByElementId("orphaned_option");
  ASSERT_NE(nullptr, orphaned_option);
  EXPECT_EQ(ax::mojom::blink::Role::kNavigation, orphaned_option->RoleValue());
}

TEST_F(AccessibilityTest, RoleAllowedViaAriaOwns) {
  SetBodyInnerHTML(R"HTML(
    <div id="owner_list" role="list" aria-owns="owned_listitem"></div>
    <div id="owner_listbox" role="listbox" aria-owns="owned_option"></div>
    <div id="container">
      <div id="owned_listitem" role="listitem">x</div>
      <nav id="owned_option" role="option">x</nav>
    </div>
  )HTML");

  const AXObject* owned_listitem = GetAXObjectByElementId("owned_listitem");
  ASSERT_NE(nullptr, owned_listitem);
  EXPECT_EQ(ax::mojom::blink::Role::kListItem, owned_listitem->RoleValue());

  const AXObject* owned_option = GetAXObjectByElementId("owned_option");
  ASSERT_NE(nullptr, owned_option);
  EXPECT_EQ(ax::mojom::blink::Role::kListBoxOption, owned_option->RoleValue());
}

TEST_F(AccessibilityTest, RolePreservedWithInterveningPresentationalContainer) {
  SetBodyInnerHTML(R"HTML(
    <div id="owner_list" role="list">
      <div role="presentation">
        <div role="none">
          <div id="listitem" role="listitem">x</div>
        </div>
      </div>
    </div>
    <div id="owner_listbox" role="listbox">
      <div role="presentation">
        <div role="none">
          <div id="option" role="option">x</div>
        </div>
      </div>
    </div>
  )HTML");

  const AXObject* listitem = GetAXObjectByElementId("listitem");
  ASSERT_NE(nullptr, listitem);
  EXPECT_EQ(ax::mojom::blink::Role::kListItem, listitem->RoleValue());

  const AXObject* option = GetAXObjectByElementId("option");
  ASSERT_NE(nullptr, option);
  EXPECT_EQ(ax::mojom::blink::Role::kListBoxOption, option->RoleValue());
}

TEST_F(AccessibilityTest, MultipleRolesWithContext) {
  SetBodyInnerHTML(R"HTML(
    <div id="orphaned" role="option navigation">x</div>
    <div id="owner_listbox" role="listbox" aria-owns="owned"></div>
    <div id="container">
      <div id="owned" role="option navigation">x</div>
    </div>
  )HTML");

  const AXObject* orphaned = GetAXObjectByElementId("orphaned");
  ASSERT_NE(nullptr, orphaned);
  // The option role is orphaned, so it should fall back to navigation.
  EXPECT_EQ(ax::mojom::blink::Role::kNavigation, orphaned->RoleValue());

  const AXObject* owned = GetAXObjectByElementId("owned");
  ASSERT_NE(nullptr, owned);
  // The option role is owned by a listbox, so it should be preserved.
  EXPECT_EQ(ax::mojom::blink::Role::kListBoxOption, owned->RoleValue());
}

TEST_F(AccessibilityTest, PopulateAXRelativeBoundsSanitizesNonFiniteValues) {
  // Set up an element with extreme CSS that produces Infinity in transforms.
  SetBodyInnerHTML(R"HTML(
    <div id="target" style="transform: scale(calc(1/0))">
      Extreme Transform
    </div>
  )HTML");

  AXObject* target = GetAXObjectByElementId("target");
  ASSERT_NE(nullptr, target);

  ui::AXRelativeBounds bounds;
  bool clips_children = false;
  target->PopulateAXRelativeBounds(bounds, &clips_children);

  // Verify that the transform is sanitized to identity (represented as null).
  EXPECT_FALSE(bounds.transform);

  // Set up an element with a negative infinity scale, which could produce
  // negative width/height if not sanitized.
  SetBodyInnerHTML(R"HTML(
    <div id="target2" style="transform: scale(calc(log(0)))">
      Negative Infinity Transform
    </div>
  )HTML");

  AXObject* target2 = GetAXObjectByElementId("target2");
  ASSERT_NE(nullptr, target2);

  target2->PopulateAXRelativeBounds(bounds, &clips_children);

  EXPECT_TRUE(std::isfinite(bounds.bounds.x()));
  EXPECT_TRUE(std::isfinite(bounds.bounds.y()));
  EXPECT_TRUE(std::isfinite(bounds.bounds.width()));
  EXPECT_TRUE(std::isfinite(bounds.bounds.height()));
  EXPECT_GE(bounds.bounds.width(), 0.0f);
  EXPECT_GE(bounds.bounds.height(), 0.0f);

  // null means identity
  EXPECT_FALSE(bounds.transform);
}

TEST_F(AccessibilityTest, UnslottedIsInCanvasSubtreeWithoutCanvasTransform) {
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <div id="slotHost">
      <template shadowrootmode="open">
        <canvas content=drawable>
          <slot name="slot">
            <button id="unslotted">fallback</button>
          </slot>
        </canvas>
      </template>
      <div id="slotted" slot="slot"></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* unslotted = GetElementById("slotHost")
                        ->GetShadowRoot()
                        ->getElementById(AtomicString("unslotted"));
  AXObject* ax_unslotted =
      MakeGarbageCollected<AXNodeObject>(unslotted, GetAXObjectCache());
  EXPECT_FALSE(ax_unslotted->IsInCanvasSubtreeWithoutCanvasTransform());
  ax_unslotted->Detach();

  auto* slotted = GetElementById("slotted");
  AXObject* ax_slotted =
      MakeGarbageCollected<AXNodeObject>(slotted, GetAXObjectCache());
  EXPECT_TRUE(ax_slotted->IsInCanvasSubtreeWithoutCanvasTransform());
  ax_slotted->Detach();
}

TEST_F(AccessibilityTest, NestedDrawableWithoutCanvasTransform) {
  ScopedCanvasDrawElementForTest canvas_draw_element_enabled(true);
  SetBodyInnerHTML(R"HTML(
    <canvas content=drawable>
      <div id="outer" drawable>
        <div id="inner" drawable>inner</div>
      </div>
    </canvas>
  )HTML");
  GetElementById("outer")->SetCanvasTransform(gfx::Transform());
  UpdateAllLifecyclePhasesForTest();

  const AXObject* outer = GetAXObjectByElementId("outer");
  const AXObject* inner = GetAXObjectByElementId("inner");
  ASSERT_TRUE(outer);
  ASSERT_TRUE(inner);
  EXPECT_FALSE(outer->IsInCanvasSubtreeWithoutCanvasTransform());
  EXPECT_TRUE(inner->IsInCanvasSubtreeWithoutCanvasTransform());
}

TEST_F(AccessibilityTest, NestedCanvasIsInCanvasSubtreeWithoutCanvasTransform) {
  ScopedCanvasDrawElementForTest canvas_draw_element_enabled(true);
  SetBodyInnerHTML(R"HTML(
    <canvas content=drawable>
      <canvas id="inner" drawable content=drawable>
        <div id="child">child</div>
      </canvas>
    </canvas>
  )HTML");
  GetElementById("inner")->SetCanvasTransform(gfx::Transform());
  UpdateAllLifecyclePhasesForTest();

  const AXObject* inner = GetAXObjectByElementId("inner");
  const AXObject* child = GetAXObjectByElementId("child");
  ASSERT_TRUE(inner);
  ASSERT_TRUE(child);
  EXPECT_FALSE(inner->IsInCanvasSubtreeWithoutCanvasTransform());
  EXPECT_TRUE(child->IsInCanvasSubtreeWithoutCanvasTransform());
}

TEST_F(AccessibilityTest, TopLayerInCanvasSubtreeHasRelativeBounds) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  SetBodyInnerHTML(R"HTML(
    <canvas content=drawable width="200" height="200">
      <div id="popover_drawable" drawable popover="manual"
           style="display: block; width: 60px; height: 40px;">
        <div id="popover_child" style="width: 30px; height: 20px;"></div>
      </div>
      <div id="popover_host" popover="manual"
           style="display: block; width: 60px; height: 40px;">
        <div id="nested_drawable" drawable style="width: 40px; height: 30px;">
          <div id="nested_drawable_child" style="width: 20px; height: 10px;"></div>
        </div>
      </div>
    </canvas>
    <canvas id="top_canvas" content=drawable popover="manual" width="200" height="200">
      <div id="top_canvas_child" style="width: 30px; height: 20px;"></div>
    </canvas>
  )HTML");

  auto* popover = To<HTMLElement>(GetElementById("popover_drawable"));
  auto* popover_child = GetElementById("popover_child");
  auto* popover_host = To<HTMLElement>(GetElementById("popover_host"));
  auto* top_canvas = To<HTMLElement>(GetElementById("top_canvas"));
  auto* top_canvas_child = GetElementById("top_canvas_child");
  popover->SetCanvasTransform(gfx::Transform::MakeTranslation(10, 20));
  UpdateAllLifecyclePhasesForTest();

  AXObject* ax_popover = GetAXObjectByElementId("popover_drawable");
  AXObject* ax_popover_child = GetAXObjectByElementId("popover_child");
  ASSERT_TRUE(ax_popover);
  ASSERT_TRUE(ax_popover_child);

  // While closed with a canvas transform, the drawable and its child have
  // canvas transforms so they are not hidden.
  EXPECT_FALSE(ax_popover->IsInCanvasSubtreeWithoutCanvasTransform());
  EXPECT_FALSE(ax_popover_child->IsInCanvasSubtreeWithoutCanvasTransform());

  // While open in the top layer, GetUsedCanvasTransform() is null, but they
  // escaped the canvas into the top layer so they must still report bounds.
  popover->showPopover(ASSERT_NO_EXCEPTION);
  popover_host->showPopover(ASSERT_NO_EXCEPTION);
  top_canvas->showPopover(ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();

  ax_popover = GetAXObjectByElementId("popover_drawable");
  ax_popover_child = GetAXObjectByElementId("popover_child");
  ASSERT_TRUE(ax_popover);
  ASSERT_TRUE(ax_popover_child);

  EXPECT_FALSE(popover->GetUsedCanvasTransform());
  EXPECT_FALSE(ax_popover->IsInCanvasSubtreeWithoutCanvasTransform());
  EXPECT_FALSE(ax_popover_child->IsInCanvasSubtreeWithoutCanvasTransform());

  AXObject* container = nullptr;
  gfx::RectF bounds;
  gfx::Transform unused_transform;
  ax_popover->GetRelativeBounds(&container, bounds, unused_transform);
  EXPECT_TRUE(container);
  EXPECT_FALSE(bounds.IsEmpty());

  // A [drawable] descendant (without a canvas transform) inside an open
  // top-layer ancestor also escaped the canvas and must report bounds.
  AXObject* ax_nested_drawable = GetAXObjectByElementId("nested_drawable");
  AXObject* ax_nested_drawable_child =
      GetAXObjectByElementId("nested_drawable_child");
  ASSERT_TRUE(ax_nested_drawable);
  ASSERT_TRUE(ax_nested_drawable_child);
  EXPECT_FALSE(ax_nested_drawable->IsInCanvasSubtreeWithoutCanvasTransform());
  EXPECT_FALSE(
      ax_nested_drawable_child->IsInCanvasSubtreeWithoutCanvasTransform());
  container = nullptr;
  bounds = gfx::RectF();
  ax_nested_drawable->GetRelativeBounds(&container, bounds, unused_transform);
  EXPECT_TRUE(container);
  EXPECT_FALSE(bounds.IsEmpty());

  // A child of a top-layer <canvas> without a canvas transform is still inside
  // that canvas and should report empty bounds.
  AXObject* ax_top_canvas_child = GetAXObjectByElementId("top_canvas_child");
  ASSERT_TRUE(ax_top_canvas_child);
  EXPECT_TRUE(ax_top_canvas_child->IsInCanvasSubtreeWithoutCanvasTransform());
  EXPECT_TRUE(popover_child->GetLayoutObject());
  EXPECT_TRUE(top_canvas_child->GetLayoutObject());
}

TEST_F(AccessibilityTest, NestedCanvasTextAndTransformInCanvasSubtree) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  SetBodyInnerHTML(R"HTML(
    <canvas id="outer" content=drawable width="200" height="200">
      <canvas id="inner_popover" content=drawable popover="manual" width="100" height="100">hello</canvas>
      <canvas id="inner_drawn" drawable content=drawable width="100" height="100">
        <div id="undrawn_child" style="width: 20px; height: 20px;"></div>
      </canvas>
    </canvas>
  )HTML");

  auto* inner_popover = To<HTMLElement>(GetElementById("inner_popover"));
  auto* inner_drawn = To<HTMLElement>(GetElementById("inner_drawn"));
  inner_drawn->SetCanvasTransform(gfx::Transform::MakeTranslation(10, 20));
  inner_popover->showPopover(ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();

  // The nested <canvas popover> itself escaped `outer` into the top layer.
  AXObject* ax_inner_popover = GetAXObjectByElementId("inner_popover");
  ASSERT_TRUE(ax_inner_popover);
  EXPECT_FALSE(ax_inner_popover->IsInCanvasSubtreeWithoutCanvasTransform());

  // A direct Text child of a top-layer <canvas content=drawable> is still
  // inside that canvas and has no canvas transform.
  Node* text_node = inner_popover->firstChild();
  ASSERT_TRUE(text_node);
  AXObject* ax_text =
      MakeGarbageCollected<AXNodeObject>(text_node, GetAXObjectCache());
  EXPECT_TRUE(ax_text->IsInCanvasSubtreeWithoutCanvasTransform());
  ax_text->Detach();

  // `inner_drawn` has a canvas transform in `outer`, so `inner_drawn` itself
  // is not hidden, but its undrawn child has no transform in `inner_drawn`.
  AXObject* ax_inner_drawn = GetAXObjectByElementId("inner_drawn");
  AXObject* ax_undrawn_child = GetAXObjectByElementId("undrawn_child");
  ASSERT_TRUE(ax_inner_drawn);
  ASSERT_TRUE(ax_undrawn_child);
  EXPECT_FALSE(ax_inner_drawn->IsInCanvasSubtreeWithoutCanvasTransform());
  EXPECT_TRUE(ax_undrawn_child->IsInCanvasSubtreeWithoutCanvasTransform());
}

TEST_F(AccessibilityTest, DynamicScrollHeightUpdatesScrollMax) {
  SetBodyInnerHTML(R"HTML(
    <div id="container" style="overflow: scroll; width: 200px; height: 50px;">
      <div id="inner" style="height: 100px;">Content</div>
    </div>
  )HTML");

  AXObject* container = GetAXObjectByElementId("container");
  ASSERT_NE(nullptr, container);

  auto& cache = GetAXObjectCache();
  // Clear any initial serialization queue so we only capture incremental updates.
  std::vector<ui::AXTreeUpdate> initial_updates;
  std::vector<ui::AXEvent> events;
  bool had_end_of_test_event = false;
  bool had_load_complete_messages = false;
  if (cache.HasObjectsPendingSerialization()) {
    ScopedFreezeAXCache freeze(cache);
    cache.GetUpdatesAndEventsForSerialization(
        initial_updates, events, had_end_of_test_event,
        had_load_complete_messages);
  }

  // Dynamically expand inner content height.
  GetElementById("inner")->setAttribute(html_names::kStyleAttr,
                                        AtomicString("height: 1000px;"));
  UpdateAllLifecyclePhasesForTest();

  // Verify that the container was marked dirty and queued for serialization.
  ASSERT_TRUE(cache.HasObjectsPendingSerialization());

  std::vector<ui::AXTreeUpdate> updates;
  events.clear();
  {
    ScopedFreezeAXCache freeze(cache);
    cache.GetUpdatesAndEventsForSerialization(
        updates, events, had_end_of_test_event, had_load_complete_messages);
  }

  // Find container node data in the incremental updates.
  bool found_container_update = false;
  for (const auto& update : updates) {
    for (const auto& node : update.nodes) {
      if (node.id == container->AXObjectID()) {
        found_container_update = true;
        EXPECT_EQ(
            node.GetIntAttribute(ax::mojom::blink::IntAttribute::kScrollYMax),
            950);
      }
    }
  }
  EXPECT_TRUE(found_container_update);
}

TEST_F(AccessibilityTest, AriaActionsNameFromContentRespectsFeature) {
  for (bool is_enabled : {false, true}) {
    SCOPED_TRACE(is_enabled);
    ScopedAriaActionsForTest aria_actions(is_enabled);
    SetBodyInnerHTML(R"HTML(
      <div id="direct" role="menuitem" aria-actions="direct-edit">
        Run <button id="direct-edit">Edit</button>
      </div>
      <div id="wrapped" role="menuitem" aria-actions="wrapped-edit">
        Run <span><button id="wrapped-edit">Edit</button></span>
      </div>
    )HTML");

    for (const char* id : {"direct", "wrapped"}) {
      const AXObject* host = GetAXObjectByElementId(id);
      ASSERT_NE(nullptr, host);
      const String expected_name = is_enabled ? "Run" : "Run Edit";
      EXPECT_EQ(expected_name, host->ComputedName().StripWhiteSpace());
    }
  }
}

TEST_F(AccessibilityTest, AriaActionsTooltipNameSourcesKeepNamingRoot) {
  ScopedAriaActionsForTest aria_actions(true);
  GetDocument().GetSettings()->SetScriptEnabled(true);
  SetBodyInnerHTML(R"HTML(
    <button id="button" interestfor="hint" aria-actions="edit"></button>
    <input id="image" type="image" popovertarget="hint" aria-actions="edit">
    <div id="hint" popover="hint">
      Run <img id="edit" alt="Edit" tabindex="0" onclick="void 0"
               onkeydown="if (event.key === 'Enter') this.click()">
    </div>
  )HTML");
  To<HTMLElement>(GetElementById("hint"))->showPopover(ASSERT_NO_EXCEPTION);
  GetAXObjectCache().UpdateAXForAllDocuments();

  const AXObject* hint = GetAXObjectByElementId("hint");
  ASSERT_NE(nullptr, hint);
  ASSERT_TRUE(hint->IsPlainContent());
  const AXObject* action = GetAXObjectByElementId("edit");
  ASSERT_NE(nullptr, action);
  ASSERT_TRUE(action->IsClickable());
  ASSERT_TRUE(action->CanSetFocusAttribute());

  for (const char* id : {"button", "image"}) {
    SCOPED_TRACE(id);
    const AXObject* host = GetAXObjectByElementId(id);
    ASSERT_NE(nullptr, host);
    ax::mojom::blink::NameFrom name_from;
    AXObject::NameSources name_sources;
    host->GetName(name_from, nullptr, &name_sources);
    const auto expected_source =
        host->IsInputImage() ? ax::mojom::blink::NameFrom::kPopoverTarget
                             : ax::mojom::blink::NameFrom::kInterestFor;
    EXPECT_EQ(expected_source, name_from);
    const NameSource* hint_source = nullptr;
    for (const NameSource& source : name_sources) {
      if (source.type == expected_source && !source.superseded) {
        hint_source = &source;
        break;
      }
    }
    ASSERT_NE(nullptr, hint_source);
    EXPECT_EQ("Run", hint_source->text.StripWhiteSpace());
    ASSERT_EQ(1u, hint_source->related_objects.size());
    EXPECT_EQ(hint, hint_source->related_objects[0]->object.Get());
    EXPECT_EQ("Run", hint_source->related_objects[0]->text.StripWhiteSpace());

    ui::AXNodeData node_data;
    {
      ScopedFreezeAXCache freeze(GetAXObjectCache());
      host->Serialize(&node_data, ui::kAXModeComplete);
    }
    EXPECT_EQ(std::vector<int32_t>{action->AXObjectID()},
              node_data.GetIntListAttribute(
                  ax::mojom::blink::IntListAttribute::kActionsIds));
  }
}

TEST_F(AccessibilityTest, AriaActionsProhibitedNameRepairKeepsNamingRoot) {
  ScopedAriaActionsForTest enable_aria_actions(true);
  ScopedAccessibilityProhibitedNamesForTest enable_prohibited_names(true);
  SetBodyInnerHTML(R"HTML(
    <p id="paragraph" aria-labelledby="label">Body</p>
    <div id="label" role="group" aria-actions="edit">
      <button id="edit">Edit</button>
    </div>
  )HTML");

  const AXObject* paragraph = GetAXObjectByElementId("paragraph");
  ASSERT_NE(nullptr, paragraph);
  ui::AXNodeData node_data;
  {
    ScopedFreezeAXCache freeze(GetAXObjectCache());
    paragraph->Serialize(&node_data, ui::kAXModeComplete);
  }
  EXPECT_EQ(ax::mojom::blink::NameFrom::kProhibited, node_data.GetNameFrom());
  EXPECT_EQ(ax::mojom::blink::DescriptionFrom::kProhibitedNameRepair,
            node_data.GetDescriptionFrom());
  EXPECT_EQ("Edit", node_data.GetStringAttribute(
                        ax::mojom::blink::StringAttribute::kDescription));
}

TEST_F(AccessibilityTest, TermNameFromContentsAllowedInWebUI) {
  ax_context_.reset();
  GetDocument().SetURL(KURL("chrome://test/"));
  ax_context_ =
      std::make_unique<AXContext>(GetDocument(), ui::kAXModeDefaultForTests);
  SetBodyInnerHTML(R"HTML(
    <dl>
      <dt id="term">Status</dt>
      <dd>Active</dd>
    </dl>
  )HTML");

  const AXObject* term = GetAXObjectByElementId("term");
  ASSERT_NE(nullptr, term);
  ASSERT_EQ(ax::mojom::blink::Role::kTerm, term->RoleValue());

  ax::mojom::blink::NameFrom name_from;
  EXPECT_EQ("Status", term->GetName(name_from, nullptr, nullptr));
  EXPECT_EQ(ax::mojom::blink::NameFrom::kContents, name_from);

  ScopedAccessibilityProhibitedNamesForTest enable_prohibited_names(true);
  EXPECT_EQ("Status", term->GetName(name_from, nullptr, nullptr));
  EXPECT_EQ(ax::mojom::blink::NameFrom::kContents, name_from);
}

TEST_F(AccessibilityTest, TermAuthorNameStillProhibited) {
  ScopedAccessibilityProhibitedNamesForTest enable_prohibited_names(true);
  SetBodyInnerHTML(R"HTML(
    <dl>
      <dt id="term" aria-label="Custom label">Status</dt>
      <dd>Active</dd>
    </dl>
  )HTML");

  const AXObject* term = GetAXObjectByElementId("term");
  ASSERT_NE(nullptr, term);
  ASSERT_EQ(ax::mojom::blink::Role::kTerm, term->RoleValue());

  ui::AXNodeData node_data;
  {
    ScopedFreezeAXCache freeze(GetAXObjectCache());
    term->Serialize(&node_data, ui::kAXModeComplete);
  }
  EXPECT_EQ(ax::mojom::blink::NameFrom::kProhibited, node_data.GetNameFrom());
  EXPECT_EQ(ax::mojom::blink::DescriptionFrom::kProhibitedNameRepair,
            node_data.GetDescriptionFrom());
  EXPECT_EQ("Custom label",
            node_data.GetStringAttribute(
                ax::mojom::blink::StringAttribute::kDescription));
}

TEST_F(AccessibilityTest, AriaActionsDeduplicatesTargetIds) {
  ScopedAriaActionsForTest enable_aria_actions(true);
  SetBodyInnerHTML(R"HTML(
    <div role="group" id="main"
         aria-actions="target1 target1 target2 invalid invalid target1 target2"></div>
    <button id="target1">Target 1</button>
    <button id="target2">Target 2</button>
    <div id="invalid">Not a valid target</div>
  )HTML");

  AXObject* main = GetAXObjectByElementId("main");
  ASSERT_NE(nullptr, main);
  AXObject* target1 = GetAXObjectByElementId("target1");
  ASSERT_NE(nullptr, target1);
  AXObject* target2 = GetAXObjectByElementId("target2");
  ASSERT_NE(nullptr, target2);

  {
    ScopedFreezeAXCache freeze(GetAXObjectCache());
    ui::AXNodeData node_data;
    main->Serialize(&node_data, ui::kAXModeComplete);

    const std::vector<int32_t> expected_actions_ids = {target1->AXObjectID(),
                                                       target2->AXObjectID()};
    EXPECT_EQ(node_data.GetIntListAttribute(
                  ax::mojom::blink::IntListAttribute::kActionsIds),
              expected_actions_ids);
  }

  // Dynamically update `aria-actions` to reverse order and include duplicates.
  GetElementById("main")->setAttribute(
      html_names::kAriaActionsAttr,
      AtomicString("target2 target1 target2 invalid target2"));
  UpdateAllLifecyclePhasesForTest();

  {
    ScopedFreezeAXCache freeze(GetAXObjectCache());
    ui::AXNodeData node_data;
    main->Serialize(&node_data, ui::kAXModeComplete);

    const std::vector<int32_t> expected_reversed_actions_ids = {
        target2->AXObjectID(), target1->AXObjectID()};
    EXPECT_EQ(node_data.GetIntListAttribute(
                  ax::mojom::blink::IntListAttribute::kActionsIds),
              expected_reversed_actions_ids);
  }
}

TEST_F(AccessibilityTest, AriaActionsEmptyListAndMissingAttribute) {
  ScopedAriaActionsForTest enable_aria_actions(true);
  SetBodyInnerHTML(R"HTML(
    <div role="group" id="node_invalid_target" aria-actions="invalid"></div>
    <div role="group" id="node_nonexistent_target" aria-actions="nonexistent"></div>
    <div role="group" id="node_empty" aria-actions=""></div>
    <div role="group" id="node_no_attr"></div>
    <button id="valid_target">Valid Target</button>
    <div id="invalid">Not a valid target</div>
  )HTML");

  AXObject* node_invalid = GetAXObjectByElementId("node_invalid_target");
  ASSERT_NE(nullptr, node_invalid);
  AXObject* node_nonexistent =
      GetAXObjectByElementId("node_nonexistent_target");
  ASSERT_NE(nullptr, node_nonexistent);
  AXObject* node_empty = GetAXObjectByElementId("node_empty");
  ASSERT_NE(nullptr, node_empty);
  AXObject* node_no_attr = GetAXObjectByElementId("node_no_attr");
  ASSERT_NE(nullptr, node_no_attr);
  AXObject* valid_target = GetAXObjectByElementId("valid_target");
  ASSERT_NE(nullptr, valid_target);

  {
    ScopedFreezeAXCache freeze(GetAXObjectCache());

    // In Blink AXObject serialization, relation attributes (including
    // `kActionsIds`) are serialized via `AddIntListAttributeFromObjects`, which
    // omits the intlist attribute when the list of valid targets is empty.
    // Calling `GetIntListAttribute` returns an empty vector for all four cases
    // below. However, the presence of author-defined actions is reflected by
    // `ax::mojom::blink::State::kHasActions` per Core-AAM PR 1805.

    // 1. `aria-actions` references a target in DOM that fails author MUSTs.
    {
      ui::AXNodeData node_data;
      node_invalid->Serialize(&node_data, ui::kAXModeComplete);
      EXPECT_FALSE(node_data.HasIntListAttribute(
          ax::mojom::blink::IntListAttribute::kActionsIds));
      EXPECT_TRUE(node_data
                      .GetIntListAttribute(
                          ax::mojom::blink::IntListAttribute::kActionsIds)
                      .empty());
      EXPECT_TRUE(node_data.HasState(ax::mojom::blink::State::kHasActions));
    }

    // 2. `aria-actions` references an ID not found in the DOM.
    {
      ui::AXNodeData node_data;
      node_nonexistent->Serialize(&node_data, ui::kAXModeComplete);
      EXPECT_FALSE(node_data.HasIntListAttribute(
          ax::mojom::blink::IntListAttribute::kActionsIds));
      EXPECT_TRUE(node_data
                      .GetIntListAttribute(
                          ax::mojom::blink::IntListAttribute::kActionsIds)
                      .empty());
      EXPECT_TRUE(node_data.HasState(ax::mojom::blink::State::kHasActions));
    }

    // 3. `aria-actions=""` is empty.
    {
      ui::AXNodeData node_data;
      node_empty->Serialize(&node_data, ui::kAXModeComplete);
      EXPECT_FALSE(node_data.HasIntListAttribute(
          ax::mojom::blink::IntListAttribute::kActionsIds));
      EXPECT_TRUE(node_data
                      .GetIntListAttribute(
                          ax::mojom::blink::IntListAttribute::kActionsIds)
                      .empty());
      EXPECT_TRUE(node_data.HasState(ax::mojom::blink::State::kHasActions));
    }

    // 4. Node has no `aria-actions` attribute at all.
    {
      ui::AXNodeData node_data;
      node_no_attr->Serialize(&node_data, ui::kAXModeComplete);
      EXPECT_FALSE(node_data.HasIntListAttribute(
          ax::mojom::blink::IntListAttribute::kActionsIds));
      EXPECT_TRUE(node_data
                      .GetIntListAttribute(
                          ax::mojom::blink::IntListAttribute::kActionsIds)
                      .empty());
      EXPECT_FALSE(node_data.HasState(ax::mojom::blink::State::kHasActions));
    }
  }

  // Dynamically removing `aria-actions` should clear `kHasActions`.
  GetElementById("node_empty")->removeAttribute(html_names::kAriaActionsAttr);
  UpdateAllLifecyclePhasesForTest();

  {
    ScopedFreezeAXCache freeze(GetAXObjectCache());
    ui::AXNodeData node_data;
    node_empty->Serialize(&node_data, ui::kAXModeComplete);
    EXPECT_FALSE(node_data.HasIntListAttribute(
        ax::mojom::blink::IntListAttribute::kActionsIds));
    EXPECT_TRUE(node_data
                    .GetIntListAttribute(
                        ax::mojom::blink::IntListAttribute::kActionsIds)
                    .empty());
    EXPECT_FALSE(node_data.HasState(ax::mojom::blink::State::kHasActions));
  }

  // Dynamically setting `aria-actions` to empty should expose `kHasActions`.
  GetElementById("node_no_attr")
      ->setAttribute(html_names::kAriaActionsAttr, AtomicString(""));
  UpdateAllLifecyclePhasesForTest();

  {
    ScopedFreezeAXCache freeze(GetAXObjectCache());
    ui::AXNodeData node_data;
    node_no_attr->Serialize(&node_data, ui::kAXModeComplete);
    EXPECT_FALSE(node_data.HasIntListAttribute(
        ax::mojom::blink::IntListAttribute::kActionsIds));
    EXPECT_TRUE(node_data
                    .GetIntListAttribute(
                        ax::mojom::blink::IntListAttribute::kActionsIds)
                    .empty());
    EXPECT_TRUE(node_data.HasState(ax::mojom::blink::State::kHasActions));
  }

  // Dynamically setting `aria-actions` with a valid target should serialize
  // `kActionsIds`.
  GetElementById("node_no_attr")
      ->setAttribute(html_names::kAriaActionsAttr,
                     AtomicString("valid_target"));
  UpdateAllLifecyclePhasesForTest();

  {
    ScopedFreezeAXCache freeze(GetAXObjectCache());
    ui::AXNodeData node_data;
    node_no_attr->Serialize(&node_data, ui::kAXModeComplete);
    EXPECT_TRUE(node_data.HasIntListAttribute(
        ax::mojom::blink::IntListAttribute::kActionsIds));
    const std::vector<int32_t> expected_actions_ids = {
        valid_target->AXObjectID()};
    EXPECT_EQ(node_data.GetIntListAttribute(
                  ax::mojom::blink::IntListAttribute::kActionsIds),
              expected_actions_ids);
    EXPECT_TRUE(node_data.HasState(ax::mojom::blink::State::kHasActions));
  }
}

TEST_F(AccessibilityTest, InterestForRichHint) {
  SetBodyInnerHTML(R"HTML(
      <button id="richButton" interestfor="richPopover">Rich</button>
      <div>separator</div>
      <div id="richPopover" popover="manual"><a href="#">Link</a> text</div>
      <button id="plainButton" interestfor="plainPopover"></button>
      <div>separator</div>
      <div id="plainPopover" popover="manual">Plain text</div>
      )HTML");

  auto serialize = [&](const char* id) {
    ui::AXNodeData node_data;
    AXObject* ax_object = GetAXObjectByElementId(id);
    if (!ax_object) {
      ADD_FAILURE() << "No AXObject for " << id;
      return node_data;
    }
    ScopedFreezeAXCache freeze(GetAXObjectCache());
    ax_object->Serialize(&node_data, ui::kAXModeComplete);
    return node_data;
  };

  // While the rich hint is hidden, the invoker has the has-interest-for state
  // and is collapsed, but has no details relation.
  ui::AXNodeData rich_button = serialize("richButton");
  EXPECT_TRUE(rich_button.HasState(ax::mojom::blink::State::kHasInterestFor));
  EXPECT_TRUE(rich_button.HasState(ax::mojom::blink::State::kCollapsed));
  EXPECT_FALSE(rich_button.HasState(ax::mojom::blink::State::kExpanded));
  EXPECT_FALSE(rich_button.HasIntListAttribute(
      ax::mojom::blink::IntListAttribute::kDetailsIds));

  // A plain hint provides the name of the invoker, even while hidden, and none
  // of the rich hint mappings apply.
  ui::AXNodeData plain_button = serialize("plainButton");
  EXPECT_EQ("Plain text", plain_button.GetStringAttribute(
                              ax::mojom::blink::StringAttribute::kName));
  EXPECT_FALSE(plain_button.HasState(ax::mojom::blink::State::kHasInterestFor));
  EXPECT_FALSE(plain_button.HasState(ax::mojom::blink::State::kCollapsed));
  EXPECT_FALSE(plain_button.HasState(ax::mojom::blink::State::kExpanded));

  To<HTMLElement>(GetElementById("richPopover"))
      ->showPopover(ASSERT_NO_EXCEPTION);
  To<HTMLElement>(GetElementById("plainPopover"))
      ->showPopover(ASSERT_NO_EXCEPTION);
  GetAXObjectCache().UpdateAXForAllDocuments();

  // The open rich hint has a minimum role of tooltip, and its invoker is
  // expanded and has a details relation to it.
  const AXObject* rich_popover = GetAXObjectByElementId("richPopover");
  ASSERT_NE(nullptr, rich_popover);
  EXPECT_EQ(ax::mojom::blink::Role::kTooltip,
            rich_popover->ComputeFinalRoleForSerialization());
  rich_button = serialize("richButton");
  EXPECT_TRUE(rich_button.HasState(ax::mojom::blink::State::kHasInterestFor));
  EXPECT_TRUE(rich_button.HasState(ax::mojom::blink::State::kExpanded));
  EXPECT_FALSE(rich_button.HasState(ax::mojom::blink::State::kCollapsed));
  const std::vector<int32_t> rich_popover_ids = {
      static_cast<int32_t>(rich_popover->AXObjectID())};
  EXPECT_EQ(rich_popover_ids,
            rich_button.GetIntListAttribute(
                ax::mojom::blink::IntListAttribute::kDetailsIds));
  EXPECT_EQ(ax::mojom::blink::DetailsFrom::kInterestFor,
            rich_button.GetDetailsFrom());

  // The open plain hint keeps the minimum role of group.
  const AXObject* plain_popover = GetAXObjectByElementId("plainPopover");
  ASSERT_NE(nullptr, plain_popover);
  EXPECT_EQ(ax::mojom::blink::Role::kGroup,
            plain_popover->ComputeFinalRoleForSerialization());
  plain_button = serialize("plainButton");
  EXPECT_FALSE(plain_button.HasState(ax::mojom::blink::State::kHasInterestFor));
  EXPECT_FALSE(plain_button.HasState(ax::mojom::blink::State::kExpanded));
  EXPECT_FALSE(plain_button.HasIntListAttribute(
      ax::mojom::blink::IntListAttribute::kDetailsIds));
}

TEST_F(AccessibilityTest, InterestForRichHintRenderedButClosed) {
  SetBodyInnerHTML(R"HTML(
      <style>#popover { display: block; }</style>
      <button id="button" interestfor="popover">Button</button>
      <div>separator</div>
      <div id="popover" popover="manual"><a href="#">Link</a></div>
      )HTML");

  // The popover is rendered but not open. It has the minimum role of tooltip,
  // but, as with popovertarget and commandfor, its invoker is collapsed and has
  // no details relation.
  const AXObject* popover = GetAXObjectByElementId("popover");
  ASSERT_NE(nullptr, popover);
  EXPECT_EQ(ax::mojom::blink::Role::kTooltip,
            popover->ComputeFinalRoleForSerialization());

  AXObject* button = GetAXObjectByElementId("button");
  ASSERT_NE(nullptr, button);
  ui::AXNodeData node_data;
  {
    ScopedFreezeAXCache freeze(GetAXObjectCache());
    button->Serialize(&node_data, ui::kAXModeComplete);
  }
  EXPECT_TRUE(node_data.HasState(ax::mojom::blink::State::kHasInterestFor));
  EXPECT_TRUE(node_data.HasState(ax::mojom::blink::State::kCollapsed));
  EXPECT_FALSE(node_data.HasState(ax::mojom::blink::State::kExpanded));
  EXPECT_FALSE(node_data.HasIntListAttribute(
      ax::mojom::blink::IntListAttribute::kDetailsIds));
}

TEST_F(AccessibilityTest, InterestForRichHintDetailsExclusions) {
  SetBodyInnerHTML(R"HTML(
      <button id="nextButton" interestfor="nextPopover">Next</button>
      <div id="nextPopover" popover="manual"><a href="#">Link</a></div>
      <div id="outerPopover" popover="manual">
        <button id="innerButton" interestfor="outerPopover">Inner</button>
      </div>
      <button id="ariaDetailsButton" interestfor="ariaDetailsPopover"
              aria-details="otherDetails">Aria details</button>
      <div id="otherDetails">Other details</div>
      <div id="ariaDetailsPopover" popover="manual"><a href="#">Link</a></div>
      )HTML");
  for (const char* id : {"nextPopover", "outerPopover", "ariaDetailsPopover"}) {
    To<HTMLElement>(GetElementById(id))->showPopover(ASSERT_NO_EXCEPTION);
  }
  GetAXObjectCache().UpdateAXForAllDocuments();

  auto serialize = [&](const char* id) {
    ui::AXNodeData node_data;
    AXObject* ax_object = GetAXObjectByElementId(id);
    if (!ax_object) {
      ADD_FAILURE() << "No AXObject for " << id;
      return node_data;
    }
    ScopedFreezeAXCache freeze(GetAXObjectCache());
    ax_object->Serialize(&node_data, ui::kAXModeComplete);
    return node_data;
  };

  // The popover is the next element: there is no details relation, but the
  // other mappings apply.
  ui::AXNodeData next_button = serialize("nextButton");
  EXPECT_TRUE(next_button.HasState(ax::mojom::blink::State::kHasInterestFor));
  EXPECT_TRUE(next_button.HasState(ax::mojom::blink::State::kExpanded));
  EXPECT_FALSE(next_button.HasIntListAttribute(
      ax::mojom::blink::IntListAttribute::kDetailsIds));

  // The invoker is inside the popover: there is no details relation, and no
  // expanded state.
  ui::AXNodeData inner_button = serialize("innerButton");
  EXPECT_TRUE(inner_button.HasState(ax::mojom::blink::State::kHasInterestFor));
  EXPECT_FALSE(inner_button.HasState(ax::mojom::blink::State::kExpanded));
  EXPECT_FALSE(inner_button.HasState(ax::mojom::blink::State::kCollapsed));
  EXPECT_FALSE(inner_button.HasIntListAttribute(
      ax::mojom::blink::IntListAttribute::kDetailsIds));

  // An explicit aria-details is used instead of the details relation to the
  // popover.
  const AXObject* other_details = GetAXObjectByElementId("otherDetails");
  ASSERT_NE(nullptr, other_details);
  ui::AXNodeData aria_details_button = serialize("ariaDetailsButton");
  EXPECT_TRUE(
      aria_details_button.HasState(ax::mojom::blink::State::kHasInterestFor));
  EXPECT_TRUE(aria_details_button.HasState(ax::mojom::blink::State::kExpanded));
  const std::vector<int32_t> other_details_ids = {
      static_cast<int32_t>(other_details->AXObjectID())};
  EXPECT_EQ(other_details_ids,
            aria_details_button.GetIntListAttribute(
                ax::mojom::blink::IntListAttribute::kDetailsIds));
  EXPECT_EQ(ax::mojom::blink::DetailsFrom::kAriaDetails,
            aria_details_button.GetDetailsFrom());
}

TEST_F(AccessibilityTest, InterestForRichHintNotForImplicitMenuItem) {
  SetBodyInnerHTML(R"HTML(
      <menubar>
        <submenu>
          <menuitem id="menuitem">File</menuitem>
          <menulist id="menulist">
            <menuitem>Open</menuitem>
          </menulist>
        </submenu>
      </menubar>
      )HTML");
  auto* menulist = To<HTMLElement>(GetElementById("menulist"));
  // The menuitem is an implicit interest invoker for its submenu.
  ASSERT_EQ(menulist, GetElementById("menuitem")->InterestForElement());
  menulist->showPopover(ASSERT_NO_EXCEPTION);
  GetAXObjectCache().UpdateAXForAllDocuments();

  // The menuitem is exposed as an expanded menu item with a popup, and not as
  // a rich hint invoker.
  AXObject* menuitem = GetAXObjectByElementId("menuitem");
  ASSERT_NE(nullptr, menuitem);
  ui::AXNodeData node_data;
  {
    ScopedFreezeAXCache freeze(GetAXObjectCache());
    menuitem->Serialize(&node_data, ui::kAXModeComplete);
  }
  EXPECT_EQ(ax::mojom::blink::HasPopup::kMenu, node_data.GetHasPopup());
  EXPECT_TRUE(node_data.HasState(ax::mojom::blink::State::kExpanded));
  EXPECT_FALSE(node_data.HasState(ax::mojom::blink::State::kHasInterestFor));
}

TEST_F(AccessibilityTest, InterestForRichHintMinimumRole) {
  SetBodyInnerHTML(R"HTML(
      <button interestfor="noRole">A</button>
      <div id="noRole" popover="manual"><a href="#">Link</a></div>
      <button interestfor="explicitRole">B</button>
      <div id="explicitRole" role="dialog" popover="manual">
        <a href="#">Link</a>
      </div>
      <button interestfor="fieldsetPopover">C</button>
      <fieldset id="fieldsetPopover" popover="manual">
        <a href="#">Link</a>
      </fieldset>
      <div id="noInvoker" popover="manual"><a href="#">Link</a></div>
      )HTML");
  for (const char* id :
       {"noRole", "explicitRole", "fieldsetPopover", "noInvoker"}) {
    To<HTMLElement>(GetElementById(id))->showPopover(ASSERT_NO_EXCEPTION);
  }
  GetAXObjectCache().UpdateAXForAllDocuments();

  auto final_role = [&](const char* id) {
    const AXObject* ax_object = GetAXObjectByElementId(id);
    if (!ax_object) {
      ADD_FAILURE() << "No AXObject for " << id;
      return ax::mojom::blink::Role::kUnknown;
    }
    return ax_object->ComputeFinalRoleForSerialization();
  };

  // The minimum role only applies to a rich hint with no explicit or implicit
  // role.
  EXPECT_EQ(ax::mojom::blink::Role::kTooltip, final_role("noRole"));
  EXPECT_EQ(ax::mojom::blink::Role::kDialog, final_role("explicitRole"));
  EXPECT_EQ(ax::mojom::blink::Role::kGroup, final_role("fieldsetPopover"));
  EXPECT_EQ(ax::mojom::blink::Role::kGroup, final_role("noInvoker"));
}

TEST_F(AccessibilityTest, InterestForRichHintIncrementalUpdates) {
  SetBodyInnerHTML(R"HTML(
      <button id="button">Button</button>
      <div>separator</div>
      <div id="popover" popover="manual"><a href="#">Link</a></div>
      <div id="otherPopover" popover="manual"><a href="#">Link</a></div>
      )HTML");

  AXObjectCacheImpl& cache = GetAXObjectCache();
  cache.SetAXMode(ui::kAXModeComplete);
  std::vector<ui::AXTreeUpdate> updates;
  // Replaces `updates` with the objects marked dirty since the last call. If
  // `serialize_root` is true, the root is queued for serialization, so that a
  // serializer exists and later calls only serialize objects marked dirty.
  auto serialize_pending_updates = [&](bool serialize_root = false) {
    UpdateAllLifecyclePhasesForTest();
    cache.CommitAXUpdates(GetDocument(), /*force=*/true);
    if (serialize_root) {
      cache.AddDirtyObjectToSerializationQueue(cache.Root());
    }
    updates.clear();
    if (cache.HasObjectsPendingSerialization()) {
      std::vector<ui::AXEvent> events;
      bool had_end_of_test_event = false;
      bool had_load_complete_messages = false;
      ScopedFreezeAXCache freeze(cache);
      cache.GetUpdatesAndEventsForSerialization(
          updates, events, had_end_of_test_event, had_load_complete_messages);
    }
    cache.ClearObjectsPendingSerializationForTesting();
    cache.ResetLifecycleForTesting();
  };
  // Returns the data for the element with `id` in `updates`, or null if it was
  // not reserialized.
  auto find_update = [&](const char* id) -> const ui::AXNodeData* {
    const AXObject* ax_object = GetAXObjectByElementId(id);
    if (!ax_object) {
      ADD_FAILURE() << "No AXObject for " << id;
      return nullptr;
    }
    const ui::AXNodeData* result = nullptr;
    for (const ui::AXTreeUpdate& update : updates) {
      for (const ui::AXNodeData& node_data : update.nodes) {
        if (node_data.id == static_cast<int32_t>(ax_object->AXObjectID())) {
          result = &node_data;
        }
      }
    }
    return result;
  };

  serialize_pending_updates(/*serialize_root=*/true);

  // Adding interestfor reserializes the invoker, which now has a rich hint.
  GetElementById("button")->setAttribute(html_names::kInterestforAttr,
                                         AtomicString("popover"));
  serialize_pending_updates();
  const ui::AXNodeData* button = find_update("button");
  ASSERT_NE(nullptr, button);
  EXPECT_TRUE(button->HasState(ax::mojom::blink::State::kHasInterestFor));
  EXPECT_TRUE(button->HasState(ax::mojom::blink::State::kCollapsed));

  // Showing the rich hint reserializes the invoker and the popover.
  auto* popover = To<HTMLElement>(GetElementById("popover"));
  popover->showPopover(ASSERT_NO_EXCEPTION);
  serialize_pending_updates();
  button = find_update("button");
  ASSERT_NE(nullptr, button);
  EXPECT_TRUE(button->HasState(ax::mojom::blink::State::kExpanded));
  EXPECT_EQ(ax::mojom::blink::DetailsFrom::kInterestFor,
            button->GetDetailsFrom());
  const ui::AXNodeData* ax_popover = find_update("popover");
  ASSERT_NE(nullptr, ax_popover);
  EXPECT_EQ(ax::mojom::blink::Role::kTooltip, ax_popover->role);

  // Hiding the rich hint reserializes the invoker.
  popover->hidePopover(ASSERT_NO_EXCEPTION);
  serialize_pending_updates();
  button = find_update("button");
  ASSERT_NE(nullptr, button);
  EXPECT_TRUE(button->HasState(ax::mojom::blink::State::kCollapsed));
  EXPECT_FALSE(button->HasIntListAttribute(
      ax::mojom::blink::IntListAttribute::kDetailsIds));

  // Changing interestfor to another target reserializes the former target,
  // whose role reverts to the group minimum role of a popover.
  popover->showPopover(ASSERT_NO_EXCEPTION);
  auto* other_popover = To<HTMLElement>(GetElementById("otherPopover"));
  other_popover->showPopover(ASSERT_NO_EXCEPTION);
  serialize_pending_updates();
  GetElementById("button")->setAttribute(html_names::kInterestforAttr,
                                         AtomicString("otherPopover"));
  serialize_pending_updates();
  ax_popover = find_update("popover");
  ASSERT_NE(nullptr, ax_popover);
  EXPECT_EQ(ax::mojom::blink::Role::kGroup, ax_popover->role);
  const ui::AXNodeData* ax_other_popover = find_update("otherPopover");
  ASSERT_NE(nullptr, ax_other_popover);
  EXPECT_EQ(ax::mojom::blink::Role::kTooltip, ax_other_popover->role);

  // Removing interestfor reserializes the former target.
  GetElementById("button")->removeAttribute(html_names::kInterestforAttr);
  serialize_pending_updates();
  ax_other_popover = find_update("otherPopover");
  ASSERT_NE(nullptr, ax_other_popover);
  EXPECT_EQ(ax::mojom::blink::Role::kGroup, ax_other_popover->role);
}

TEST_F(AccessibilityTest, InterestForRichHintPrecedence) {
  SetBodyInnerHTML(R"HTML(
      <div id="richOpen" popover="manual">
        <a href="#">Rich open</a>
        <button id="insideRichInvoker" popovertarget="popOpen"
                interestfor="richOpen">Inside rich</button>
      </div>
      <div id="richClosed" popover="manual"><a href="#">Rich closed</a></div>
      <div id="plainTip" popover="hint">Plain tooltip</div>
      <div id="popOpen" popover="manual">Pop open</div>
      <div id="popClosed" popover="manual">Pop closed</div>

      <button id="popTargetOpenInterest" popovertarget="popClosed"
              interestfor="richOpen">A</button>
      <button id="popTargetClosedInterest" popovertarget="popOpen"
              interestfor="richClosed">B</button>
      <button id="cmdOpenInterest" commandfor="popClosed"
              command="toggle-popover" interestfor="richOpen">C</button>
      <button id="cmdClosedInterest" commandfor="popOpen"
              command="show-popover" interestfor="richClosed">D</button>
      <button id="popTargetPlainInterest" popovertarget="popOpen"
              interestfor="plainTip">P1</button>
      <button id="cmdPlainInterest" commandfor="popOpen"
              command="toggle-popover" interestfor="plainTip">P2</button>
      <div id="containerPop" popover="manual">
        <button id="insideContainerPop" popovertarget="containerPop"
                interestfor="richOpen">E</button>
      </div>
      <button id="explicitFalse" interestfor="richOpen"
              aria-expanded="false">F</button>
      <button id="explicitTrue" interestfor="richClosed"
              aria-expanded="true">G</button>
      <button id="explicitFalseWithPop" popovertarget="popOpen"
              interestfor="richOpen" aria-expanded="false">H</button>
      )HTML");

  for (const char* id : {"richOpen", "popOpen", "containerPop"}) {
    To<HTMLElement>(GetElementById(id))->showPopover(ASSERT_NO_EXCEPTION);
  }
  GetAXObjectCache().UpdateAXForAllDocuments();

  auto serialize = [&](const char* id) {
    ui::AXNodeData node_data;
    AXObject* ax_object = GetAXObjectByElementId(id);
    if (!ax_object) {
      ADD_FAILURE() << "No AXObject for " << id;
      return node_data;
    }
    ScopedFreezeAXCache freeze(GetAXObjectCache());
    ax_object->Serialize(&node_data, ui::kAXModeComplete);
    return node_data;
  };

  const AXObject* rich_open = GetAXObjectByElementId("richOpen");
  ASSERT_NE(nullptr, rich_open);
  const std::vector<int32_t> rich_open_ids = {
      static_cast<int32_t>(rich_open->AXObjectID())};

  // interestfor takes precedence over popovertarget and commandfor.
  for (const char* id :
       {"popTargetOpenInterest", "cmdOpenInterest", "insideContainerPop"}) {
    ui::AXNodeData data = serialize(id);
    EXPECT_TRUE(data.HasState(ax::mojom::blink::State::kHasInterestFor)) << id;
    EXPECT_TRUE(data.HasState(ax::mojom::blink::State::kExpanded)) << id;
    EXPECT_FALSE(data.HasState(ax::mojom::blink::State::kCollapsed)) << id;
    EXPECT_EQ(rich_open_ids,
              data.GetIntListAttribute(
                  ax::mojom::blink::IntListAttribute::kDetailsIds))
        << id;
    EXPECT_EQ(ax::mojom::blink::DetailsFrom::kInterestFor,
              data.GetDetailsFrom())
        << id;
  }

  // When the rich hint is closed, interestfor still takes precedence over an
  // open popovertarget/commandfor target (collapsed, no details relation).
  for (const char* id : {"popTargetClosedInterest", "cmdClosedInterest"}) {
    ui::AXNodeData data = serialize(id);
    EXPECT_TRUE(data.HasState(ax::mojom::blink::State::kHasInterestFor)) << id;
    EXPECT_TRUE(data.HasState(ax::mojom::blink::State::kCollapsed)) << id;
    EXPECT_FALSE(data.HasState(ax::mojom::blink::State::kExpanded)) << id;
    EXPECT_FALSE(data.HasIntListAttribute(
        ax::mojom::blink::IntListAttribute::kDetailsIds))
        << id;
  }

  // An interest invoker inside its own rich hint popover does not fall through
  // to popovertarget for expanded state or details.
  ui::AXNodeData inside_rich = serialize("insideRichInvoker");
  EXPECT_TRUE(inside_rich.HasState(ax::mojom::blink::State::kHasInterestFor));
  EXPECT_FALSE(inside_rich.HasState(ax::mojom::blink::State::kExpanded));
  EXPECT_FALSE(inside_rich.HasState(ax::mojom::blink::State::kCollapsed));
  EXPECT_FALSE(inside_rich.HasIntListAttribute(
      ax::mojom::blink::IntListAttribute::kDetailsIds));

  // Explicit aria-expanded takes precedence over interestfor.
  for (const char* id : {"explicitFalse", "explicitFalseWithPop"}) {
    ui::AXNodeData data = serialize(id);
    EXPECT_TRUE(data.HasState(ax::mojom::blink::State::kHasInterestFor)) << id;
    EXPECT_TRUE(data.HasState(ax::mojom::blink::State::kCollapsed)) << id;
    EXPECT_FALSE(data.HasState(ax::mojom::blink::State::kExpanded)) << id;
    EXPECT_EQ(rich_open_ids,
              data.GetIntListAttribute(
                  ax::mojom::blink::IntListAttribute::kDetailsIds))
        << id;
    EXPECT_EQ(ax::mojom::blink::DetailsFrom::kInterestFor,
              data.GetDetailsFrom())
        << id;
  }

  ui::AXNodeData explicit_true = serialize("explicitTrue");
  EXPECT_TRUE(explicit_true.HasState(ax::mojom::blink::State::kHasInterestFor));
  EXPECT_TRUE(explicit_true.HasState(ax::mojom::blink::State::kExpanded));
  EXPECT_FALSE(explicit_true.HasState(ax::mojom::blink::State::kCollapsed));
  EXPECT_FALSE(explicit_true.HasIntListAttribute(
      ax::mojom::blink::IntListAttribute::kDetailsIds));

  // A plain-content interestfor popover does not get implicit aria-expanded or
  // aria-details, so popovertarget and commandfor keep their expanded state
  // and details relation.
  const AXObject* pop_open = GetAXObjectByElementId("popOpen");
  ASSERT_NE(nullptr, pop_open);
  const std::vector<int32_t> pop_open_ids = {
      static_cast<int32_t>(pop_open->AXObjectID())};
  ui::AXNodeData pop_target_plain = serialize("popTargetPlainInterest");
  EXPECT_FALSE(
      pop_target_plain.HasState(ax::mojom::blink::State::kHasInterestFor));
  EXPECT_TRUE(pop_target_plain.HasState(ax::mojom::blink::State::kExpanded));
  EXPECT_EQ(pop_open_ids, pop_target_plain.GetIntListAttribute(
                              ax::mojom::blink::IntListAttribute::kDetailsIds));
  EXPECT_EQ(ax::mojom::blink::DetailsFrom::kPopoverTarget,
            pop_target_plain.GetDetailsFrom());

  ui::AXNodeData cmd_plain = serialize("cmdPlainInterest");
  EXPECT_FALSE(cmd_plain.HasState(ax::mojom::blink::State::kHasInterestFor));
  EXPECT_TRUE(cmd_plain.HasState(ax::mojom::blink::State::kExpanded));
  EXPECT_EQ(pop_open_ids, cmd_plain.GetIntListAttribute(
                              ax::mojom::blink::IntListAttribute::kDetailsIds));
  EXPECT_EQ(ax::mojom::blink::DetailsFrom::kCommandfor,
            cmd_plain.GetDetailsFrom());

  // HasRichHintTargetPopover() matches rich vs. plain interestfor targets.
  EXPECT_TRUE(GetAXObjectCache().HasRichHintTargetPopover(
      *GetElementById("popTargetOpenInterest")));
  EXPECT_TRUE(GetAXObjectCache().HasRichHintTargetPopover(
      *GetElementById("cmdClosedInterest")));
  EXPECT_FALSE(GetAXObjectCache().HasRichHintTargetPopover(
      *GetElementById("popTargetPlainInterest")));
  EXPECT_FALSE(GetAXObjectCache().HasRichHintTargetPopover(
      *GetElementById("cmdPlainInterest")));
}

TEST_F(AccessibilityTest, InterestForPlainHintRedundantDescription) {
  using ax::mojom::blink::DescriptionFrom;
  using ax::mojom::blink::IntListAttribute;
  using ax::mojom::blink::NameFrom;
  using ax::mojom::blink::StringAttribute;

  SetBodyInnerHTML(R"HTML(
      <button id="btnA" interestfor="tipA"></button>
      <div id="tipA" popover="hint">Alpha</div>

      <button id="btnB" aria-label="Bravo" interestfor="tipB"></button>
      <div id="tipB" popover="hint">Bravo</div>

      <button id="btnC" aria-labelledby="tipC" interestfor="tipC"></button>
      <div id="tipC" popover="hint">Charlie</div>

      <button id="btnC2" aria-labelledby="tipC2 extra" interestfor="tipC2"></button>
      <div id="tipC2" popover="hint">Charlie</div>
      <span id="extra">Two</span>

      <button id="btnD" interestfor="tipD">Delta</button>
      <div id="tipD" popover="hint">Delta</div>

      <button id="btnE" interestfor="tipE"></button>
      <div id="tipE" popover="hint" style="display:none">Echo</div>

      <button id="btnF" interestfor="tipF">Edit</button>
      <div id="tipF" popover="hint">Modify settings</div>
      )HTML");

  auto SerializeNode = [&](const char* id) {
    ui::AXNodeData node_data;
    AXObject* ax_object = GetAXObjectByElementId(id);
    CHECK(ax_object) << "No AXObject for " << id;
    ScopedFreezeAXCache freeze(GetAXObjectCache());
    ax_object->Serialize(&node_data, ui::kAXModeComplete);
    return node_data;
  };

  // Case A: Icon-only button with plain hint gets name from hint, no
  // description.
  ui::AXNodeData btn_a = SerializeNode("btnA");
  EXPECT_EQ("Alpha", btn_a.GetStringAttribute(StringAttribute::kName));
  EXPECT_EQ(NameFrom::kInterestFor, btn_a.GetNameFrom());
  EXPECT_FALSE(btn_a.HasStringAttribute(StringAttribute::kDescription));
  EXPECT_FALSE(btn_a.HasIntListAttribute(IntListAttribute::kDescribedbyIds));

  // Case B: Button with aria-label matching plain hint text gets no redundant
  // description.
  ui::AXNodeData btn_b = SerializeNode("btnB");
  EXPECT_EQ("Bravo", btn_b.GetStringAttribute(StringAttribute::kName));
  EXPECT_EQ(NameFrom::kAttribute, btn_b.GetNameFrom());
  EXPECT_FALSE(btn_b.HasStringAttribute(StringAttribute::kDescription));
  EXPECT_FALSE(btn_b.HasIntListAttribute(IntListAttribute::kDescribedbyIds));

  // Case C: Button with aria-labelledby referencing the plain hint gets no
  // redundant description (whether single or part of multiple IDs).
  ui::AXNodeData btn_c = SerializeNode("btnC");
  EXPECT_EQ("Charlie", btn_c.GetStringAttribute(StringAttribute::kName));
  EXPECT_EQ(NameFrom::kRelatedElement, btn_c.GetNameFrom());
  EXPECT_FALSE(btn_c.HasStringAttribute(StringAttribute::kDescription));
  EXPECT_FALSE(btn_c.HasIntListAttribute(IntListAttribute::kDescribedbyIds));

  ui::AXNodeData btn_c2 = SerializeNode("btnC2");
  EXPECT_EQ("Charlie Two", btn_c2.GetStringAttribute(StringAttribute::kName));
  EXPECT_EQ(NameFrom::kRelatedElement, btn_c2.GetNameFrom());
  EXPECT_FALSE(btn_c2.HasStringAttribute(StringAttribute::kDescription));
  EXPECT_FALSE(btn_c2.HasIntListAttribute(IntListAttribute::kDescribedbyIds));

  // Case D: Button whose visible text matches plain hint text gets no redundant
  // description.
  ui::AXNodeData btn_d = SerializeNode("btnD");
  EXPECT_EQ("Delta", btn_d.GetStringAttribute(StringAttribute::kName));
  EXPECT_EQ(NameFrom::kContents, btn_d.GetNameFrom());
  EXPECT_FALSE(btn_d.HasStringAttribute(StringAttribute::kDescription));
  EXPECT_FALSE(btn_d.HasIntListAttribute(IntListAttribute::kDescribedbyIds));

  // Case E: Icon-only button with display:none plain hint still gets name from
  // hint, no description.
  ui::AXNodeData btn_e = SerializeNode("btnE");
  EXPECT_EQ("Echo", btn_e.GetStringAttribute(StringAttribute::kName));
  EXPECT_EQ(NameFrom::kInterestFor, btn_e.GetNameFrom());
  EXPECT_FALSE(btn_e.HasStringAttribute(StringAttribute::kDescription));

  // Case F: Button with distinct name and plain hint text gets description from
  // hint.
  ui::AXNodeData btn_f = SerializeNode("btnF");
  EXPECT_EQ("Edit", btn_f.GetStringAttribute(StringAttribute::kName));
  EXPECT_EQ(NameFrom::kContents, btn_f.GetNameFrom());
  EXPECT_EQ("Modify settings",
            btn_f.GetStringAttribute(StringAttribute::kDescription));
  EXPECT_EQ(DescriptionFrom::kInterestFor, btn_f.GetDescriptionFrom());
  EXPECT_FALSE(btn_f.HasIntListAttribute(IntListAttribute::kDescribedbyIds));

  // Showing the popovers should still not produce redundant descriptions or
  // describedby relations for Cases B, C, and D, while Case F gets
  // `kDescribedbyIds` when open.
  for (const char* id : {"tipA", "tipB", "tipC", "tipC2", "tipD", "tipF"}) {
    To<HTMLElement>(GetElementById(id))->showPopover(ASSERT_NO_EXCEPTION);
  }
  GetAXObjectCache().UpdateAXForAllDocuments();

  btn_b = SerializeNode("btnB");
  EXPECT_FALSE(btn_b.HasStringAttribute(StringAttribute::kDescription));
  EXPECT_FALSE(btn_b.HasIntListAttribute(IntListAttribute::kDescribedbyIds));

  btn_c = SerializeNode("btnC");
  EXPECT_FALSE(btn_c.HasStringAttribute(StringAttribute::kDescription));
  EXPECT_FALSE(btn_c.HasIntListAttribute(IntListAttribute::kDescribedbyIds));

  btn_c2 = SerializeNode("btnC2");
  EXPECT_FALSE(btn_c2.HasStringAttribute(StringAttribute::kDescription));
  EXPECT_FALSE(btn_c2.HasIntListAttribute(IntListAttribute::kDescribedbyIds));

  btn_d = SerializeNode("btnD");
  EXPECT_FALSE(btn_d.HasStringAttribute(StringAttribute::kDescription));
  EXPECT_FALSE(btn_d.HasIntListAttribute(IntListAttribute::kDescribedbyIds));

  btn_f = SerializeNode("btnF");
  EXPECT_EQ("Modify settings",
            btn_f.GetStringAttribute(StringAttribute::kDescription));
  EXPECT_EQ(DescriptionFrom::kInterestFor, btn_f.GetDescriptionFrom());
  EXPECT_TRUE(btn_f.HasIntListAttribute(IntListAttribute::kDescribedbyIds));
}

TEST_F(AccessibilityTest, ClearChildrenDetachesIncludedAndUnincludedChildren) {
  SetBodyInnerHTML(R"HTML(
      <div id="parent" role="group">
        <span id="unincluded" role="none">
          <button id="grandchild">Grandchild</button>
        </span>
        <button id="included">Included</button>
      </div>
      )HTML");

  AXObject* parent = GetAXObjectByElementId("parent");
  ASSERT_NE(nullptr, parent);
  AXObject* unincluded = GetAXObjectByElementId("unincluded");
  ASSERT_NE(nullptr, unincluded);
  AXObject* included = GetAXObjectByElementId("included");
  ASSERT_NE(nullptr, included);

  ASSERT_TRUE(parent->IsIncludedInTree());
  ASSERT_FALSE(unincluded->IsIncludedInTree());
  ASSERT_TRUE(included->IsIncludedInTree());
  EXPECT_EQ(parent, unincluded->ParentObjectIfPresent());
  EXPECT_EQ(parent, included->ParentObjectIfPresent());

  // First `ClearChildren()` detaches both included and unincluded DOM children.
  parent->ClearChildren();
  EXPECT_EQ(nullptr, unincluded->ParentObjectIfPresent());
  EXPECT_EQ(nullptr, included->ParentObjectIfPresent());

  // Calling `ClearChildren()` again when no children are attached is a no-op.
  parent->ClearChildren();
  EXPECT_EQ(nullptr, unincluded->ParentObjectIfPresent());
  EXPECT_EQ(nullptr, included->ParentObjectIfPresent());

  // Re-adding children via `UpdateAXForAllDocuments()` re-attaches existing
  // child AXObjects via `SetParent()`, and a subsequent `ClearChildren()` must
  // again detach both included and unincluded DOM children.
  parent->ChildrenChangedWithCleanLayout();
  GetAXObjectCache().UpdateAXForAllDocuments();
  EXPECT_EQ(parent, unincluded->ParentObjectIfPresent());
  EXPECT_EQ(parent, included->ParentObjectIfPresent());

  parent->ClearChildren();
  EXPECT_EQ(nullptr, unincluded->ParentObjectIfPresent());
  EXPECT_EQ(nullptr, included->ParentObjectIfPresent());
}

TEST_F(AccessibilityTest, SetAncestorsHaveDirtyDescendantsAndDynamicInclusion) {
  SetBodyInnerHTML(R"HTML(
      <main id="main">
        <div id="ignored_included" role="none" lang="en">
          <span>
            <button id="leaf_1">One</button>
            <button id="leaf_2">Two</button>
          </span>
        </div>
        <div role="radiogroup" id="rg">
          <div role="radio" id="radio_1">Choice 1</div>
        </div>
      </main>)HTML");

  auto& cache = GetAXObjectCache();
  AXObject* root = cache.Root();
  ASSERT_NE(nullptr, root);
  AXObject* main = GetAXObjectByElementId("main");
  ASSERT_NE(nullptr, main);
  AXObject* ignored_included = cache.Get(GetElementById("ignored_included"));
  ASSERT_NE(nullptr, ignored_included);
  ASSERT_TRUE(ignored_included->IsIgnored());
  ASSERT_TRUE(ignored_included->IsIncludedInTree());

  Element* unincluded_element =
      GetDocument().QuerySelector(AtomicString("span"));
  ASSERT_NE(nullptr, unincluded_element);
  AXObject* unincluded = cache.Get(unincluded_element);
  ASSERT_NE(nullptr, unincluded);
  ASSERT_FALSE(unincluded->IsIncludedInTree());

  AXObject* leaf_1 = GetAXObjectByElementId("leaf_1");
  ASSERT_NE(nullptr, leaf_1);
  AXObject* leaf_2 = GetAXObjectByElementId("leaf_2");
  ASSERT_NE(nullptr, leaf_2);

  // 1. Dirtying a leaf propagates `HasDirtyDescendants()` through unincluded
  // ancestors to all included ancestors up to `Root()`.
  leaf_1->SetNeedsToUpdateChildren();
  EXPECT_FALSE(leaf_1->HasDirtyDescendants());
  EXPECT_FALSE(unincluded->HasDirtyDescendants());
  EXPECT_TRUE(ignored_included->HasDirtyDescendants());
  EXPECT_TRUE(main->HasDirtyDescendants());
  EXPECT_TRUE(root->HasDirtyDescendants());

  // Dirtying a sibling leaf stops at the already-dirty included ancestor while
  // preserving the upward invariant across the ancestor chain.
  leaf_2->SetNeedsToUpdateChildren();
  EXPECT_TRUE(ignored_included->HasDirtyDescendants());
  EXPECT_TRUE(main->HasDirtyDescendants());
  EXPECT_TRUE(root->HasDirtyDescendants());

  // 2. When an unincluded node dynamically becomes included in the tree while
  // its ignored-but-included parent has dirty descendants, it inherits
  // `HasDirtyDescendants()` during deferred update processing so
  // `FinalizeTree()` continues down to update `leaf_1` and `leaf_2`.
  unincluded_element->setAttribute(html_names::kAriaLabelAttr,
                                   AtomicString("label"));
  cache.UpdateAXForAllDocuments();
  EXPECT_TRUE(unincluded->IsIncludedInTree());
  EXPECT_FALSE(unincluded->HasDirtyDescendants());
  EXPECT_FALSE(leaf_1->NeedsToUpdateChildren());
  EXPECT_FALSE(leaf_2->NeedsToUpdateChildren());
  EXPECT_FALSE(ignored_included->HasDirtyDescendants());
  EXPECT_FALSE(main->HasDirtyDescendants());
  EXPECT_FALSE(root->HasDirtyDescendants());

  // 3. If an ancestor already has `NeedsToUpdateChildren()` set before
  // `MarkDocumentDirty()`, `MarkDocumentDirtyWithCleanLayout()` still sets
  // `HasDirtyDescendants()` on that ancestor so subsequent dirty-descendant
  // propagation on deeper nodes does not leave a gap in the ancestor chain.
  main->SetNeedsToUpdateChildren();
  ASSERT_TRUE(main->NeedsToUpdateChildren());
  ASSERT_FALSE(main->HasDirtyDescendants());

  cache.MarkDocumentDirty();
  cache.UpdateAXForAllDocuments();

  EXPECT_FALSE(main->NeedsToUpdateChildren());
  EXPECT_FALSE(main->HasDirtyDescendants());
  EXPECT_FALSE(root->HasDirtyDescendants());

  // 4. When a sibling under `main` is dirtied (marking `main` dirty while
  // leaving `ignored_included` clean), an unincluded node becoming included
  // under `ignored_included` must not copy `HasDirtyDescendants()` from `main`
  // while leaving `ignored_included` clean; otherwise dirtying a descendant
  // under that node would stop early and skip `ignored_included`.
  unincluded_element->removeAttribute(html_names::kAriaLabelAttr);
  cache.UpdateAXForAllDocuments();
  unincluded = cache.Get(unincluded_element);
  ASSERT_NE(nullptr, unincluded);
  ASSERT_FALSE(unincluded->IsIncludedInTree());
  ASSERT_FALSE(ignored_included->HasDirtyDescendants());
  ASSERT_FALSE(main->HasDirtyDescendants());

  GetElementById("rg")->setAttribute(html_names::kAriaLabelAttr,
                                     AtomicString("Updated sibling"));
  unincluded_element->setAttribute(html_names::kIdAttr,
                                   AtomicString("wrapper"));
  GetElementById("leaf_1")->setAttribute(html_names::kAriaLabelAttr,
                                         AtomicString("Updated descendant"));
  cache.UpdateAXForAllDocuments();

  unincluded = cache.Get(unincluded_element);
  ASSERT_NE(nullptr, unincluded);
  EXPECT_TRUE(unincluded->IsIncludedInTree());
  EXPECT_FALSE(unincluded->HasDirtyDescendants());
  EXPECT_FALSE(ignored_included->HasDirtyDescendants());
  EXPECT_FALSE(main->HasDirtyDescendants());
  EXPECT_FALSE(root->HasDirtyDescendants());
}

TEST_F(AccessibilityTest, FilterableSelectControlsAndRole) {
  ScopedFilterableSelectForTest filterable_select_enabled(true);
  SetBodyInnerHTML(R"HTML(
    <input id="input1" filter="select1">
    <select id="select1" size="4">
      <option>one</option>
      <option>two</option>
    </select>

    <select id="select2" style="appearance: base-select">
      <input id="input2">
      <option>one</option>
      <option>two</option>
    </select>

    <select id="select3" size="4">
      <input id="input3">
      <option>one</option>
      <option>two</option>
    </select>

    <input type="checkbox" id="checkbox" filter="select1">
  )HTML");

  AXObjectCacheImpl& cache = GetAXObjectCache();
  cache.UpdateAXForAllDocuments();

  // 1. External <input filter="select1"> targeting <select id="select1"
  // size="4">.
  AXObject* ax_input1 = GetAXObjectByElementId("input1");
  AXObject* ax_select1 = GetAXObjectByElementId("select1");
  ASSERT_NE(nullptr, ax_input1);
  ASSERT_NE(nullptr, ax_select1);
  EXPECT_EQ(ax::mojom::blink::Role::kTextField, ax_input1->RoleValue());
  EXPECT_EQ(ax::mojom::blink::Role::kListBox, ax_select1->RoleValue());

  // 2. Nested <input> inside dropdown <select id="select2">.
  auto* select2 = To<HTMLSelectElement>(GetElementById("select2"));
  ASSERT_NE(nullptr, select2->ListBoxForFilter());
  AXObject* ax_input2 = GetAXObjectByElementId("input2");
  AXObject* ax_listbox2 = cache.Get(select2->ListBoxForFilter());
  ASSERT_NE(nullptr, ax_input2);
  ASSERT_NE(nullptr, ax_listbox2);
  EXPECT_EQ(ax::mojom::blink::Role::kTextField, ax_input2->RoleValue());
  EXPECT_EQ(ax::mojom::blink::Role::kListBox, ax_listbox2->RoleValue());

  // 3. Nested <input> inside listbox <select id="select3" size="4">.
  auto* select3 = To<HTMLSelectElement>(GetElementById("select3"));
  ASSERT_NE(nullptr, select3->ListBoxForFilter());
  AXObject* ax_input3 = GetAXObjectByElementId("input3");
  AXObject* ax_listbox3 = cache.Get(select3->ListBoxForFilter());
  ASSERT_NE(nullptr, ax_input3);
  ASSERT_NE(nullptr, ax_listbox3);
  EXPECT_EQ(ax::mojom::blink::Role::kTextField, ax_input3->RoleValue());
  EXPECT_EQ(ax::mojom::blink::Role::kListBox, ax_listbox3->RoleValue());

  // 4. Non-textfield <input type="checkbox" filter="select1"> should not get
  // controlsIds.
  AXObject* ax_checkbox = GetAXObjectByElementId("checkbox");
  ASSERT_NE(nullptr, ax_checkbox);

  {
    ScopedFreezeAXCache freeze(cache);

    ui::AXNodeData node_data1;
    ax_input1->Serialize(&node_data1, ui::kAXModeComplete);
    EXPECT_THAT(node_data1.GetIntListAttribute(
                    ax::mojom::blink::IntListAttribute::kControlsIds),
                testing::ElementsAre(ax_select1->AXObjectID()));

    ui::AXNodeData node_data2;
    ax_input2->Serialize(&node_data2, ui::kAXModeComplete);
    EXPECT_THAT(node_data2.GetIntListAttribute(
                    ax::mojom::blink::IntListAttribute::kControlsIds),
                testing::ElementsAre(ax_listbox2->AXObjectID()));

    ui::AXNodeData node_data3;
    ax_input3->Serialize(&node_data3, ui::kAXModeComplete);
    EXPECT_THAT(node_data3.GetIntListAttribute(
                    ax::mojom::blink::IntListAttribute::kControlsIds),
                testing::ElementsAre(ax_listbox3->AXObjectID()));

    ui::AXNodeData checkbox_data;
    ax_checkbox->Serialize(&checkbox_data, ui::kAXModeComplete);
    EXPECT_FALSE(checkbox_data.HasIntListAttribute(
        ax::mojom::blink::IntListAttribute::kControlsIds));
  }

  // 5. Updating the filter attribute marks the input dirty and updates
  // controlsIds.
  GetElementById("input1")->setAttribute(html_names::kFilterAttr,
                                         AtomicString("select3"));
  cache.UpdateAXForAllDocuments();
  {
    ScopedFreezeAXCache freeze(cache);
    ui::AXNodeData node_data1;
    ax_input1->Serialize(&node_data1, ui::kAXModeComplete);
    EXPECT_THAT(node_data1.GetIntListAttribute(
                    ax::mojom::blink::IntListAttribute::kControlsIds),
                testing::ElementsAre(ax_listbox3->AXObjectID()));
  }
}

TEST_F(AccessibilityTest, SerializeCachedNativeRoleAndAttributes) {
  SetBodyInnerHTML(R"HTML(
      <time id="time" datetime="2026-10-10">Oct 10</time>
      <ins id="ins" datetime="2026-10-11">Inserted</ins>
      <del id="del" datetime="2026-10-12">Deleted</del>
      <time id="time_aria" role="note" datetime="2026-10-13">Note time</time>
      <span id="lbl1">First label</span>
      <span id="lbl2">Second label</span>
      <button id="btn_labelledby" aria-labelledby="lbl1" aria-label="Fallback">
        Button
      </button>
      <button id="btn_labeledby" aria-labeledby="lbl2">Button</button>
      <ul style="list-style-type: disc;">
        <li id="li" dir="rtl"
            style="font-size: 20px; font-weight: 700; text-align: center; text-indent: 10mm;">
          Item
        </li>
      </ul>
      )HTML");

  auto serialize = [&](const char* id) {
    ui::AXNodeData node_data;
    AXObject* ax_object = GetAXObjectByElementId(id);
    if (!ax_object) {
      ADD_FAILURE() << "No AXObject for " << id;
      return node_data;
    }
    ScopedFreezeAXCache freeze(GetAXObjectCache());
    ax_object->Serialize(&node_data, ui::kAXModeComplete);
    return node_data;
  };

  ui::AXNodeData time_data = serialize("time");
  EXPECT_EQ(ax::mojom::blink::Role::kTime, time_data.role);
  EXPECT_EQ("2026-10-10", time_data.GetStringAttribute(
                              ax::mojom::blink::StringAttribute::kDateTime));

  ui::AXNodeData ins_data = serialize("ins");
  EXPECT_EQ(ax::mojom::blink::Role::kContentInsertion, ins_data.role);
  EXPECT_EQ("2026-10-11", ins_data.GetStringAttribute(
                              ax::mojom::blink::StringAttribute::kDateTime));

  ui::AXNodeData del_data = serialize("del");
  EXPECT_EQ(ax::mojom::blink::Role::kContentDeletion, del_data.role);
  EXPECT_EQ("2026-10-12", del_data.GetStringAttribute(
                              ax::mojom::blink::StringAttribute::kDateTime));

  // Even when `RoleValue()` is overridden by an explicit ARIA `role`, cached
  // `native_role_` remains `kTime` and serializes `kDateTime`.
  ui::AXNodeData time_aria_data = serialize("time_aria");
  EXPECT_EQ(ax::mojom::blink::Role::kNote, time_aria_data.role);
  EXPECT_EQ("2026-10-13", time_aria_data.GetStringAttribute(
                              ax::mojom::blink::StringAttribute::kDateTime));

  // Verify `NameSources` population for `aria-labelledby` and `aria-labeledby`.
  const AXObject* btn_labelledby = GetAXObjectByElementId("btn_labelledby");
  ASSERT_NE(nullptr, btn_labelledby);
  ax::mojom::blink::NameFrom name_from;
  AXObject::NameSources name_sources;
  EXPECT_EQ("First label",
            btn_labelledby->GetName(name_from, nullptr, &name_sources));
  EXPECT_EQ(ax::mojom::blink::NameFrom::kRelatedElement, name_from);
  ASSERT_GE(name_sources.size(), 2u);
  EXPECT_EQ(html_names::kAriaLabelledbyAttr, name_sources[0].attribute);
  EXPECT_EQ("First label", name_sources[0].text);
  EXPECT_FALSE(name_sources[0].superseded);
  EXPECT_EQ(html_names::kAriaLabelAttr, name_sources[1].attribute);
  EXPECT_EQ("Fallback", name_sources[1].text);
  EXPECT_TRUE(name_sources[1].superseded);

  const AXObject* btn_labeledby = GetAXObjectByElementId("btn_labeledby");
  ASSERT_NE(nullptr, btn_labeledby);
  name_sources.clear();
  EXPECT_EQ("Second label",
            btn_labeledby->GetName(name_from, nullptr, &name_sources));
  EXPECT_EQ(ax::mojom::blink::NameFrom::kRelatedElement, name_from);
  ASSERT_GE(name_sources.size(), 1u);
  EXPECT_EQ(html_names::kAriaLabeledbyAttr, name_sources[0].attribute);
  EXPECT_EQ("Second label", name_sources[0].text);

  // Verify style attribute serialization on `<li>`.
  ui::AXNodeData li_data = serialize("li");
  EXPECT_EQ(ax::mojom::blink::Role::kListItem, li_data.role);
  EXPECT_FLOAT_EQ(20.0f, li_data.GetFloatAttribute(
                             ax::mojom::blink::FloatAttribute::kFontSize));
  EXPECT_FLOAT_EQ(700.0f, li_data.GetFloatAttribute(
                              ax::mojom::blink::FloatAttribute::kFontWeight));
  EXPECT_NEAR(
      10.0f,
      li_data.GetFloatAttribute(ax::mojom::blink::FloatAttribute::kTextIndent),
      0.01f);
  EXPECT_EQ(ax::mojom::blink::TextAlign::kCenter, li_data.GetTextAlign());
  EXPECT_EQ(ax::mojom::blink::ListStyle::kDisc, li_data.GetListStyle());
  EXPECT_EQ(ax::mojom::blink::WritingDirection::kRtl,
            li_data.GetTextDirection());
}

// Text nodes inside display:none content have no LayoutObject and no computed
// style of their own, so they must inherit the hidden state from their parent
// (crbug.com/40815634).
TEST_F(AccessibilityTest, LayoutlessTextInDisplayNoneIsHiddenViaStyle) {
  // aria-labelledby keeps the display:none subtree in the accessibility tree.
  SetBodyInnerHTML(R"HTML(
      <button aria-labelledby="label"></button>
      <div id="label" style="display: none">Hidden label</div>
      )HTML");

  Node* text_node = GetElementById("label")->firstChild();
  ASSERT_NE(nullptr, text_node);
  ASSERT_TRUE(text_node->IsTextNode());
  ASSERT_EQ(nullptr, text_node->GetLayoutObject());

  AXObject* label = GetAXObjectByElementId("label");
  ASSERT_NE(nullptr, label);
  EXPECT_TRUE(label->IsHiddenViaStyle());

  AXObject* text = GetAXObject(*text_node);
  ASSERT_NE(nullptr, text);
  ASSERT_EQ(ax::mojom::blink::Role::kStaticText, text->RoleValue());
  EXPECT_TRUE(text->IsHiddenViaStyle());
  EXPECT_FALSE(text->IsVisible());
}

// <rp> is display:none by default, so its text has no LayoutObject.
TEST_F(AccessibilityTest, LayoutlessTextInRubyParenthesisIsHiddenViaStyle) {
  SetBodyInnerHTML(R"HTML(
      <ruby>漢<rp id="rp">(</rp><rt>kan</rt></ruby>
      )HTML");

  Node* text_node = GetElementById("rp")->firstChild();
  ASSERT_NE(nullptr, text_node);
  ASSERT_EQ(nullptr, text_node->GetLayoutObject());

  AXObject* text = GetAXObject(*text_node);
  ASSERT_NE(nullptr, text);
  ASSERT_EQ(ax::mojom::blink::Role::kStaticText, text->RoleValue());
  EXPECT_TRUE(text->IsHiddenViaStyle());
  EXPECT_FALSE(text->IsVisible());
}

// Canvas fallback content has no LayoutObjects. Its text is hidden only when
// an ancestor inside the fallback is hidden via style, never by default.
TEST_F(AccessibilityTest, LayoutlessTextInCanvasFallbackHiddenViaStyle) {
  // Without script, <canvas> renders its fallback content with LayoutObjects.
  GetDocument().GetSettings()->SetScriptEnabled(true);
  SetBodyInnerHTML(R"HTML(
      <canvas width="100" height="100">
        <p id="visible">Visible fallback</p>
        <h1 id="display-none" style="display: none">Display none</h1>
        <h2 id="visibility-hidden" style="visibility: hidden">Hidden</h2>
      </canvas>
      )HTML");

  for (const char* id : {"visible", "display-none", "visibility-hidden"}) {
    SCOPED_TRACE(id);
    Node* text_node = GetElementById(id)->firstChild();
    ASSERT_NE(nullptr, text_node);
    ASSERT_TRUE(text_node->IsTextNode());
    ASSERT_EQ(nullptr, text_node->GetLayoutObject());
    AXObject* text = GetAXObject(*text_node);
    ASSERT_NE(nullptr, text);
    ASSERT_EQ(ax::mojom::blink::Role::kStaticText, text->RoleValue());
    bool expect_hidden = std::string_view(id) != "visible";
    EXPECT_EQ(expect_hidden, text->IsHiddenViaStyle());
    EXPECT_EQ(!expect_hidden, text->IsVisible());
  }
}

// Text with a LayoutObject gets visibility from its own (inherited) style.
TEST_F(AccessibilityTest, TextInVisibilityHiddenIsHiddenViaStyle) {
  SetBodyInnerHTML(R"HTML(
      <div id="hidden" style="visibility: hidden">Hidden</div>
      <div id="shown">Shown</div>
      )HTML");

  Node* hidden_node = GetElementById("hidden")->firstChild();
  ASSERT_NE(nullptr, hidden_node->GetLayoutObject());
  AXObject* hidden_text = GetAXObject(*hidden_node);
  ASSERT_NE(nullptr, hidden_text);
  EXPECT_TRUE(hidden_text->IsHiddenViaStyle());

  AXObject* shown_text = GetAXObject(*GetElementById("shown")->firstChild());
  ASSERT_NE(nullptr, shown_text);
  EXPECT_FALSE(shown_text->IsHiddenViaStyle());
  EXPECT_TRUE(shown_text->IsVisible());
}

// Toggling display:none on the parent must update the text's cached state.
TEST_F(AccessibilityTest, LayoutlessTextHiddenViaStyleUpdatesDynamically) {
  SetBodyInnerHTML(R"HTML(
      <button aria-labelledby="label"></button>
      <div id="label">Label</div>
      )HTML");

  Element* label = GetElementById("label");
  Node* text_node = label->firstChild();
  AXObject* text = GetAXObject(*text_node);
  ASSERT_NE(nullptr, text);
  EXPECT_FALSE(text->IsHiddenViaStyle());

  label->setAttribute(html_names::kStyleAttr, AtomicString("display: none"));
  GetAXObjectCache().UpdateAXForAllDocuments();
  ASSERT_EQ(nullptr, text_node->GetLayoutObject());
  text = GetAXObject(*text_node);
  ASSERT_NE(nullptr, text);
  EXPECT_TRUE(text->IsHiddenViaStyle());
  EXPECT_FALSE(text->IsVisible());

  label->removeAttribute(html_names::kStyleAttr);
  GetAXObjectCache().UpdateAXForAllDocuments();
  text = GetAXObject(*text_node);
  ASSERT_NE(nullptr, text);
  EXPECT_FALSE(text->IsHiddenViaStyle());
  EXPECT_TRUE(text->IsVisible());
}

TEST_F(AccessibilityTest, SerializeOtherScreenReaderAttributes) {
  GetDocument().SetURL(KURL("http://test.com"));
  SetBodyInnerHTML(R"HTML(
      <p id="plain-p">Plain text</p>
      <a id="link-valid" href="#target" aria-current="page">Jump to target</a>
      <a id="link-encoded" href="#encoded%20target">Jump to encoded</a>
      <a id="link-missing" href="#missing">Missing target</a>
      <a id="link-route" href="#/route">Route link</a>
      <div id="target">Target section</div>
      <a id="named-anchor" name="encoded target">Named anchor</a>
      <input id="invalid-input" aria-invalid="true" aria-errormessage="err">
      <input id="valid-input" aria-invalid="false" aria-errormessage="err">
      <div id="err">Error message text</div>
      )HTML");

  GetAXObjectCache().UpdateAXForAllDocuments();
  ScopedFreezeAXCache freeze(GetAXObjectCache());

  auto serialize_node = [](const AXObject* object) {
    ui::AXNodeData node_data;
    object->Serialize(&node_data, ui::kAXModeComplete);
    return node_data;
  };

  // Standalone `Role::kStaticText` has no default action verb.
  const AXObject* plain_p = GetAXObjectByElementId("plain-p");
  ASSERT_NE(nullptr, plain_p);
  const AXObject* plain_text = plain_p->FirstChildIncludingIgnored();
  ASSERT_NE(nullptr, plain_text);
  ASSERT_EQ(ax::mojom::blink::Role::kStaticText, plain_text->RoleValue());
  ui::AXNodeData plain_text_data = serialize_node(plain_text);
  EXPECT_EQ(ax::mojom::blink::DefaultActionVerb::kNone,
            plain_text_data.GetDefaultActionVerb());

  // `Role::kStaticText` inside an `<a href="#target">` link serializes
  // `kClickAncestor`, while the link itself serializes `kJump`,
  // `kInPageLinkTargetId`, and `kAriaCurrentState`.
  const AXObject* link_valid = GetAXObjectByElementId("link-valid");
  const AXObject* target = GetAXObjectByElementId("target");
  ASSERT_NE(nullptr, link_valid);
  ASSERT_NE(nullptr, target);
  ui::AXNodeData link_valid_data = serialize_node(link_valid);
  EXPECT_EQ(ax::mojom::blink::DefaultActionVerb::kJump,
            link_valid_data.GetDefaultActionVerb());
  EXPECT_EQ(static_cast<int32_t>(target->AXObjectID()),
            link_valid_data.GetIntAttribute(
                ax::mojom::blink::IntAttribute::kInPageLinkTargetId));
  EXPECT_EQ(static_cast<int32_t>(ax::mojom::blink::AriaCurrentState::kPage),
            link_valid_data.GetIntAttribute(
                ax::mojom::blink::IntAttribute::kAriaCurrentState));

  const AXObject* link_text = link_valid->FirstChildIncludingIgnored();
  ASSERT_NE(nullptr, link_text);
  ASSERT_EQ(ax::mojom::blink::Role::kStaticText, link_text->RoleValue());
  ui::AXNodeData link_text_data = serialize_node(link_text);
  EXPECT_EQ(ax::mojom::blink::DefaultActionVerb::kClickAncestor,
            link_text_data.GetDefaultActionVerb());

  // Percent-encoded fragment resolves to the decoded `<a name="...">` anchor.
  const AXObject* link_encoded = GetAXObjectByElementId("link-encoded");
  const AXObject* named_anchor = GetAXObjectByElementId("named-anchor");
  ASSERT_NE(nullptr, link_encoded);
  ASSERT_NE(nullptr, named_anchor);
  ui::AXNodeData link_encoded_data = serialize_node(link_encoded);
  EXPECT_EQ(static_cast<int32_t>(named_anchor->AXObjectID()),
            link_encoded_data.GetIntAttribute(
                ax::mojom::blink::IntAttribute::kInPageLinkTargetId));

  // Unmatched fragments do not serialize `kInPageLinkTargetId`.
  const AXObject* link_missing = GetAXObjectByElementId("link-missing");
  const AXObject* link_route = GetAXObjectByElementId("link-route");
  ASSERT_NE(nullptr, link_missing);
  ASSERT_NE(nullptr, link_route);
  EXPECT_FALSE(serialize_node(link_missing)
                   .HasIntAttribute(
                       ax::mojom::blink::IntAttribute::kInPageLinkTargetId));
  EXPECT_FALSE(serialize_node(link_route)
                   .HasIntAttribute(
                       ax::mojom::blink::IntAttribute::kInPageLinkTargetId));

  // `aria-errormessage` is serialized when invalid, and omitted when valid.
  const AXObject* invalid_input = GetAXObjectByElementId("invalid-input");
  const AXObject* valid_input = GetAXObjectByElementId("valid-input");
  const AXObject* err = GetAXObjectByElementId("err");
  ASSERT_NE(nullptr, invalid_input);
  ASSERT_NE(nullptr, valid_input);
  ASSERT_NE(nullptr, err);

  ui::AXNodeData invalid_data = serialize_node(invalid_input);
  EXPECT_EQ(ax::mojom::blink::InvalidState::kTrue,
            invalid_data.GetInvalidState());
  EXPECT_THAT(invalid_data.GetIntListAttribute(
                  ax::mojom::blink::IntListAttribute::kErrormessageIds),
              testing::ElementsAre(static_cast<int32_t>(err->AXObjectID())));

  ui::AXNodeData valid_data = serialize_node(valid_input);
  EXPECT_EQ(ax::mojom::blink::InvalidState::kFalse,
            valid_data.GetInvalidState());
  EXPECT_FALSE(valid_data.HasIntListAttribute(
      ax::mojom::blink::IntListAttribute::kErrormessageIds));
}

TEST_F(AccessibilityTest, SerializeDisplayStyleMatchesCSSValue) {
  SetBodyInnerHTML(
      R"HTML(<div id="target" style="display: contents">x</div>)HTML");
  GetAXObjectCache().UpdateAXForAllDocuments();
  ScopedFreezeAXCache freeze(GetAXObjectCache());

  Element* element = GetElementById("target");
  const AXObject* ax_object = GetAXObjectByElementId("target");
  ASSERT_NE(nullptr, element);
  ASSERT_NE(nullptr, ax_object);
  const ComputedStyle* original_style = element->GetComputedStyle();

  for (uint8_t i = 0; i <= static_cast<uint8_t>(EDisplay::kMaxEnumValue); ++i) {
    ComputedStyleBuilder builder =
        GetDocument().GetStyleResolver().CreateComputedStyleBuilder();
    builder.SetDisplay(static_cast<EDisplay>(i));
    builder.SetDisplayLayoutCustomName(AtomicString("foo"));
    const ComputedStyle* style = builder.TakeStyle();
    element->SetComputedStyle(style);

    ui::AXNodeData node_data;
    ax_object->Serialize(&node_data, ui::kAXModeComplete);
    String expected =
        CSSProperty::Get(CSSPropertyID::kDisplay)
            .CSSValueFromComputedStyle(*style, /*layout_object=*/nullptr,
                                       /*allow_visited_style=*/false,
                                       CSSValuePhase::kComputedValue)
            ->CssText();
    EXPECT_EQ(expected.Utf8(),
              node_data.GetStringAttribute(
                  ax::mojom::blink::StringAttribute::kDisplay));
  }
  element->SetComputedStyle(original_style);
}

TEST_F(AccessibilityTest, SerializeCommittedTextLengthOnTextField) {
  SetBodyInnerHTML(
      R"HTML(<div id="target" role="textbox" contenteditable></div>)HTML");
  GetAXObjectCache().UpdateAXForAllDocuments();

  GetAXObjectCache().HandleCommitText(GetElementById("target"), 1);
  GetAXObjectCache().UpdateAXForAllDocuments();

  ScopedFreezeAXCache freeze(GetAXObjectCache());
  const AXObject* ax_target = GetAXObjectByElementId("target");
  ASSERT_NE(nullptr, ax_target);
  ui::AXNodeData node_data;
  ax_target->Serialize(&node_data, ui::kAXModeComplete);
  ASSERT_TRUE(node_data.IsTextField());
  EXPECT_EQ(1, node_data.GetIntAttribute(
                   ax::mojom::blink::IntAttribute::kCommittedTextLength));
}

// The page can change the role of the element that received an IME commit
// before the commit is serialized. kCommittedTextLength must only be
// serialized on text fields. https://crbug.com/579983703
TEST_F(AccessibilityTest, SerializeCommittedTextLengthAfterRoleChange) {
  SetBodyInnerHTML(
      R"HTML(<div id="target" role="textbox" contenteditable></div>)HTML");
  GetAXObjectCache().UpdateAXForAllDocuments();

  Element* target = GetElementById("target");
  GetAXObjectCache().HandleCommitText(target, 1);
  target->setAttribute(html_names::kRoleAttr, AtomicString("combobox"));
  target->setAttribute(html_names::kContenteditableAttr, AtomicString("false"));
  UpdateAllLifecyclePhasesForTest();
  GetAXObjectCache().UpdateAXForAllDocuments();

  ScopedFreezeAXCache freeze(GetAXObjectCache());
  const AXObject* ax_target = GetAXObjectByElementId("target");
  ASSERT_NE(nullptr, ax_target);
  ui::AXNodeData node_data;
  ax_target->Serialize(&node_data, ui::kAXModeComplete);
  ASSERT_FALSE(node_data.IsTextField());
  EXPECT_FALSE(node_data.HasIntAttribute(
      ax::mojom::blink::IntAttribute::kCommittedTextLength));
}

TEST_F(AccessibilityTest, AriaAttributeLookupsAndElementInternals) {
  SetBodyInnerHTML(R"HTML(
      <style>
        #with-before::before { content: "prefix"; }
        #with-first-letter::first-letter { color: red; }
      </style>
      <div id="standard" aria-label="Standard Label" aria-live="polite"
           aria-disabled="true"></div>
      <span id="with-before">Text</span>
      <p id="with-first-letter">Paragraph</p>
      <my-widget></my-widget>
      )HTML");

  Element* bare_div = GetDocument().CreateRawElement(html_names::kDivTag);
  GetDocument().body()->AppendChild(bare_div);

  Element* widget = GetDocument().QuerySelector(AtomicString("my-widget"));
  ASSERT_NE(nullptr, widget);
  ElementInternals& internals = widget->EnsureElementInternals();
  internals.setAttribute(html_names::kRoleAttr, AtomicString("status"));
  internals.setAttribute(html_names::kAriaLabelAttr,
                         AtomicString("Internals Label"));
  internals.setAttribute(html_names::kAriaLiveAttr, AtomicString("assertive"));
  internals.setAttribute(html_names::kAriaDisabledAttr, AtomicString("true"));

  GetAXObjectCache().UpdateAXForAllDocuments();

  // 1. Element without `ElementData` or custom element internals.
  EXPECT_TRUE(bare_div->AttributesWithoutUpdate().IsEmpty());
  EXPECT_FALSE(bare_div->IsCustomElement());
  EXPECT_FALSE(
      AXObject::HasAriaAttribute(*bare_div, html_names::kAriaLabelAttr));
  EXPECT_EQ(g_null_atom,
            AXObject::AriaAttribute(*bare_div, html_names::kAriaLabelAttr));
  AXObject* ax_bare = GetAXObjectCache().Get(bare_div);
  ASSERT_NE(nullptr, ax_bare);
  EXPECT_EQ(g_null_atom, ax_bare->LiveRegionStatus());
  EXPECT_FALSE(ax_bare->IsAriaHidden());
  EXPECT_FALSE(ax_bare->IsDisabled());

  // 2. Standard element with content ARIA attributes.
  AXObject* ax_standard = GetAXObjectByElementId("standard");
  ASSERT_NE(nullptr, ax_standard);
  EXPECT_TRUE(ax_standard->HasAriaAttribute(html_names::kAriaLabelAttr));
  EXPECT_EQ("Standard Label",
            ax_standard->AriaAttribute(html_names::kAriaLabelAttr));
  EXPECT_EQ("polite", ax_standard->LiveRegionStatus());
  EXPECT_TRUE(ax_standard->IsDisabled());

  // 3. Custom element with `ElementInternals` and no `ElementData`.
  EXPECT_TRUE(widget->AttributesWithoutUpdate().IsEmpty());
  EXPECT_TRUE(widget->IsCustomElement());
  EXPECT_TRUE(AXObject::HasAriaAttribute(*widget, html_names::kAriaLabelAttr));
  EXPECT_EQ("Internals Label",
            AXObject::AriaAttribute(*widget, html_names::kAriaLabelAttr));

  AXObject* ax_widget = GetAXObjectCache().Get(widget);
  ASSERT_NE(nullptr, ax_widget);
  EXPECT_EQ("assertive", ax_widget->LiveRegionStatus());
  EXPECT_TRUE(ax_widget->IsDisabled());

  // Content attribute overrides `ElementInternals`.
  widget->setAttribute(html_names::kAriaLabelAttr,
                       AtomicString("DOM Override"));
  EXPECT_FALSE(widget->AttributesWithoutUpdate().IsEmpty());
  EXPECT_EQ("DOM Override",
            AXObject::AriaAttribute(*widget, html_names::kAriaLabelAttr));

  // 4. `HasAXIncludedPseudos()` distinguishes AX-included pseudos (`::before`)
  // from non-AX-included pseudos (`::first-letter`) and elements without
  // `RareData`.
  EXPECT_FALSE(bare_div->HasAXIncludedPseudos());
  Element* with_before = GetElementById("with-before");
  Element* with_first_letter = GetElementById("with-first-letter");
  ASSERT_NE(nullptr, with_before);
  ASSERT_NE(nullptr, with_first_letter);
  EXPECT_TRUE(with_before->HasAXIncludedPseudos());
  EXPECT_FALSE(with_first_letter->HasAXIncludedPseudos());
  AXObject* ax_with_before = GetAXObjectCache().Get(with_before);
  ASSERT_NE(nullptr, ax_with_before);
  EXPECT_TRUE(ax_with_before->IsIncludedInTree());
}

// The :active-option of a filterable select is exposed as the active
// descendant of the filtering input. No option matches :active-option until
// the user presses ArrowUp or ArrowDown.
// See https://github.com/openui/open-ui/issues/1547
TEST_F(AccessibilityTest, FilterableSelectActiveDescendant) {
  ScopedFilterableSelectForTest filterable_select_enabled(true);
  SetBodyInnerHTML(R"HTML(
    <input id="input" filter="select">
    <select id="select" size="4">
      <option id="opt1">one</option>
      <option id="opt2">two</option>
    </select>
  )HTML");

  AXObjectCacheImpl& cache = GetAXObjectCache();
  cache.UpdateAXForAllDocuments();

  auto* input = To<HTMLInputElement>(GetElementById("input"));
  auto* select = To<HTMLSelectElement>(GetElementById("select"));
  auto* opt1 = To<HTMLOptionElement>(GetElementById("opt1"));
  auto* opt2 = To<HTMLOptionElement>(GetElementById("opt2"));
  AXObject* ax_input = GetAXObjectByElementId("input");
  AXObject* ax_opt1 = GetAXObjectByElementId("opt1");
  AXObject* ax_opt2 = GetAXObjectByElementId("opt2");
  ASSERT_NE(nullptr, ax_input);
  ASSERT_NE(nullptr, ax_opt1);
  ASSERT_NE(nullptr, ax_opt2);

  auto serialized_active_descendant_id = [&]() -> std::optional<int32_t> {
    ScopedFreezeAXCache freeze(cache);
    ui::AXNodeData node_data;
    ax_input->Serialize(&node_data, ui::kAXModeComplete);
    if (!node_data.HasIntAttribute(
            ax::mojom::blink::IntAttribute::kActivedescendantId)) {
      return std::nullopt;
    }
    return node_data.GetIntAttribute(
        ax::mojom::blink::IntAttribute::kActivedescendantId);
  };

  // 1. Focusing the input doesn't make any option match :active-option or
  // become the active descendant.
  input->Focus();
  cache.UpdateAXForAllDocuments();
  EXPECT_EQ(nullptr, select->ActiveOption());
  EXPECT_EQ(nullptr, ax_input->ActiveDescendant());
  EXPECT_FALSE(serialized_active_descendant_id().has_value());

  // 2. Pressing ArrowDown makes the first option active, without skipping it.
  select->MoveActiveOptionForwards();
  cache.UpdateAXForAllDocuments();
  EXPECT_EQ(opt1, select->ActiveOption());
  EXPECT_EQ(ax_opt1, ax_input->ActiveDescendant());
  EXPECT_EQ(ax_opt1->AXObjectID(), serialized_active_descendant_id());

  // 3. Pressing ArrowDown again moves to opt2.
  select->MoveActiveOptionForwards();
  cache.UpdateAXForAllDocuments();
  EXPECT_EQ(opt2, select->ActiveOption());
  EXPECT_EQ(ax_opt2, ax_input->ActiveDescendant());
  EXPECT_EQ(ax_opt2->AXObjectID(), serialized_active_descendant_id());

  // 4. Pressing ArrowUp moves back to opt1.
  select->MoveActiveOptionBackwards();
  cache.UpdateAXForAllDocuments();
  EXPECT_EQ(opt1, select->ActiveOption());
  EXPECT_EQ(ax_opt1, ax_input->ActiveDescendant());
  EXPECT_EQ(ax_opt1->AXObjectID(), serialized_active_descendant_id());

  // 5. Blurring the input clears :active-option and active descendant.
  input->blur();
  cache.UpdateAXForAllDocuments();
  EXPECT_EQ(nullptr, select->ActiveOption());
  EXPECT_EQ(nullptr, ax_input->ActiveDescendant());
  EXPECT_FALSE(serialized_active_descendant_id().has_value());

  // 6. Re-focusing and pressing ArrowUp makes the first option active.
  input->Focus();
  cache.UpdateAXForAllDocuments();
  EXPECT_EQ(nullptr, select->ActiveOption());
  EXPECT_EQ(nullptr, ax_input->ActiveDescendant());
  select->MoveActiveOptionBackwards();
  cache.UpdateAXForAllDocuments();
  EXPECT_EQ(opt1, select->ActiveOption());
  EXPECT_EQ(ax_opt1, ax_input->ActiveDescendant());

  // 7. Removing the active option clears active descendant.
  opt1->remove();
  cache.UpdateAXForAllDocuments();
  EXPECT_EQ(nullptr, select->ActiveOption());
  EXPECT_EQ(nullptr, ax_input->ActiveDescendant());
}

// Interacting with the text of the filtering input, e.g. typing or moving the
// caret, should clear :active-option and active descendant so that AT returns
// to the text field. See https://github.com/openui/open-ui/issues/1547
TEST_F(AccessibilityTest, FilterableSelectActiveOptionClearedByTextInput) {
  ScopedFilterableSelectForTest filterable_select_enabled(true);
  SetBodyInnerHTML(R"HTML(
    <input id="input" filter="select">
    <select id="select" size="4">
      <option id="opt1">one</option>
      <option id="opt2">two</option>
      <option id="opt3">three</option>
    </select>
  )HTML");

  AXObjectCacheImpl& cache = GetAXObjectCache();
  cache.UpdateAXForAllDocuments();

  auto* input = To<HTMLInputElement>(GetElementById("input"));
  auto* select = To<HTMLSelectElement>(GetElementById("select"));
  auto* opt1 = To<HTMLOptionElement>(GetElementById("opt1"));
  auto* opt2 = To<HTMLOptionElement>(GetElementById("opt2"));
  AXObject* ax_input = GetAXObjectByElementId("input");
  AXObject* ax_opt1 = GetAXObjectByElementId("opt1");
  AXObject* ax_opt2 = GetAXObjectByElementId("opt2");
  ASSERT_NE(nullptr, ax_input);
  ASSERT_NE(nullptr, ax_opt1);
  ASSERT_NE(nullptr, ax_opt2);

  auto press_key = [&](const AtomicString& key) {
    KeyboardEventInit* init = KeyboardEventInit::Create();
    init->setKey(key);
    auto* event =
        MakeGarbageCollected<KeyboardEvent>(event_type_names::kKeydown, init);
    input->DispatchEvent(*event);
    cache.UpdateAXForAllDocuments();
  };
  auto expect_cleared = [&]() {
    EXPECT_EQ(nullptr, select->ActiveOption());
    EXPECT_EQ(nullptr, ax_input->ActiveDescendant());
  };

  input->Focus();
  cache.UpdateAXForAllDocuments();
  expect_cleared();

  // ArrowDown twice makes opt2 the active option and active descendant.
  press_key(keywords::kArrowDown);
  press_key(keywords::kArrowDown);
  EXPECT_EQ(opt2, select->ActiveOption());
  EXPECT_EQ(ax_opt2, ax_input->ActiveDescendant());

  // Typing clears them. "o" matches both opt1 and opt2.
  GetDocument().execCommand("insertText", false, "o", ASSERT_NO_EXCEPTION);
  cache.UpdateAXForAllDocuments();
  expect_cleared();

  // ArrowUp after typing starts again from the first option.
  press_key(keywords::kArrowUp);
  EXPECT_EQ(opt1, select->ActiveOption());
  EXPECT_EQ(ax_opt1, ax_input->ActiveDescendant());

  // Caret movement keys clear them.
  for (const AtomicString& key :
       {keywords::kArrowLeft, keywords::kArrowRight, keywords::kHome,
        keywords::kEnd}) {
    SCOPED_TRACE(key);
    press_key(keywords::kArrowDown);
    EXPECT_NE(nullptr, ax_input->ActiveDescendant());
    press_key(key);
    expect_cleared();
  }

  // Deleting text clears them.
  press_key(keywords::kArrowDown);
  EXPECT_NE(nullptr, ax_input->ActiveDescendant());
  GetDocument().execCommand("delete", false, "", ASSERT_NO_EXCEPTION);
  cache.UpdateAXForAllDocuments();
  expect_cleared();

  // Backspace and Delete clear them even when the text field is empty and
  // there is nothing to delete.
  ASSERT_TRUE(input->Value().empty());
  for (const AtomicString& key :
       {AtomicString("Backspace"), AtomicString("Delete")}) {
    SCOPED_TRACE(key);
    press_key(keywords::kArrowDown);
    EXPECT_NE(nullptr, ax_input->ActiveDescendant());
    press_key(key);
    expect_cleared();
  }
}

TEST_F(AccessibilityTest, TextLocalBoundingBoxAndLineBreakingAndDOMNodeIds) {
  SetBodyInnerHTML(R"HTML(
    <div id="block">
      <div id="spacer" style="display: inline-block; width: 20px; height: 10px;"></div><span id="inline">Hello</span>
      <br id="br">
      <pre id="pre">Line 1
Line 2</pre>
    </div>
  )HTML");

  // Verify `DOMNodeIds::ExistingIdForNode` fast-path on null and nodes without
  // an assigned `DOMNodeId`.
  EXPECT_EQ(kInvalidDOMNodeId,
            DOMNodeIds::ExistingIdForNode(static_cast<Node*>(nullptr)));
  Element* fresh_element = GetDocument().CreateRawElement(html_names::kDivTag);
  EXPECT_EQ(kInvalidDOMNodeId, fresh_element->ExistingDomNodeId());
  EXPECT_EQ(kInvalidDOMNodeId, DOMNodeIds::ExistingIdForNode(fresh_element));
  const Node* const_fresh = fresh_element;
  EXPECT_EQ(kInvalidDOMNodeId, const_fresh->ExistingDomNodeId());
  EXPECT_EQ(kInvalidDOMNodeId, DOMNodeIds::ExistingIdForNode(const_fresh));
  DOMNodeId assigned_id = DOMNodeIds::IdForNode(fresh_element);
  EXPECT_NE(kInvalidDOMNodeId, assigned_id);
  EXPECT_EQ(assigned_id, fresh_element->ExistingDomNodeId());
  EXPECT_EQ(assigned_id, DOMNodeIds::ExistingIdForNode(fresh_element));
  EXPECT_EQ(assigned_id, const_fresh->ExistingDomNodeId());
  EXPECT_EQ(assigned_id, DOMNodeIds::ExistingIdForNode(const_fresh));

  // Verify `IsLineBreakingObject` for block, inline, `<br>`, and `<pre>` text.
  AXObject* ax_block = GetAXObjectByElementId("block");
  AXObject* ax_inline = GetAXObjectByElementId("inline");
  AXObject* ax_br = GetAXObjectByElementId("br");
  AXObject* ax_pre = GetAXObjectByElementId("pre");
  ASSERT_NE(nullptr, ax_block);
  ASSERT_NE(nullptr, ax_inline);
  ASSERT_NE(nullptr, ax_br);
  ASSERT_NE(nullptr, ax_pre);
  EXPECT_TRUE(ax_block->IsLineBreakingObject());
  EXPECT_FALSE(ax_inline->IsLineBreakingObject());
  EXPECT_TRUE(ax_br->IsLineBreakingObject());

  AXObject* ax_inline_text = ax_inline->FirstChildIncludingIgnored();
  ASSERT_NE(nullptr, ax_inline_text);
  EXPECT_EQ(ax::mojom::blink::Role::kStaticText, ax_inline_text->RoleValue());
  EXPECT_FALSE(ax_inline_text->IsLineBreakingObject());

  AXObject* ax_pre_text = ax_pre->FirstChildIncludingIgnored();
  ASSERT_NE(nullptr, ax_pre_text);
  EXPECT_EQ(ax::mojom::blink::Role::kStaticText, ax_pre_text->RoleValue());
  EXPECT_TRUE(ax_pre_text->IsLineBreakingObject());

  // Verify `LocalBoundingBoxRectForAccessibility` caches text bounds and
  // invalidates them when a sibling layout change shifts the text horizontally.
  gfx::RectF initial_text_bounds =
      ax_inline_text->LocalBoundingBoxRectForAccessibility();
  PhysicalRect initial_frame_bounds =
      ax_inline_text->GetBoundsInFrameCoordinates();

  Element* spacer = GetElementById("spacer");
  ASSERT_NE(nullptr, spacer);
  spacer->setAttribute(
      html_names::kStyleAttr,
      AtomicString("display: inline-block; width: 120px; height: 10px;"));
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  GetAXObjectCache().UpdateAXForAllDocuments();

  gfx::RectF updated_text_bounds =
      ax_inline_text->LocalBoundingBoxRectForAccessibility();
  PhysicalRect updated_frame_bounds =
      ax_inline_text->GetBoundsInFrameCoordinates();
  EXPECT_NEAR(initial_text_bounds.x() + 100.0f, updated_text_bounds.x(), 1.0f);
  EXPECT_NEAR(initial_frame_bounds.X().ToFloat() + 100.0f,
              updated_frame_bounds.X().ToFloat(), 1.0f);

  // Querying bounds on a dirty `LayoutText`/`LayoutBR` while tree updates are
  // deferred (or while the cache is frozen) must read layout bounds directly
  // without calling `UpdateCachedAttributeValuesIfNeeded()`.
  PhysicalRect br_frame_bounds = ax_br->GetBoundsInFrameCoordinates();
  GetElementById("br")->setAttribute(html_names::kTitleAttr,
                                     AtomicString("dirty"));
  ax_inline_text->InvalidateCachedValues(
      TreeUpdateReason::kTextChangedOnLayoutObject);
  GetDocument().View()->UpdateLifecycleToLayoutClean(
      DocumentUpdateReason::kTest);
  ASSERT_TRUE(ax_br->NeedsToUpdateCachedValues());
  ASSERT_TRUE(ax_inline_text->NeedsToUpdateCachedValues());
  EXPECT_EQ(updated_frame_bounds,
            ax_inline_text->GetBoundsInFrameCoordinates());
  EXPECT_EQ(br_frame_bounds, ax_br->GetBoundsInFrameCoordinates());
}

TEST_F(AccessibilityTest, SupportsRequiredAndIsRequired) {
  SetBodyInnerHTML(R"HTML(
    <input id="file-optional" type="file">
    <input id="file-required" type="file" required>
    <select id="select-optional"><option>A</option></select>
    <select id="select-required" required><option>A</option></select>
    <textarea id="textarea-optional"></textarea>
    <textarea id="textarea-required" required></textarea>
    <input id="range-required" type="range" required>
    <input id="color-required" type="color" required>
    <button id="button-required" required>Click</button>
    <button id="button-aria-required" aria-required="true">Click</button>
    <fieldset id="fieldset-required" required></fieldset>
    <output id="output-required" required></output>
    <div id="switch-optional" role="switch"></div>
    <div id="switch-required" role="switch" aria-required="true"></div>
    <div id="radio-aria-required" role="radio" aria-required="true"></div>
    <input id="button-as-checkbox" type="button" role="checkbox"
           aria-required="true">
  )HTML");

  auto expect_required = [&](const char* id, bool supports_required,
                             bool is_required) {
    AXObject* obj = GetAXObjectByElementId(id);
    ASSERT_NE(nullptr, obj) << id;
    EXPECT_EQ(supports_required, obj->SupportsRequired()) << id;
    EXPECT_EQ(is_required, obj->IsRequired()) << id;
  };

  expect_required("file-optional", /*supports_required=*/true,
                  /*is_required=*/false);
  expect_required("file-required", /*supports_required=*/true,
                  /*is_required=*/true);
  expect_required("select-optional", /*supports_required=*/true,
                  /*is_required=*/false);
  expect_required("select-required", /*supports_required=*/true,
                  /*is_required=*/true);
  expect_required("textarea-optional", /*supports_required=*/true,
                  /*is_required=*/false);
  expect_required("textarea-required", /*supports_required=*/true,
                  /*is_required=*/true);
  expect_required("range-required", /*supports_required=*/false,
                  /*is_required=*/false);
  expect_required("color-required", /*supports_required=*/false,
                  /*is_required=*/false);
  expect_required("button-required", /*supports_required=*/false,
                  /*is_required=*/false);
  expect_required("button-aria-required", /*supports_required=*/false,
                  /*is_required=*/false);
  expect_required("fieldset-required", /*supports_required=*/false,
                  /*is_required=*/false);
  expect_required("output-required", /*supports_required=*/false,
                  /*is_required=*/false);
  expect_required("switch-optional", /*supports_required=*/true,
                  /*is_required=*/false);
  expect_required("switch-required", /*supports_required=*/true,
                  /*is_required=*/true);
  expect_required("radio-aria-required", /*supports_required=*/true,
                  /*is_required=*/true);
  expect_required("button-as-checkbox", /*supports_required=*/true,
                  /*is_required=*/true);
}

}  // namespace test
}  // namespace blink
