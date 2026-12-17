// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/accessibility/ax_node_object.h"

#include "base/test/scoped_feature_list.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/modules/accessibility/ax_object-inl.h"
#include "third_party/blink/renderer/modules/accessibility/ax_object_cache_impl.h"
#include "third_party/blink/renderer/modules/accessibility/testing/accessibility_test.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/graphics/color.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_mode.h"
#include "ui/accessibility/ax_node_data.h"

namespace blink {
namespace test {

namespace {

void ExpectNativeLabelNameAndSourceText(const AXObject* ax_object,
                                        const String& expected_name) {
  ax::mojom::blink::NameFrom name_from;
  AXObject::NameSources name_sources;
  EXPECT_EQ(expected_name,
            ax_object->GetName(name_from, nullptr, &name_sources));

  const NameSource* native_label_source = nullptr;
  for (const NameSource& source : name_sources) {
    if (source.native_source == kAXTextFromNativeHTMLLabelFor ||
        source.native_source == kAXTextFromNativeHTMLLabelWrapped) {
      native_label_source = &source;
      break;
    }
  }
  ASSERT_NE(nullptr, native_label_source);
  EXPECT_EQ(expected_name, native_label_source->text);
}

}  // namespace

TEST_F(AccessibilityTest, ColorValueSupportsCSSColorSyntax) {
  ScopedInputTypeColorEnhancementsForTest color_enhancements(true);
  SetBodyInnerHTML(R"HTML(
      <input id="color" type="color" alpha
             value="color(srgb 0.2 0.4 0.6 / 0.5)">
  )HTML");

  const AXObject* ax_color = GetAXObjectByElementId("color");
  ASSERT_NE(nullptr, ax_color);
  ASSERT_EQ(ax::mojom::Role::kColorWell, ax_color->RoleValue());
  EXPECT_EQ(Color::FromRGBA(51, 102, 153, 128).Rgb(), ax_color->ColorValue());
}

TEST_F(AccessibilityTest, TextDecorationOnlyAppliedOnHover) {
  ScopedCompositeHoverStyleForTest composite_hover_style(true);
  SetBodyInnerHTML(R"HTML(
      <style>
        #source:hover { text-decoration: underline; }
      </style>
      <div style="text-decoration: overline">
        <span id="source">Text</span>
      </div>
  )HTML");

  const AXObject* ax_source = GetAXObjectByElementId("source");
  ASSERT_NE(nullptr, ax_source);
  const AXObject* ax_text = ax_source->FirstChildIncludingIgnored();
  ASSERT_NE(nullptr, ax_text);
  using ax::mojom::blink::TextDecorationStyle;
  int32_t unused_text_style = 0;
  TextDecorationStyle overline_style;
  TextDecorationStyle unused_strikethrough_style;
  TextDecorationStyle underline_style;
  ax_text->GetTextStyleAndTextDecorationStyle(
      &unused_text_style, &overline_style, &unused_strikethrough_style,
      &underline_style);
  // The underline that the <span> only applies once it is hovered isn't
  // exposed until then.
  EXPECT_EQ(TextDecorationStyle::kSolid, overline_style);
  EXPECT_EQ(TextDecorationStyle::kNone, underline_style);
}

TEST_F(AccessibilityTest, TextOffsetInFormattingContextWithLayoutReplaced) {
  SetBodyInnerHTML(R"HTML(
      <p>
        Before <img id="replaced" alt="alt"> after.
      </p>)HTML");

  const AXObject* ax_replaced = GetAXObjectByElementId("replaced");
  ASSERT_NE(nullptr, ax_replaced);
  ASSERT_EQ(ax::mojom::Role::kImage, ax_replaced->RoleValue());
  ASSERT_EQ("alt", ax_replaced->ComputedName());
  // After white space is compressed, the word "before" plus a single white
  // space is of length 7.
  EXPECT_EQ(7, ax_replaced->TextOffsetInFormattingContext(0));
  EXPECT_EQ(8, ax_replaced->TextOffsetInFormattingContext(1));
}

TEST_F(AccessibilityTest, TextOffsetInFormattingContextWithLayoutInline) {
  SetBodyInnerHTML(R"HTML(
      <p>
        Before <a id="inline" href="#">link</a> after.
      </p>)HTML");

  const AXObject* ax_inline = GetAXObjectByElementId("inline");
  ASSERT_NE(nullptr, ax_inline);
  ASSERT_EQ(ax::mojom::Role::kLink, ax_inline->RoleValue());
  ASSERT_EQ("link", ax_inline->ComputedName());
  // After white space is compressed, the word "before" plus a single white
  // space is of length 7.
  EXPECT_EQ(7, ax_inline->TextOffsetInFormattingContext(0));
  EXPECT_EQ(8, ax_inline->TextOffsetInFormattingContext(1));
}

TEST_F(AccessibilityTest,
       TextOffsetInFormattingContextWithLayoutBlockFlowAtInlineLevel) {
  SetBodyInnerHTML(R"HTML(
      <p>
        Before
        <b id="block-flow" style="display: inline-block;">block flow</b>
        after.
      </p>)HTML");

  const AXObject* ax_block_flow = GetAXObjectByElementId("block-flow");
  ASSERT_NE(nullptr, ax_block_flow);
  ASSERT_EQ(ax::mojom::Role::kGenericContainer, ax_block_flow->RoleValue());
  // After white space is compressed, the word "before" plus a single white
  // space is of length 7.
  EXPECT_EQ(7, ax_block_flow->TextOffsetInFormattingContext(0));
  EXPECT_EQ(8, ax_block_flow->TextOffsetInFormattingContext(1));
}

TEST_F(AccessibilityTest,
       TextOffsetInFormattingContextWithLayoutBlockFlowAtBlockLevel) {
  // OffsetMapping does not support block flow objects that are at
  // block-level, so we do not support them as well.
  SetBodyInnerHTML(R"HTML(
      <p>
        Before
        <b id="block-flow" style="display: block;">block flow</b>
        after.
      </p>)HTML");

  const AXObject* ax_block_flow = GetAXObjectByElementId("block-flow");
  ASSERT_NE(nullptr, ax_block_flow);
  ASSERT_EQ(ax::mojom::Role::kGenericContainer, ax_block_flow->RoleValue());
  // Since block-level elements do not expose a count of the number of
  // characters from the beginning of their formatting context, we return the
  // same offset that was passed in.
  EXPECT_EQ(0, ax_block_flow->TextOffsetInFormattingContext(0));
  EXPECT_EQ(1, ax_block_flow->TextOffsetInFormattingContext(1));
}

TEST_F(AccessibilityTest, TextOffsetInFormattingContextWithLayoutText) {
  SetBodyInnerHTML(R"HTML(
      <p>
        Before <span id="span">text</span> after.
      </p>)HTML");

  const AXObject* ax_text =
      GetAXObjectByElementId("span")->FirstChildIncludingIgnored();
  ASSERT_NE(nullptr, ax_text);
  ASSERT_EQ(ax::mojom::Role::kStaticText, ax_text->RoleValue());
  ASSERT_EQ("text", ax_text->ComputedName());
  // After white space is compressed, the word "before" plus a single white
  // space is of length 7.
  EXPECT_EQ(7, ax_text->TextOffsetInFormattingContext(0));
  EXPECT_EQ(8, ax_text->TextOffsetInFormattingContext(1));
}

TEST_F(AccessibilityTest, TextAlternativeFromInterestForAttribute) {
  SetBodyInnerHTML(R"HTML(
      <div id="target" class="hint">Tooltip text</div>
      <button id="button" interestfor="target">Button</button>")HTML");

  const AXObject* ax_button = GetAXObjectByElementId("button");
  ASSERT_NE(nullptr, ax_button);
  ASSERT_EQ(ax::mojom::Role::kButton, ax_button->RoleValue());

  // Verify the button's computed name doesn't include the tooltip
  ASSERT_EQ("Button", ax_button->ComputedName());
}

TEST_F(AccessibilityTest, NativeLabelNameStripsLeadingAndTrailingWhitespace) {
  SetBodyInnerHTML(R"HTML(
      <label><input id="leading"> foo</label>
      <label>bar <input id="trailing"> </label>
      <label><input id="internal">ok go</label>)HTML");

  const AXObject* leading = GetAXObjectByElementId("leading");
  EXPECT_EQ("foo", leading->ComputedName());
  ExpectNativeLabelNameAndSourceText(leading, "foo");

  const AXObject* trailing = GetAXObjectByElementId("trailing");
  EXPECT_EQ("bar", trailing->ComputedName());
  ExpectNativeLabelNameAndSourceText(trailing, "bar");

  const AXObject* internal = GetAXObjectByElementId("internal");
  EXPECT_EQ("ok go", internal->ComputedName());
  ExpectNativeLabelNameAndSourceText(internal, "ok go");
}

// An unplayable media element (here: no source, so networkState is
// NETWORK_EMPTY) takes its name from the author like any other element,
// instead of a hardcoded playback error string. It stays disabled.
TEST_F(AccessibilityTest, UnplayableMediaElementNameComesFromAuthor) {
  SetBodyInnerHTML(R"HTML(
      <span id="label1">Label one</span>
      <span id="label2">Label two</span>
      <video id="labelledby" aria-labelledby="label1 label2"></video>
      <video id="label" aria-label="Product demo" title="Hover text"></video>
      <video id="title" title="Video title"></video>
      <video id="bare"></video>
      <a id="link" href="#"><video></video>Watch</a>)HTML");

  const AXObject* labelledby = GetAXObjectByElementId("labelledby");
  ASSERT_NE(nullptr, labelledby);
  EXPECT_EQ(ax::mojom::Role::kVideo, labelledby->RoleValue());
  EXPECT_EQ("Label one Label two", labelledby->ComputedName());
  EXPECT_EQ(kRestrictionDisabled, labelledby->Restriction());

  const AXObject* label = GetAXObjectByElementId("label");
  ASSERT_NE(nullptr, label);
  EXPECT_EQ("Product demo", label->ComputedName());

  const AXObject* title = GetAXObjectByElementId("title");
  ASSERT_NE(nullptr, title);
  EXPECT_EQ("Video title", title->ComputedName());

  const AXObject* bare = GetAXObjectByElementId("bare");
  ASSERT_NE(nullptr, bare);
  EXPECT_EQ("", bare->ComputedName());
  EXPECT_EQ(kRestrictionDisabled, bare->Restriction());

  // The media element's name must not leak into an ancestor whose name is
  // computed from its contents.
  const AXObject* link = GetAXObjectByElementId("link");
  ASSERT_NE(nullptr, link);
  EXPECT_EQ("Watch", link->ComputedName());
}

TEST_F(AccessibilityTest, NativeLabelNameStripsASCIIWhitespace) {
  SetBodyInnerHTML(R"HTML(
      <label><input id="input">&#9;&#10;&#12;&#13;foo&#9;&#10;&#12;&#13;</label>
  )HTML");

  const AXObject* input = GetAXObjectByElementId("input");
  EXPECT_EQ("foo", input->ComputedName());
  ExpectNativeLabelNameAndSourceText(input, "foo");
}

TEST_F(AccessibilityTest, NativeLabelNamePreservesNonASCIIWhitespace) {
  SetBodyInnerHTML(R"HTML(
      <label><input id="nbsp">&nbsp;foo&nbsp;</label>
      <label><input id="ideographic">&#x3000;foo&#x3000;</label>
  )HTML");

  const AXObject* nbsp = GetAXObjectByElementId("nbsp");
  EXPECT_EQ(String(u"\u00A0foo\u00A0"), nbsp->ComputedName());
  ExpectNativeLabelNameAndSourceText(nbsp, String(u"\u00A0foo\u00A0"));

  const AXObject* ideographic = GetAXObjectByElementId("ideographic");
  EXPECT_EQ(String(u"\u3000foo\u3000"), ideographic->ComputedName());
  ExpectNativeLabelNameAndSourceText(ideographic, String(u"\u3000foo\u3000"));
}

TEST_F(AccessibilityTest, TextAlternativeFromPopoverTargetAttribute) {
  SetBodyInnerHTML(R"HTML(
      <div id="hint" popover="hint">Tooltip text</div>
      <button id="button" popovertarget="hint">Button</button>")HTML");

  const AXObject* ax_button = GetAXObjectByElementId("button");
  ASSERT_NE(nullptr, ax_button);
  ASSERT_EQ(ax::mojom::Role::kButton, ax_button->RoleValue());

  // Verify the button's computed name doesn't include the tooltip
  ASSERT_EQ("Button", ax_button->ComputedName());
}

// Regression test for the symbols() function in the counter() alt-text path.
// The CSS alt text uses the inline symbols() counter style, not the 'decimal'
// fallback.
TEST_F(AccessibilityTest, CSSAltTextCounterWithSymbolsFunction) {
  ScopedCSSCounterStyleSymbolsFunctionForTest scoped_feature(true);
  SetBodyInnerHTML(R"HTML(
      <style>
        #target { counter-reset: c 1; }
        #target::before {
          content: "x" / counter(c, symbols('A' 'B' 'C'));
        }
      </style>
      <div id="target"></div>)HTML");

  const AXObject* before = GetAXObjectByElementId("target", kPseudoIdBefore);
  ASSERT_NE(nullptr, before);
  // With counter value 1 and the symbolic system, the alt text is "A". If the
  // symbols() style were ignored (resolving to 'decimal'), it would be "1".
  EXPECT_EQ("A", before->ComputedName());
}

// Regression test for the symbols() function in the counters() alt-text path.
// counters() (with a separator) also uses the inline symbols() counter style,
// not the 'decimal' fallback.
TEST_F(AccessibilityTest, CSSAltTextCountersWithSymbolsFunction) {
  ScopedCSSCounterStyleSymbolsFunctionForTest scoped_feature(true);
  SetBodyInnerHTML(R"HTML(
      <style>
        #target { counter-reset: c 2; }
        #target::before {
          content: "x" / counters(c, '.', symbols('A' 'B' 'C'));
        }
      </style>
      <div id="target"></div>)HTML");

  const AXObject* before = GetAXObjectByElementId("target", kPseudoIdBefore);
  ASSERT_NE(nullptr, before);
  // With counter value 2 and the symbolic system, the alt text is "B". If the
  // symbols() style were ignored (resolving to 'decimal'), it would be "2".
  EXPECT_EQ("B", before->ComputedName());
}

TEST_F(AccessibilityTest, TextOffsetInFormattingContextWithLayoutBr) {
  SetBodyInnerHTML(R"HTML(
      <p>
        Before <br id="br"> after.
      </p>)HTML");

  const AXObject* ax_br = GetAXObjectByElementId("br");
  ASSERT_NE(nullptr, ax_br);
  ASSERT_EQ(ax::mojom::Role::kLineBreak, ax_br->RoleValue());
  ASSERT_EQ("\n", ax_br->ComputedName());
  // After white space is compressed, the word "before" is of length 6.
  EXPECT_EQ(6, ax_br->TextOffsetInFormattingContext(0));
  EXPECT_EQ(7, ax_br->TextOffsetInFormattingContext(1));
}

TEST_F(AccessibilityTest, TextOffsetInFormattingContextWithLayoutFirstLetter) {
  SetBodyInnerHTML(R"HTML(
      <style>
        q::first-letter {
          color: red;
        }
      </style>
      <p>
        Before
        <q id="first-letter">1. Remaining part</q>
        after.
      </p>)HTML");

  const AXObject* ax_first_letter = GetAXObjectByElementId("first-letter");
  ASSERT_NE(nullptr, ax_first_letter);
  ASSERT_EQ(ax::mojom::Role::kGenericContainer, ax_first_letter->RoleValue());
  // After white space is compressed, the word "before" plus a single white
  // space is of length 7.
  EXPECT_EQ(7, ax_first_letter->TextOffsetInFormattingContext(0));
  EXPECT_EQ(8, ax_first_letter->TextOffsetInFormattingContext(1));
}

TEST_F(AccessibilityTest, FocusgroupOwnerImpliedRoleGenericContainer) {
  SetBodyInnerHTML(R"HTML(
      <div id="fg" focusgroup="toolbar">
        <button>Item</button>
      </div>)HTML");

  const AXObject* fg = GetAXObjectByElementId("fg");
  ASSERT_NE(nullptr, fg);
  // A generic container with focusgroup behavior should be promoted to the
  // minimum ARIA role for its behavior (toolbar).
  EXPECT_EQ(ax::mojom::Role::kToolbar, fg->RoleValue());
}

TEST_F(AccessibilityTest, FocusgroupOwnerImpliedRolePopover) {
  SetBodyInnerHTML(R"HTML(
      <div id="fg" focusgroup="menu" popover="manual">
        <button id="child">Item</button>
      </div>)HTML");
  auto* popover = To<HTMLElement>(GetElementById("fg"));
  popover->showPopover(ASSERT_NO_EXCEPTION);
  GetAXObjectCache().UpdateAXForAllDocuments();

  const AXObject* fg = GetAXObjectByElementId("fg");
  ASSERT_NE(nullptr, fg);
  EXPECT_EQ(ax::mojom::Role::kMenu, fg->RoleValue());

  const AXObject* child = GetAXObjectByElementId("child");
  ASSERT_NE(nullptr, child);
  EXPECT_EQ(ax::mojom::Role::kMenuItem,
            child->ComputeFinalRoleForSerialization());
}

TEST_F(AccessibilityTest, FocusgroupDisabledPopoverUsesGroupFallback) {
  ScopedFocusgroupForTest focusgroup_disabled(/*enabled=*/false);
  SetBodyInnerHTML(R"HTML(
      <div id="fg" focusgroup="menu" popover="manual">
        <button>Item</button>
      </div>)HTML");
  auto* popover = To<HTMLElement>(GetElementById("fg"));
  popover->showPopover(ASSERT_NO_EXCEPTION);
  GetAXObjectCache().UpdateAXForAllDocuments();

  const AXObject* fg = GetAXObjectByElementId("fg");
  ASSERT_NE(nullptr, fg);
  EXPECT_EQ(ax::mojom::Role::kGroup, fg->RoleValue());
}

TEST_F(AccessibilityTest, FocusgroupListboxPopoverIsNotClickable) {
  SetBodyInnerHTML(R"HTML(
      <div id="fg" focusgroup="listbox" popover="manual">
        <button>Item</button>
      </div>)HTML");
  auto* popover = To<HTMLElement>(GetElementById("fg"));
  popover->showPopover(ASSERT_NO_EXCEPTION);
  GetAXObjectCache().UpdateAXForAllDocuments();

  const AXObject* fg = GetAXObjectByElementId("fg");
  ASSERT_NE(nullptr, fg);
  EXPECT_EQ(ax::mojom::Role::kListBox, fg->RoleValue());
  EXPECT_FALSE(fg->IsClickable());
}

TEST_F(AccessibilityTest, FocusgroupPopoverPreservesNativeGroupRole) {
  SetBodyInnerHTML(R"HTML(
      <fieldset id="fg" focusgroup="menu" popover="manual">
        <button id="child">Item</button>
      </fieldset>)HTML");
  auto* popover = To<HTMLElement>(GetElementById("fg"));
  popover->showPopover(ASSERT_NO_EXCEPTION);
  GetAXObjectCache().UpdateAXForAllDocuments();

  const AXObject* fg = GetAXObjectByElementId("fg");
  ASSERT_NE(nullptr, fg);
  EXPECT_EQ(ax::mojom::Role::kGroup, fg->RoleValue());

  const AXObject* child = GetAXObjectByElementId("child");
  ASSERT_NE(nullptr, child);
  EXPECT_EQ(ax::mojom::Role::kButton,
            child->ComputeFinalRoleForSerialization());
}

TEST_F(AccessibilityTest, FocusgroupOwnerDoesNotOverrideExplicitRole) {
  SetBodyInnerHTML(R"HTML(
      <div id="fg" role="list" focusgroup="toolbar">
        <div>Item</div>
      </div>)HTML");
  const AXObject* fg = GetAXObjectByElementId("fg");
  ASSERT_NE(nullptr, fg);
  // The explicit author role should be preserved (list) and not overridden by
  // focusgroup implied role inference.
  EXPECT_EQ(ax::mojom::Role::kList, fg->RoleValue());
}

TEST_F(AccessibilityTest, FocusgroupOwnerDoesNotOverrideNativeSemantics) {
  SetBodyInnerHTML(R"HTML(
      <ul id="fg" focusgroup="toolbar">
        <li>Item</li>
      </ul>)HTML");
  const AXObject* fg = GetAXObjectByElementId("fg");
  ASSERT_NE(nullptr, fg);
  // Native semantic list role should remain (list) and not be replaced by
  // toolbar.
  EXPECT_EQ(ax::mojom::Role::kList, fg->RoleValue());
}

TEST_F(AccessibilityTest, FocusgroupItemImpliedRoleTablist) {
  SetBodyInnerHTML(R"HTML(
      <div id="fg" focusgroup="tablist">
        <span tabindex="0" id="child">Item</span>
      </div>)HTML");
  const AXObject* child = GetAXObjectByElementId("child");
  ASSERT_NE(nullptr, child);
  EXPECT_EQ(ax::mojom::Role::kTab, child->ComputeFinalRoleForSerialization());
}

TEST_F(AccessibilityTest, FocusgroupItemImpliedRoleRadiogroup) {
  SetBodyInnerHTML(R"HTML(
      <div id="fg" focusgroup="radiogroup">
        <span tabindex="0" id="child">Item</span>
      </div>)HTML");
  const AXObject* child = GetAXObjectByElementId("child");
  ASSERT_NE(nullptr, child);
  EXPECT_EQ(ax::mojom::Role::kRadioButton,
            child->ComputeFinalRoleForSerialization());
}

TEST_F(AccessibilityTest, FocusgroupItemImpliedRoleListbox) {
  SetBodyInnerHTML(R"HTML(
      <div id="fg" focusgroup="listbox">
        <span tabindex="0" id="child">Item</span>
      </div>)HTML");
  const AXObject* child = GetAXObjectByElementId("child");
  ASSERT_NE(nullptr, child);
  EXPECT_EQ(ax::mojom::Role::kListBoxOption,
            child->ComputeFinalRoleForSerialization());
}

TEST_F(AccessibilityTest, FocusgroupItemImpliedRoleMenu) {
  SetBodyInnerHTML(R"HTML(
      <div id="fg" focusgroup="menu">
        <span tabindex="0" id="child">Item</span>
      </div>)HTML");
  const AXObject* child = GetAXObjectByElementId("child");
  ASSERT_NE(nullptr, child);
  EXPECT_EQ(ax::mojom::Role::kMenuItem,
            child->ComputeFinalRoleForSerialization());
}

TEST_F(AccessibilityTest, FocusgroupItemImpliedRoleMenubar) {
  SetBodyInnerHTML(R"HTML(
      <div id="fg" focusgroup="menubar">
        <span tabindex="0" id="child">Item</span>
      </div>)HTML");
  const AXObject* child = GetAXObjectByElementId("child");
  ASSERT_NE(nullptr, child);
  EXPECT_EQ(ax::mojom::Role::kMenuItem,
            child->ComputeFinalRoleForSerialization());
}

TEST_F(AccessibilityTest, FocusgroupItemExplicitRolePreserved) {
  SetBodyInnerHTML(R"HTML(
      <div id="fg" focusgroup="tablist">
        <div role="list">
          <span tabindex="0" id="child" role="listitem">Item</span>
        </div>
      </div>)HTML");
  const AXObject* child = GetAXObjectByElementId("child");
  ASSERT_NE(nullptr, child);
  // Explicit author role should not be overridden by implied mapping.
  EXPECT_EQ(ax::mojom::Role::kListItem,
            child->ComputeFinalRoleForSerialization());
}

TEST_F(AccessibilityTest, FocusgroupItemNativeSemanticsPreserved) {
  SetBodyInnerHTML(R"HTML(
      <div id="fg" focusgroup="radiogroup">
        <a href="#" id="child">Link</a>
      </div>)HTML");
  const AXObject* child = GetAXObjectByElementId("child");
  ASSERT_NE(nullptr, child);
  // Native link semantics should remain, not replaced by radio.
  EXPECT_EQ(ax::mojom::Role::kLink, child->ComputeFinalRoleForSerialization());
}

TEST_F(AccessibilityTest, FocusgroupButtonChildInferredRoleTablist) {
  SetBodyInnerHTML(R"HTML(
      <div id="fg" focusgroup="tablist">
        <button id="child">Tab</button>
      </div>)HTML");
  const AXObject* child = GetAXObjectByElementId("child");
  ASSERT_NE(nullptr, child);
  // Button inside tablist should be inferred as tab.
  EXPECT_EQ(ax::mojom::Role::kTab, child->ComputeFinalRoleForSerialization());
}

TEST_F(AccessibilityTest, FocusgroupButtonChildInferredRoleRadiogroup) {
  SetBodyInnerHTML(R"HTML(
      <div id="fg" focusgroup="radiogroup">
        <button id="child">Radio</button>
      </div>)HTML");
  const AXObject* child = GetAXObjectByElementId("child");
  ASSERT_NE(nullptr, child);
  // Button inside radiogroup should be inferred as radio.
  EXPECT_EQ(ax::mojom::Role::kRadioButton,
            child->ComputeFinalRoleForSerialization());
}

TEST_F(AccessibilityTest, FocusgroupButtonChildInferredRoleMenu) {
  SetBodyInnerHTML(R"HTML(
      <div id="fg" focusgroup="menu">
        <button id="child">Menu Item</button>
      </div>)HTML");
  const AXObject* child = GetAXObjectByElementId("child");
  ASSERT_NE(nullptr, child);
  // Button inside menu should be inferred as menuitem.
  EXPECT_EQ(ax::mojom::Role::kMenuItem,
            child->ComputeFinalRoleForSerialization());
}

TEST_F(AccessibilityTest, FocusgroupPopupButtonChildInferredRoleMenu) {
  SetBodyInnerHTML(R"HTML(
      <div id="fg" focusgroup="menu">
        <button id="child" aria-haspopup="menu">Submenu</button>
      </div>)HTML");
  const AXObject* child = GetAXObjectByElementId("child");
  ASSERT_NE(nullptr, child);
  // Popup button inside menu should be inferred as menuitem.
  EXPECT_EQ(ax::mojom::Role::kMenuItem,
            child->ComputeFinalRoleForSerialization());
}

TEST_F(AccessibilityTest, FocusgroupPopupButtonChildInferredRoleMenubar) {
  SetBodyInnerHTML(R"HTML(
      <div id="fg" focusgroup="menubar">
        <button id="child" aria-haspopup="menu">Submenu</button>
      </div>)HTML");
  const AXObject* child = GetAXObjectByElementId("child");
  ASSERT_NE(nullptr, child);
  // Popup button inside menubar should be inferred as menuitem.
  EXPECT_EQ(ax::mojom::Role::kMenuItem,
            child->ComputeFinalRoleForSerialization());
}

TEST_F(AccessibilityTest, FocusgroupPopupButtonChildInferredRoleTablist) {
  SetBodyInnerHTML(R"HTML(
      <div id="fg" focusgroup="tablist">
        <button id="child" aria-haspopup="menu">Tab with popup</button>
      </div>)HTML");
  const AXObject* child = GetAXObjectByElementId("child");
  ASSERT_NE(nullptr, child);
  // Popup button inside tablist should be inferred as tab.
  EXPECT_EQ(ax::mojom::Role::kTab, child->ComputeFinalRoleForSerialization());
}

TEST_F(AccessibilityTest, FocusgroupPopupButtonChildInferredRoleRadiogroup) {
  SetBodyInnerHTML(R"HTML(
      <div id="fg" focusgroup="radiogroup">
        <button id="child" aria-haspopup="menu">Radio with popup</button>
      </div>)HTML");
  const AXObject* child = GetAXObjectByElementId("child");
  ASSERT_NE(nullptr, child);
  // Popup button inside radiogroup should be inferred as radio.
  EXPECT_EQ(ax::mojom::Role::kRadioButton,
            child->ComputeFinalRoleForSerialization());
}

TEST_F(AccessibilityTest, FocusgroupPopupButtonLegacyHaspopupInferredRole) {
  SetBodyInnerHTML(R"HTML(
      <div id="fg" focusgroup="menubar">
        <button id="child" aria-haspopup="true">Submenu</button>
      </div>)HTML");
  const AXObject* child = GetAXObjectByElementId("child");
  ASSERT_NE(nullptr, child);
  // Popup button with legacy aria-haspopup="true" inside menubar should be
  // inferred as menuitem.
  EXPECT_EQ(ax::mojom::Role::kMenuItem,
            child->ComputeFinalRoleForSerialization());
}

TEST_F(AccessibilityTest, FocusgroupPopupButtonListboxHaspopupInferredRole) {
  SetBodyInnerHTML(R"HTML(
      <div id="fg" focusgroup="menubar">
        <button id="child" aria-haspopup="listbox">Options</button>
      </div>)HTML");
  const AXObject* child = GetAXObjectByElementId("child");
  ASSERT_NE(nullptr, child);
  // aria-haspopup="listbox" also produces kPopUpButton; should be inferred as
  // menuitem inside a menubar focusgroup.
  EXPECT_EQ(ax::mojom::Role::kMenuItem,
            child->ComputeFinalRoleForSerialization());
}

TEST_F(AccessibilityTest, FocusgroupPopupButtonDialogHaspopupInferredRole) {
  SetBodyInnerHTML(R"HTML(
      <div id="fg" focusgroup="menubar">
        <button id="child" aria-haspopup="dialog">Open Dialog</button>
      </div>)HTML");
  const AXObject* child = GetAXObjectByElementId("child");
  ASSERT_NE(nullptr, child);
  // aria-haspopup="dialog" produces kButton (not kPopUpButton) because screen
  // readers use the popup-button role as a cue to disable virtual buffer mode.
  // It should still be inferred as menuitem via the kButton branch.
  EXPECT_EQ(ax::mojom::Role::kMenuItem,
            child->ComputeFinalRoleForSerialization());
}

TEST_F(AccessibilityTest, FocusgroupPopupButtonExplicitRolePreserved) {
  SetBodyInnerHTML(R"HTML(
      <div id="fg" focusgroup="menubar">
        <div role="list">
          <button id="child" aria-haspopup="menu" role="listitem">List Item</button>
        </div>
      </div>)HTML");
  const AXObject* child = GetAXObjectByElementId("child");
  ASSERT_NE(nullptr, child);
  // Explicit author role on popup button should be preserved over inference.
  EXPECT_EQ(ax::mojom::Role::kListItem,
            child->ComputeFinalRoleForSerialization());
}

TEST_F(AccessibilityTest, FocusgroupToggleButtonRoleNotInferred) {
  SetBodyInnerHTML(R"HTML(
      <div id="fg" focusgroup="menu">
        <button id="child" aria-pressed="false">Bold</button>
      </div>)HTML");
  const AXObject* child = GetAXObjectByElementId("child");
  ASSERT_NE(nullptr, child);
  // Toggle button (aria-pressed) should NOT have its role inferred by a
  // focusgroup; aria-pressed declares explicit stateful semantics.
  EXPECT_EQ(ax::mojom::Role::kToggleButton,
            child->ComputeFinalRoleForSerialization());
}

TEST_F(AccessibilityTest, FocusgroupButtonExplicitRolePreserved) {
  SetBodyInnerHTML(R"HTML(
      <div id="fg" focusgroup="tablist">
        <div role="list">
          <button id="child" role="listitem">List Item</button>
        </div>
      </div>)HTML");
  const AXObject* child = GetAXObjectByElementId("child");
  ASSERT_NE(nullptr, child);
  // Explicit author role on button should be preserved over inference.
  EXPECT_EQ(ax::mojom::Role::kListItem,
            child->ComputeFinalRoleForSerialization());
}

TEST_F(AccessibilityTest, FocusgroupLinkNativeSemanticsPreserved) {
  SetBodyInnerHTML(R"HTML(
      <div id="fg" focusgroup="tablist">
        <a href="#" id="child">Link</a>
      </div>)HTML");
  const AXObject* child = GetAXObjectByElementId("child");
  ASSERT_NE(nullptr, child);
  // Native link semantics should be preserved, not replaced by tab.
  EXPECT_EQ(ax::mojom::Role::kLink, child->ComputeFinalRoleForSerialization());
}

TEST_F(AccessibilityTest, FocusgroupInputNativeSemanticsPreserved) {
  SetBodyInnerHTML(R"HTML(
      <div id="fg" focusgroup="tablist">
        <input id="child" type="text">
      </div>)HTML");
  const AXObject* child = GetAXObjectByElementId("child");
  ASSERT_NE(nullptr, child);
  // Native input semantics should be preserved, not replaced by tab.
  EXPECT_EQ(ax::mojom::Role::kTextField,
            child->ComputeFinalRoleForSerialization());
}

TEST_F(AccessibilityTest,
       TextOffsetInFormattingContextWithCSSGeneratedContent) {
  SetBodyInnerHTML(R"HTML(
      <style>
        q::before {
          content: "<";
          color: blue;
        }
        q::after {
          content: ">";
          color: red;
        }
      </style>
      <p>
        Before <q id="css-generated">CSS generated</q> after.
      </p>)HTML");

  const AXObject* ax_css_generated = GetAXObjectByElementId("css-generated");
  ASSERT_NE(nullptr, ax_css_generated);
  ASSERT_EQ(ax::mojom::Role::kGenericContainer, ax_css_generated->RoleValue());
  // After white space is compressed, the word "before" plus a single white
  // space is of length 7.
  EXPECT_EQ(7, ax_css_generated->TextOffsetInFormattingContext(0));
  EXPECT_EQ(8, ax_css_generated->TextOffsetInFormattingContext(1));
}

TEST_F(AccessibilityTest, ScrollButtonAccessibilityRole) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #carousel {
      scroll-marker-group: after;

      &::scroll-button(inline-start) {
        content: '<';
      }
      &::scroll-button(inline-end) {
        content: '>' / 'next';
      }
    }
    </style>

    <div id=carousel>
      <div>One</div>
      <div>Two</div>
    </div>)HTML");

  const AXObject* left_button =
      GetAXObjectByElementId("carousel", kPseudoIdScrollButtonInlineStart);
  ASSERT_NE(nullptr, left_button);
  ASSERT_EQ(ax::mojom::Role::kButton, left_button->RoleValue());

  const AXObject* right_button =
      GetAXObjectByElementId("carousel", kPseudoIdScrollButtonInlineEnd);
  ASSERT_NE(nullptr, right_button);
  ASSERT_EQ(ax::mojom::Role::kButton, right_button->RoleValue());
}

TEST_F(AccessibilityTest, ScrollButtonAndMarkerGroupParent) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #carousel {
      scroll-marker-group: after;
      overflow: scroll;

      &::scroll-button(inline-start) {
        content: '<';
      }
      & > .item {
        &::scroll-marker {
          content: '';
        }
      }
    }
    </style>

    <div id=wrapper>
      <div id=carousel>
        <div class=item>One</div>
        <div class=item>Two</div>
      </div>
    </div>)HTML");

  const AXObject* wrapper = GetAXObjectByElementId("wrapper");
  ASSERT_NE(nullptr, wrapper);

  // Check that button's parent is wrapper.
  const AXObject* button =
      GetAXObjectByElementId("carousel", kPseudoIdScrollButtonInlineStart);
  ASSERT_NE(nullptr, button);

  const Node* button_parent = AXObject::GetParentNodeForComputeParent(
      button->AXObjectCache(), button->GetNode());
  EXPECT_EQ(button_parent, wrapper->GetNode());

  // Check that marker group's parent is wrapper.
  const AXObject* marker_group =
      GetAXObjectByElementId("carousel", kPseudoIdScrollMarkerGroupAfter);
  ASSERT_NE(nullptr, marker_group);

  const Node* marker_group_parent = AXObject::GetParentNodeForComputeParent(
      marker_group->AXObjectCache(), marker_group->GetNode());
  EXPECT_EQ(marker_group_parent, wrapper->GetNode());
}

TEST_F(AccessibilityTest, ScrollMarkerGroupModeChangeUpdatesRoles) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #carousel {
      scroll-marker-group: before tabs;
      overflow: scroll;
    }
    #item::scroll-marker {
      content: '';
    }
    </style>
    <div id=carousel><div id=item>One</div></div>)HTML");

  auto expect_roles = [&](ax::mojom::Role group_role,
                          ax::mojom::Role marker_role,
                          ax::mojom::Role item_role) {
    UpdateAllLifecyclePhasesForTest();
    const AXObject* group =
        GetAXObjectByElementId("carousel", kPseudoIdScrollMarkerGroupBefore);
    const AXObject* marker =
        GetAXObjectByElementId("item", kPseudoIdScrollMarker);
    const AXObject* item = GetAXObjectByElementId("item");
    ASSERT_NE(nullptr, group);
    ASSERT_NE(nullptr, marker);
    ASSERT_NE(nullptr, item);
    EXPECT_EQ(group_role, group->RoleValue());
    EXPECT_EQ(marker_role, marker->RoleValue());
    EXPECT_EQ(item_role, item->RoleValue());
  };

  Element* carousel = GetElementById("carousel");
  expect_roles(ax::mojom::Role::kTabList, ax::mojom::Role::kTab,
               ax::mojom::Role::kTabPanel);

  carousel->SetInlineStyleProperty(CSSPropertyID::kScrollMarkerGroup,
                                   "before links");
  expect_roles(ax::mojom::Role::kNavigation, ax::mojom::Role::kLink,
               ax::mojom::Role::kGenericContainer);

  carousel->SetInlineStyleProperty(CSSPropertyID::kScrollMarkerGroup,
                                   "before tabs");
  expect_roles(ax::mojom::Role::kTabList, ax::mojom::Role::kTab,
               ax::mojom::Role::kTabPanel);
}

TEST_F(AccessibilityTest, ScrollMarkerGroupScrollContainerChangeUpdatesRoles) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #outer {
      scroll-marker-group: before tabs;
    }
    #inner {
      scroll-marker-group: before links;
    }
    #item::scroll-marker {
      content: '';
    }
    </style>
    <div id=outer><div id=inner><div id=item>One</div></div></div>)HTML");

  auto expect_no_markers = [&]() {
    EXPECT_EQ(nullptr, GetAXObjectByElementId(
                           "outer", kPseudoIdScrollMarkerGroupBefore));
    EXPECT_EQ(nullptr, GetAXObjectByElementId("item", kPseudoIdScrollMarker));
    const AXObject* item = GetAXObjectByElementId("item");
    ASSERT_NE(nullptr, item);
    EXPECT_EQ(ax::mojom::Role::kGenericContainer, item->RoleValue());
  };
  auto expect_marker_in = [&](const char* group_id, ax::mojom::Role group_role,
                              ax::mojom::Role marker_role,
                              ax::mojom::Role item_role) {
    const AXObject* group =
        GetAXObjectByElementId(group_id, kPseudoIdScrollMarkerGroupBefore);
    const AXObject* marker =
        GetAXObjectByElementId("item", kPseudoIdScrollMarker);
    const AXObject* item = GetAXObjectByElementId("item");
    ASSERT_NE(nullptr, group);
    ASSERT_NE(nullptr, marker);
    ASSERT_NE(nullptr, item);
    EXPECT_EQ(group, marker->ParentObject());
    EXPECT_EQ(group_role, group->RoleValue());
    EXPECT_EQ(marker_role, marker->RoleValue());
    EXPECT_EQ(item_role, item->RoleValue());
  };

  Element* outer = GetElementById("outer");
  Element* inner = GetElementById("inner");
  expect_no_markers();

  // Make #outer a scroll container.
  outer->SetInlineStyleProperty(CSSPropertyID::kOverflow, CSSValueID::kAuto);
  UpdateAllLifecyclePhasesForTest();
  expect_marker_in("outer", ax::mojom::Role::kTabList, ax::mojom::Role::kTab,
                   ax::mojom::Role::kTabPanel);

  // Make #inner a scroll container. #item's marker moves to #inner's group.
  inner->SetInlineStyleProperty(CSSPropertyID::kOverflow, CSSValueID::kAuto);
  UpdateAllLifecyclePhasesForTest();
  expect_marker_in("inner", ax::mojom::Role::kNavigation,
                   ax::mojom::Role::kLink, ax::mojom::Role::kGenericContainer);

  // Make #inner no longer a scroll container. #item's marker moves back.
  inner->SetInlineStyleProperty(CSSPropertyID::kOverflow, CSSValueID::kVisible);
  UpdateAllLifecyclePhasesForTest();
  expect_marker_in("outer", ax::mojom::Role::kTabList, ax::mojom::Role::kTab,
                   ax::mojom::Role::kTabPanel);

  // Make #outer no longer a scroll container.
  outer->SetInlineStyleProperty(CSSPropertyID::kOverflow, CSSValueID::kVisible);
  UpdateAllLifecyclePhasesForTest();
  expect_no_markers();
}

TEST_F(AccessibilityTest,
       TreeItemWithAriaCheckedShouldNotHaveImplicitAriaSelected) {
  SetBodyInnerHTML(R"HTML(
      <div role="tree" aria-multiselectable="true">
        <button role="treeitem" aria-checked="true" id="item1">Item 1</button>
        <button role="treeitem" aria-checked="false" id="item2">Item 2</button>
      </div>)HTML");

  const AXObject* item1 = GetAXObjectByElementId("item1");
  ASSERT_NE(nullptr, item1);
  EXPECT_EQ(ax::mojom::Role::kTreeItem, item1->RoleValue());
  // When aria-checked is present and tree is multiselectable,
  // implicit aria-selected should NOT be provided per spec.
  EXPECT_EQ(kSelectedStateUndefined, item1->IsSelected());

  const AXObject* item2 = GetAXObjectByElementId("item2");
  ASSERT_NE(nullptr, item2);
  EXPECT_EQ(ax::mojom::Role::kTreeItem, item2->RoleValue());
  EXPECT_EQ(kSelectedStateUndefined, item2->IsSelected());
}

TEST_F(AccessibilityTest,
       SingleSelectTreeWithAriaCheckedShouldNotHaveImplicitAriaSelected) {
  SetBodyInnerHTML(R"HTML(
      <div role="tree">
        <button role="treeitem" aria-checked="true" id="item1">Item 1</button>
        <button role="treeitem" aria-checked="false" id="item2">Item 2</button>
      </div>)HTML");

  const AXObject* item1 = GetAXObjectByElementId("item1");
  ASSERT_NE(nullptr, item1);
  EXPECT_EQ(ax::mojom::Role::kTreeItem, item1->RoleValue());
  // When aria-checked is present on any item, implicit aria-selected
  // should NOT be provided for any items per spec.
  EXPECT_EQ(kSelectedStateUndefined, item1->IsSelected());

  const AXObject* item2 = GetAXObjectByElementId("item2");
  ASSERT_NE(nullptr, item2);
  EXPECT_EQ(ax::mojom::Role::kTreeItem, item2->RoleValue());
  EXPECT_EQ(kSelectedStateUndefined, item2->IsSelected());
}

TEST_F(AccessibilityTest,
       MultiSelectTreeWithoutAriaCheckedShouldNotHaveImplicitAriaSelected) {
  SetBodyInnerHTML(R"HTML(
      <div role="tree" aria-multiselectable="true">
        <button role="treeitem" id="item1">Item 1</button>
        <button role="treeitem" id="item2">Item 2</button>
      </div>)HTML");

  const AXObject* item1 = GetAXObjectByElementId("item1");
  ASSERT_NE(nullptr, item1);
  EXPECT_EQ(ax::mojom::Role::kTreeItem, item1->RoleValue());
  // Multiselectable containers should not provide implicit aria-selected.
  EXPECT_EQ(kSelectedStateUndefined, item1->IsSelected());

  const AXObject* item2 = GetAXObjectByElementId("item2");
  ASSERT_NE(nullptr, item2);
  EXPECT_EQ(ax::mojom::Role::kTreeItem, item2->RoleValue());
  EXPECT_EQ(kSelectedStateUndefined, item2->IsSelected());
}

class AccessibilityChildFrameTest : public AccessibilityTest {
 public:
  AccessibilityChildFrameTest()
      : AccessibilityTest(MakeGarbageCollected<SingleChildLocalFrameClient>()) {
  }
};

// Regression test for crbug.com/440841515: an <iframe role="heading"> must stay
// an embedding element across role recomputation, so SerializeChildTreeID()
// keeps treating it as a child-tree owner.
TEST_F(AccessibilityChildFrameTest,
       IframeWithAriaHeadingRoleStaysEmbeddingElement) {
  GetDocument().SetBaseURLOverride(KURL("http://test.com"));
  SetBodyInnerHTML(R"HTML(
      <iframe id="frame" role="heading" src="http://test.com"></iframe>)HTML");
  SetChildFrameHTML("<!DOCTYPE html><body></body>");
  UpdateAllLifecyclePhasesForTest();
  GetAXObjectCache().UpdateAXForAllDocuments();

  AXObject* ax_frame = GetAXObjectByElementId("frame");
  ASSERT_NE(nullptr, ax_frame);
  EXPECT_EQ(ax::mojom::Role::kHeading, ax_frame->RoleValue());
  EXPECT_TRUE(ax_frame->IsEmbeddingElement());

  // A second role computation must preserve the native role.
  ax_frame->UpdateRole();
  EXPECT_EQ(ax::mojom::Role::kHeading, ax_frame->RoleValue());
  EXPECT_TRUE(ax_frame->IsEmbeddingElement());
}

}  // namespace test

TEST_F(AccessibilityTest, RadioButtonsInGroupInTableRows) {
  SetBodyInnerHTML(R"HTML(
      <table>
        <tr>
          <th>Question</th>
          <th id="a1">1</th><th id="a2">2</th><th id="a3">3</th><th id="a4">4</th><th id="a5">5</th><th id="a6">No Answer</th>
        </tr>
        <tr>
          <th id="q1">Question 1?</th>
          <td><input aria-labelledby="a1" aria-describedby="q1" type="radio" name="1q" id="r1_1" /></td>
          <td><input aria-labelledby="a2" aria-describedby="q1" type="radio" name="1q" id="r1_2" /></td>
          <td><input aria-labelledby="a3" aria-describedby="q1" type="radio" name="1q" id="r1_3" /></td>
          <td><input aria-labelledby="a4" aria-describedby="q1" type="radio" name="1q" id="r1_4" /></td>
          <td><input aria-labelledby="a5" aria-describedby="q1" type="radio" name="1q" id="r1_5" /></td>
          <td><input aria-labelledby="a6" aria-describedby="q1" type="radio" name="1q" id="r1_6" /></td>
        </tr>
        <tr>
          <th id="q2">Question 2?</th>
          <td><input aria-labelledby="a1" aria-describedby="q2" type="radio" name="2q" id="r2_1" /></td>
          <td><input aria-labelledby="a2" aria-describedby="q2" type="radio" name="2q" id="r2_2" /></td>
          <td><input aria-labelledby="a3" aria-describedby="q3" type="radio" name="2q" id="r2_3" /></td>
          <td><input aria-labelledby="a4" aria-describedby="q2" type="radio" name="2q" id="r2_4" /></td>
          <td><input aria-labelledby="a5" aria-describedby="q2" type="radio" name="2q" id="r2_5" /></td>
          <td><input aria-labelledby="a6" aria-describedby="q2" type="radio" name="2q" id="r2_6" /></td>
        </tr>
      </table>
  )HTML");

  const AXObject* r1_1 = GetAXObjectByElementId("r1_1");
  ASSERT_NE(nullptr, r1_1);
  while (r1_1 && r1_1->RoleValue() != ax::mojom::Role::kRadioButton) {
    r1_1 = r1_1->FirstChildIncludingIgnored();
  }
  ASSERT_NE(nullptr, r1_1);
  EXPECT_EQ(ax::mojom::Role::kRadioButton, r1_1->RoleValue());

  const AXNodeObject* r1_1_node = To<AXNodeObject>(r1_1);
  AXObject::AXObjectVector group = r1_1_node->RadioButtonsInGroup();
  EXPECT_EQ(6u, group.size());

  ui::AXNodeData node_data;
  GetAXObjectCache().Freeze();
  r1_1->Serialize(&node_data, ui::kAXModeComplete);
  GetAXObjectCache().Thaw();
  // SetSize is not computed for radio buttons in AXNodeObject::SetSize unless
  // aria-setsize is present. It is computed in the browser process using
  // kRadioGroupIds.
  EXPECT_EQ(0, node_data.GetIntAttribute(ax::mojom::IntAttribute::kSetSize));

  base::span<const int32_t> radio_group_ids = node_data.GetIntListAttribute(
      ax::mojom::IntListAttribute::kRadioGroupIds);
  EXPECT_EQ(6u, radio_group_ids.size());
}

// ARIA (role=radio/radiogroup) radio buttons need not be direct siblings of
// one another: RadioButtonsInGroup() walks up to the nearest enclosing
// radiogroup ancestor, then collects role=radio descendants without crossing
// into a nested radiogroup's own boundary.
TEST_F(AccessibilityTest, AriaRadioButtonsInGroupNotCrossingNestedRadiogroups) {
  SetBodyInnerHTML(R"HTML(
      <div id="outer" role="radiogroup">
        <div role="radio" id="r1"></div>
        <div id="wrapper">
          <div role="radio" id="r2"></div>
        </div>
        <div role="radiogroup" id="inner">
          <div role="radio" id="r3"></div>
        </div>
      </div>
  )HTML");

  const AXObject* r1 = GetAXObjectByElementId("r1");
  ASSERT_NE(nullptr, r1);
  ASSERT_EQ(ax::mojom::Role::kRadioButton, r1->RoleValue());
  ScopedFreezeAXCache freeze(GetAXObjectCache());
  AXObject::AXObjectVector outer_group =
      To<AXNodeObject>(r1)->RadioButtonsInGroup();
  EXPECT_EQ(2u, outer_group.size());

  const AXObject* r3 = GetAXObjectByElementId("r3");
  ASSERT_NE(nullptr, r3);
  AXObject::AXObjectVector inner_group =
      To<AXNodeObject>(r3)->RadioButtonsInGroup();
  EXPECT_EQ(1u, inner_group.size());
}

// Regression test for crbug.com/501371770. Verifies that an aria-owned element
// is not pruned via RemoveSubtree while its own AddChildren() is in progress.
// The exact crash requires a deeply nested cascade during tree building (found
// by ClusterFuzz) that is difficult to reproduce in a unit test. This test
// exercises the broader scenario: dynamic aria-owns removal triggers tree
// rebuilding that includes the RestoreParentOrPrune path.
TEST_F(AccessibilityTest, NoDetachDuringAddChildrenViaAriaOwns) {
  SetBodyInnerHTML(R"HTML(
    <div id="owner" aria-owns="target">Owner</div>
    <ul id="list">
      <li id="target">
        <span>Item text</span>
      </li>
    </ul>
  )HTML");

  // Build the initial tree.
  GetAXRootObject();
  GetAXObjectCache().UpdateAXForAllDocuments();

  const AXObject* target = GetAXObjectByElementId("target");
  ASSERT_NE(nullptr, target);
  EXPECT_FALSE(target->IsDetached());

  // Remove the owner, which will trigger un-owning the target and
  // RestoreParentOrPrune logic.
  Element* owner = GetElementById("owner");
  ASSERT_NE(nullptr, owner);
  owner->remove();
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
  GetAXObjectCache().UpdateAXForAllDocuments();

  // The target should still exist, parented under its natural <ul> parent.
  target = GetAXObjectByElementId("target");
  ASSERT_NE(nullptr, target);
  EXPECT_FALSE(target->IsDetached());
}

// Regression test for crbug.com/495481395. Verifies that content inside an SVG
// foreignObject (including text and image alt text) contributes to an ancestor
// button's accessible name calculation when computed recursively.
TEST_F(AccessibilityTest, ButtonWithSVGForeignObject) {
  SetBodyInnerHTML(R"HTML(
    <button id="btn-text">
      <svg>
        <foreignObject>
          <div>
            <span>Promo Headline</span>
            <p>Offer details</p>
          </div>
        </foreignObject>
      </svg>
    </button>
    <button id="btn-img">
      <svg>
        <foreignObject>
          <div>
            <img alt="Brand Logo" src="logo.png">
            <span>Special Deal</span>
          </div>
        </foreignObject>
      </svg>
    </button>
    <svg id="standalone-svg">
      <foreignObject>
        <div><span>Inner text</span></div>
      </foreignObject>
    </svg>
    <button id="btn-svg-title">
      <svg>
        <title>SVG Title Override</title>
        <foreignObject>
          <div><span>Inner text</span></div>
        </foreignObject>
      </svg>
    </button>
  )HTML");

  const AXObject* btn_text = GetAXObjectByElementId("btn-text");
  ASSERT_NE(nullptr, btn_text);
  EXPECT_EQ("Promo Headline Offer details", btn_text->ComputedName());

  const AXObject* btn_img = GetAXObjectByElementId("btn-img");
  ASSERT_NE(nullptr, btn_img);
  EXPECT_EQ("Brand Logo Special Deal", btn_img->ComputedName());

  // Standalone SVG without title or aria-label should not compute name from
  // contents.
  const AXObject* standalone_svg = GetAXObjectByElementId("standalone-svg");
  ASSERT_NE(nullptr, standalone_svg);
  EXPECT_EQ("", standalone_svg->ComputedName());

  // Explicit title on SVG takes precedence.
  const AXObject* btn_svg_title = GetAXObjectByElementId("btn-svg-title");
  ASSERT_NE(nullptr, btn_svg_title);
  EXPECT_EQ("SVG Title Override", btn_svg_title->ComputedName());
}

TEST_F(AccessibilityTest, UnlabeledCanvasIgnoredState) {
  // 1. When kAccessibilityCanvas is disabled, an unlabeled canvas without an id
  // attribute is ignored as uninteresting.
  {
    GetDocument().GetSettings()->SetScriptEnabled(true);
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(::features::kAccessibilityCanvas);

    SetBodyInnerHTML(R"HTML(
      <canvas width="300" height="150"></canvas>
      <canvas width="1" height="1"></canvas>
    )HTML");

    auto* canvases = GetDocument().QuerySelectorAll(AtomicString("canvas"));
    ASSERT_EQ(2u, canvases->length());

    const AXObject* ax_canvas = GetAXObject(*canvases->item(0));
    ASSERT_NE(nullptr, ax_canvas);
    EXPECT_TRUE(ax_canvas->IsIgnored());

    const AXObject* ax_canvas_1x1 = GetAXObject(*canvases->item(1));
    ASSERT_NE(nullptr, ax_canvas_1x1);
    EXPECT_TRUE(ax_canvas_1x1->IsIgnored());
  }

  // 2. When kAccessibilityCanvas is enabled, visible rendered canvases meeting
  // the minimum size threshold (>= 10x10 CSS pixels) are included in the
  // accessibility tree even without an id attribute, while sub-10px, hidden,
  // or presentational canvases remain ignored.
  {
    GetDocument().GetSettings()->SetScriptEnabled(true);
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(::features::kAccessibilityCanvas);

    SetBodyInnerHTML(R"HTML(
      <canvas width="300" height="150"></canvas>
      <canvas width="10" height="10"></canvas>
      <canvas width="9" height="9"></canvas>
      <canvas width="10" height="9"></canvas>
      <canvas width="9" height="10"></canvas>
      <canvas width="500" height="500" style="width: 5px; height: 5px;"></canvas>
      <canvas width="5" height="5"></canvas>
      <canvas width="1" height="1"></canvas>
      <canvas style="display:none;" width="300" height="150"></canvas>
      <canvas style="visibility:hidden;" width="300" height="150"></canvas>
      <canvas aria-hidden="true" width="300" height="150"></canvas>
      <canvas role="presentation" width="300" height="150"></canvas>
    )HTML");

    auto* canvases = GetDocument().QuerySelectorAll(AtomicString("canvas"));
    ASSERT_EQ(12u, canvases->length());

    // An unlabeled canvas >= 10x10 is NOT ignored when the feature is enabled.
    const AXObject* ax_canvas_valid = GetAXObject(*canvases->item(0));
    ASSERT_NE(nullptr, ax_canvas_valid);
    EXPECT_FALSE(ax_canvas_valid->IsIgnored());

    // A 10x10 canvas meets the minimum threshold and is NOT ignored.
    const AXObject* ax_canvas_10x10 = GetAXObject(*canvases->item(1));
    ASSERT_NE(nullptr, ax_canvas_10x10);
    EXPECT_FALSE(ax_canvas_10x10->IsIgnored());

    // Canvases smaller than 10 CSS pixels in either dimension are ignored.
    const AXObject* ax_canvas_9x9 = GetAXObject(*canvases->item(2));
    ASSERT_NE(nullptr, ax_canvas_9x9);
    EXPECT_TRUE(ax_canvas_9x9->IsIgnored());

    const AXObject* ax_canvas_10x9 = GetAXObject(*canvases->item(3));
    ASSERT_NE(nullptr, ax_canvas_10x9);
    EXPECT_TRUE(ax_canvas_10x9->IsIgnored());

    const AXObject* ax_canvas_9x10 = GetAXObject(*canvases->item(4));
    ASSERT_NE(nullptr, ax_canvas_9x10);
    EXPECT_TRUE(ax_canvas_9x10->IsIgnored());

    // A canvas with large buffer dimensions but styled layout size < 10x10 is
    // ignored.
    const AXObject* ax_canvas_styled_5x5 = GetAXObject(*canvases->item(5));
    ASSERT_NE(nullptr, ax_canvas_styled_5x5);
    EXPECT_TRUE(ax_canvas_styled_5x5->IsIgnored());

    const AXObject* ax_canvas_5x5 = GetAXObject(*canvases->item(6));
    ASSERT_NE(nullptr, ax_canvas_5x5);
    EXPECT_TRUE(ax_canvas_5x5->IsIgnored());

    // A 1x1 canvas is ignored as presentational.
    const AXObject* ax_canvas_1x1 = GetAXObject(*canvases->item(7));
    ASSERT_NE(nullptr, ax_canvas_1x1);
    EXPECT_TRUE(ax_canvas_1x1->IsIgnored());

    // A display:none canvas is ignored.
    const AXObject* ax_canvas_none = GetAXObject(*canvases->item(8));
    ASSERT_NE(nullptr, ax_canvas_none);
    EXPECT_TRUE(ax_canvas_none->IsIgnored());

    // A visibility:hidden canvas is ignored.
    const AXObject* ax_canvas_hidden = GetAXObject(*canvases->item(9));
    ASSERT_NE(nullptr, ax_canvas_hidden);
    EXPECT_TRUE(ax_canvas_hidden->IsIgnored());

    // An aria-hidden="true" canvas is ignored.
    const AXObject* ax_canvas_aria_hidden = GetAXObject(*canvases->item(10));
    ASSERT_NE(nullptr, ax_canvas_aria_hidden);
    EXPECT_TRUE(ax_canvas_aria_hidden->IsIgnored());

    // A role="presentation" canvas is ignored.
    const AXObject* ax_canvas_presentation = GetAXObject(*canvases->item(11));
    ASSERT_NE(nullptr, ax_canvas_presentation);
    EXPECT_TRUE(ax_canvas_presentation->IsIgnored());
  }
}

TEST_F(AccessibilityTest, NativeSliderWithAriaRolePreservesSliderSemantics) {
  SetBodyInnerHTML(R"HTML(<input id="slider" type="range" role="status">)HTML");

  const AXObject* ax_slider = GetAXObjectByElementId("slider");
  ASSERT_NE(nullptr, ax_slider);
  ASSERT_NE(nullptr, ax_slider->GetLayoutObject());
  EXPECT_TRUE(ax_slider->IsSlider());
  EXPECT_EQ(kAccessibilityOrientationHorizontal, ax_slider->Orientation());
}

TEST_F(AccessibilityTest, NativeSliderOrientationIgnoresAriaOrientation) {
  SetBodyInnerHTML(
      R"HTML(<input id="slider" type="range" aria-orientation="vertical">)HTML");

  const AXObject* ax_slider = GetAXObjectByElementId("slider");
  ASSERT_NE(nullptr, ax_slider);
  ASSERT_NE(nullptr, ax_slider->GetLayoutObject());
  EXPECT_EQ(kAccessibilityOrientationHorizontal, ax_slider->Orientation());
}

TEST_F(AccessibilityTest, ProgressIndicatorAriaValueNowIsUnclamped) {
  SetBodyInnerHTML(
      R"HTML(<progress id="prog" aria-valuenow="50"></progress>)HTML");

  const AXObject* ax_prog = GetAXObjectByElementId("prog");
  ASSERT_NE(nullptr, ax_prog);
  ASSERT_NE(nullptr, ax_prog->GetLayoutObject());
  float value = 0.0f;
  EXPECT_TRUE(ax_prog->ValueForRange(&value));
  EXPECT_FLOAT_EQ(50.0f, value);
}

TEST_F(AccessibilityTest, LayoutlessProgressAndSliderUseNodeOnlyBehavior) {
  // Script is required to create a real LayoutHTMLCanvas so its fallback
  // children are layoutless node-only AXNodeObjects.
  GetDocument().GetSettings()->SetScriptEnabled(true);
  SetBodyInnerHTML(R"HTML(
      <canvas width="300" height="300">
        <progress id="prog" value="0.3"></progress>
        <input id="slider" type="range" role="status">
      </canvas>
  )HTML");

  const AXObject* ax_prog = GetAXObjectByElementId("prog");
  ASSERT_NE(nullptr, ax_prog);
  ASSERT_EQ(nullptr, ax_prog->GetLayoutObject());
  float unused_value = -1.0f;
  EXPECT_FALSE(ax_prog->ValueForRange(&unused_value));
  float max_value = 0.0f;
  EXPECT_TRUE(ax_prog->MaxValueForRange(&max_value));
  EXPECT_FLOAT_EQ(100.0f, max_value);

  const AXObject* ax_slider = GetAXObjectByElementId("slider");
  ASSERT_NE(nullptr, ax_slider);
  ASSERT_EQ(nullptr, ax_slider->GetLayoutObject());
  EXPECT_FALSE(ax_slider->IsSlider());
}

}  // namespace blink
