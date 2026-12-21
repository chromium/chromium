// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/css/resolver/style_resolver.h"

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/frame/user_activation_notification_type.mojom-blink.h"
#include "third_party/blink/public/web/web_print_page_description.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_cssnumericvalue_double.h"
#include "third_party/blink/renderer/core/animation/animation_test_helpers.h"
#include "third_party/blink/renderer/core/animation/document_timeline.h"
#include "third_party/blink/renderer/core/animation/element_animations.h"
#include "third_party/blink/renderer/core/css/active_style_sheets.h"
#include "third_party/blink/renderer/core/css/cascade_layer_map.h"
#include "third_party/blink/renderer/core/css/css_flip_revert_value.h"
#include "third_party/blink/renderer/core/css/css_image_set_value.h"
#include "third_party/blink/renderer/core/css/css_image_value.h"
#include "third_party/blink/renderer/core/css/css_selector.h"
#include "third_party/blink/renderer/core/css/css_style_declaration.h"
#include "third_party/blink/renderer/core/css/css_test_helpers.h"
#include "third_party/blink/renderer/core/css/css_value_list.h"
#include "third_party/blink/renderer/core/css/media_feature_names.h"
#include "third_party/blink/renderer/core/css/out_of_flow_data.h"
#include "third_party/blink/renderer/core/css/parser/css_parser_local_context.h"
#include "third_party/blink/renderer/core/css/post_style_update_scope.h"
#include "third_party/blink/renderer/core/css/properties/computed_style_utils.h"
#include "third_party/blink/renderer/core/css/properties/css_property_ref.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/css/resolver/scoped_style_resolver.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver_state.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver_stats.h"
#include "third_party/blink/renderer/core/css/style_change_reason.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/css/style_scope_data.h"
#include "third_party/blink/renderer/core/css/style_sheet_contents.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/dom_node_ids.h"
#include "third_party/blink/renderer/core/dom/dom_token_list.h"
#include "third_party/blink/renderer/core/dom/pseudo_element.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/dom/text.h"
#include "third_party/blink/renderer/core/execution_context/security_context.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/fullscreen/fullscreen.h"
#include "third_party/blink/renderer/core/highlight/highlight.h"
#include "third_party/blink/renderer/core/highlight/highlight_pseudo_element.h"
#include "third_party/blink/renderer/core/highlight/highlight_registry.h"
#include "third_party/blink/renderer/core/html/html_dialog_element.h"
#include "third_party/blink/renderer/core/html/html_style_element.h"
#include "third_party/blink/renderer/core/layout/anchor_evaluator_impl.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/page/focus_controller.h"
#include "third_party/blink/renderer/core/style/anchor_specifier_value.h"
#include "third_party/blink/renderer/core/style/computed_style_constants.h"
#include "third_party/blink/renderer/core/testing/color_scheme_helper.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/geometry/calculation_value.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/text/format.h"

namespace blink {

using animation_test_helpers::CreateSimpleKeyframeEffectForTest;

class StyleResolverTest : public PageTestBase {
 protected:
  const ComputedStyle* StyleForId(
      const char* id,
      StyleRecalcContext style_recalc_context = {}) {
    Element* element = GetElementById(id);
    style_recalc_context.old_style = element->GetComputedStyle();
    const auto* style = GetStyleEngine().GetStyleResolver().ResolveStyle(
        element, style_recalc_context);
    DCHECK(style);
    return style;
  }

  String ComputedValue(String name, const ComputedStyle& style) {
    AtomicString atomic_name(name);
    CSSPropertyRef ref(&atomic_name, GetDocument());
    DCHECK(ref.IsValid());
    return ref.GetProperty()
        .CSSValueFromComputedStyle(style, nullptr, false,
                                   CSSValuePhase::kComputedValue)
        ->CssText();
  }

  void MatchAllRules(StyleResolverState& state,
                     ElementRuleCollector& collector) {
    GetDocument().GetStyleEngine().GetStyleResolver().MatchAllRules(
        state, collector, false /* include_smil_properties */);
  }

  MatchedPropertiesVector MatchedAuthorProperties(Document& document,
                                                  Element& element) {
    StyleResolverState state(GetDocument(), element);
    SelectorFilter filter;
    MatchResult match_result;
    ElementRuleCollector collector(state.ElementContext(), StyleRecalcContext(),
                                   filter, match_result,
                                   EInsideLink::kNotInsideLink);
    MatchAllRules(state, collector);

    MatchedPropertiesVector matched_properties =
        match_result.GetMatchedProperties();
    EraseIf(matched_properties,
            [](const MatchedProperties& matched_properties) {
              return matched_properties.data_.origin != CascadeOrigin::kAuthor;
            });
    return matched_properties;
  }

  bool IsUseCounted(mojom::WebFeature feature) {
    return GetDocument().IsUseCounted(feature);
  }

  // Access protected inset and sizing property getters
  const Length& GetTop(const ComputedStyle& style) const { return style.Top(); }
  const Length& GetBottom(const ComputedStyle& style) const {
    return style.Bottom();
  }
  const Length& GetLeft(const ComputedStyle& style) const {
    return style.Left();
  }
  const Length& GetRight(const ComputedStyle& style) const {
    return style.Right();
  }
  const Length& GetWidth(const ComputedStyle& style) const {
    return style.Width();
  }
  const Length& GetMinWidth(const ComputedStyle& style) const {
    return style.MinWidth();
  }
  const Length& GetMaxWidth(const ComputedStyle& style) const {
    return style.MaxWidth();
  }
  const Length& GetHeight(const ComputedStyle& style) const {
    return style.Height();
  }
  const Length& GetMinHeight(const ComputedStyle& style) const {
    return style.MinHeight();
  }
  const Length& GetMaxHeight(const ComputedStyle& style) const {
    return style.MaxHeight();
  }

  void UpdateStyleAndLayoutTreeForOutOfFlow(Element& element,
                                            AtomicString try_name) {
    ScopedCSSName* scoped_name =
        MakeGarbageCollected<ScopedCSSName>(try_name, &GetDocument());
    PositionTryFallback fallback(scoped_name, kNoTryTactics);
    GetStyleEngine().UpdateStyleAndLayoutTreeForOutOfFlow(
        element, &fallback, /*anchor_evaluator=*/nullptr,
        WritingDirectionMode(WritingMode::kHorizontalTb, TextDirection::kLtr));
  }

  size_t GetCurrentOldStylesCount() {
    return PostStyleUpdateScope::CurrentAnimationData()->old_styles_.size();
  }

  // Create unconnected RuleSets for each active stylesheet to observe
  // the side effects (which should be nothing).
  void CreateUnconnectedRuleSets(
      const ActiveStyleSheetVector& active_stylesheets) {
    for (const ActiveStyleSheet& active_stylesheet : active_stylesheets) {
      CSSStyleSheet* sheet = active_stylesheet.first.Get();
      ASSERT_TRUE(sheet);
      RuleSet* unconnected_ruleset =
          GetStyleEngine().CreateUnconnectedRuleSet(*sheet, /*mixins=*/{});
      ASSERT_TRUE(unconnected_ruleset);
    }
  }

  void SetInnerText(const char* selector, const char* text) {
    HTMLElement* element = DynamicTo<HTMLElement>(
        GetDocument().QuerySelector(AtomicString(selector)));
    DCHECK(element);
    element->setInnerText(text);
  }
};

class StyleResolverTestCQ : public StyleResolverTest {
 protected:
  StyleResolverTestCQ() = default;
};

TEST_F(StyleResolverTest, StyleForTextInDisplayNone) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <body style="display:none">Text</body>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  GetDocument().body()->EnsureComputedStyle();

  ASSERT_TRUE(GetDocument().body()->GetComputedStyle());
  EXPECT_TRUE(
      GetDocument().body()->GetComputedStyle()->IsEnsuredInDisplayNone());
  EXPECT_FALSE(GetStyleEngine().GetStyleResolver().StyleForText(
      To<Text>(GetDocument().body()->firstChild())));
}

TEST_F(StyleResolverTest, AnimationBaseComputedStyle) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      html { font-size: 10px; }
      body { font-size: 20px; }
      @keyframes fade { to { opacity: 0; }}
      #div { animation: fade 1s; }
    </style>
    <div id="div">Test</div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* div = GetElementById("div");
  ElementAnimations& animations = div->EnsureElementAnimations();
  animations.SetAnimationStyleChange(true);

  StyleResolver& resolver = GetStyleEngine().GetStyleResolver();
  StyleRecalcContext recalc_context;
  recalc_context.old_style = div->GetComputedStyle();
  const auto* style1 = resolver.ResolveStyle(div, recalc_context);
  ASSERT_TRUE(style1);
  EXPECT_EQ(20, style1->FontSize());
  ASSERT_TRUE(style1->GetBaseComputedStyle());
  EXPECT_EQ(20, style1->GetBaseComputedStyle()->FontSize());

  // Getting style with customized parent style should not affect previously
  // produced animation base computed style.
  const ComputedStyle* parent_style =
      GetDocument().documentElement()->GetComputedStyle();
  StyleRequest style_request;
  style_request.parent_override = parent_style;
  style_request.layout_parent_override = parent_style;
  style_request.can_trigger_animations = false;
  EXPECT_EQ(
      10,
      resolver.ResolveStyle(div, recalc_context, style_request)->FontSize());
  ASSERT_TRUE(style1->GetBaseComputedStyle());
  EXPECT_EQ(20, style1->GetBaseComputedStyle()->FontSize());
  EXPECT_EQ(20, resolver.ResolveStyle(div, recalc_context)->FontSize());
}

TEST_F(StyleResolverTest,
       FirstLineStyleDoesNotUpdateCompositorAnimationsInPaint) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      p::first-line { color: orange; }
      span {
        background-color: black;
        transition: background-color 1000s steps(2, start);
      }
      span.lime { background-color: lime; }
    </style>
    <p><span id="s">First<br>Second</span></p>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* span = GetElementById("s");
  span->setAttribute(html_names::kClassAttr, AtomicString("lime"));
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  // Paint-only changes replace span's ComputedStyle without re-running layout,
  // leaving kPseudoIdFirstLineInherited uncached until paint.
  EXPECT_FALSE(span->GetComputedStyle()->GetCachedPseudoElementStyle(
      kPseudoIdFirstLineInherited));

  // Lazy kPseudoIdFirstLineInherited resolution during paint must not update
  // compositor animation state, which DCHECKs in
  // RecalcCompositedStatusForKeyframeChange.
  UpdateAllLifecyclePhasesForTest();

  const ComputedStyle* first_line_style =
      span->GetComputedStyle()->GetCachedPseudoElementStyle(
          kPseudoIdFirstLineInherited);
  ASSERT_TRUE(first_line_style);
  EXPECT_NE(first_line_style, span->GetComputedStyle());
  EXPECT_EQ("rgb(255, 165, 0)", ComputedValue("color", *first_line_style));
  EXPECT_EQ("rgb(0, 128, 0)",
            ComputedValue("background-color", *first_line_style));
  EXPECT_TRUE(first_line_style->HasCurrentBackgroundColorAnimation());
}

TEST_F(StyleResolverTest, HighlightPseudoSelfResolutionAndLifecycle) {
  ScopedCSSCustomHighlightExtensionsForTest feature(true);
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #target::highlight(one) { color: red; }
      #target::before { content: "before"; }
    </style>
    <span id="target">Text</span>
  )HTML");
  auto* registry = HighlightRegistry::From(*GetDocument().domWindow());
  registry->SetForTesting(AtomicString("one"), Highlight::Create({}));
  UpdateAllLifecyclePhasesForTest();
  Element* origin = GetElementById("target");
  EXPECT_FALSE(
      origin->GetPseudoElement(kPseudoIdHighlight, AtomicString("one")));
  StyleRequest request(kPseudoIdHighlight, nullptr, origin->GetComputedStyle());
  request.pseudo_argument = AtomicString("one");
  {
    ScopedCSSCustomHighlightExtensionsForTest disabled(false);
    EXPECT_FALSE(HighlightPseudoElement::EnsureTarget(*origin, request));
  }
  StyleRequest ineligible = request;
  ineligible.pseudo_argument = AtomicString("missing");
  EXPECT_FALSE(HighlightPseudoElement::EnsureTarget(*origin, ineligible));
  ineligible.pseudo_argument = CSSSelector::UniversalSelectorAtom();
  EXPECT_FALSE(HighlightPseudoElement::EnsureTarget(*origin, ineligible));

  PseudoElement* target =
      HighlightPseudoElement::EnsureTarget(*origin, request);
  ASSERT_TRUE(target);
  EXPECT_EQ(target, origin->GetStyledPseudoElement(kPseudoIdHighlight,
                                                   AtomicString("one")));
  EXPECT_EQ(target, HighlightPseudoElement::FindTarget(*origin, request));
  EXPECT_EQ(origin, target->parentNode());
  EXPECT_EQ(&origin->GetTreeScope(), &target->GetTreeScope());
  EXPECT_TRUE(target->isConnected());
  EXPECT_FALSE(target->GetLayoutObject());
  EXPECT_FALSE(origin->PseudoElementStylesAffectCounters());
  EXPECT_FALSE(origin->PseudoElementStylesDependOnAttr());
  StyleRequest self_request(kPseudoIdNone, nullptr, origin->GetComputedStyle());
  self_request.can_trigger_animations = false;
  const ComputedStyle* style =
      target->StyleForPseudoElement(StyleRecalcContext(), self_request);
  ASSERT_TRUE(style);
  EXPECT_EQ(style, target->GetComputedStyle());
  target->SetComputedStyle(nullptr);
  request.can_trigger_animations = false;
  style = origin->StyleForPseudoElement(StyleRecalcContext(), request);
  ASSERT_TRUE(style);
  EXPECT_EQ(style, target->GetComputedStyle());
  EXPECT_FALSE(target->GetElementAnimations());
  PseudoElement* before = origin->GetPseudoElement(kPseudoIdBefore);
  ASSERT_TRUE(before);
  EXPECT_EQ(before, origin->PseudoAwareFirstChild());
  EXPECT_EQ(origin->firstChild(), before->PseudoAwareNextSibling());
  EXPECT_FALSE(origin->firstChild()->PseudoAwareNextSibling());

  origin->remove();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(target->parentNode());
  EXPECT_FALSE(target->isConnected());
  EXPECT_FALSE(target->GetComputedStyle());
}

TEST_F(StyleResolverTest, HighlightPseudoBuiltinSelfResolution) {
  ScopedCSSCustomHighlightExtensionsForTest feature(true);
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #target::selection, #target::target-text, #target::spelling-error,
      #target::grammar-error, #target::search-text { color: rgb(200, 100, 0); }
      #target::search-text:current { color: rgb(0, 100, 200); }
    </style>
    <span id="target">Text</span>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  Element* origin = GetElementById("target");
  for (PseudoId pseudo :
       {kPseudoIdSelection, kPseudoIdTargetText, kPseudoIdSpellingError,
        kPseudoIdGrammarError, kPseudoIdSearchText}) {
    SCOPED_TRACE(pseudo);
    EXPECT_FALSE(origin->GetPseudoElement(pseudo));
    const ComputedStyle* parent_style =
        origin->parentElement()->GetComputedStyle()->HighlightData().Style(
            pseudo);
    StyleRequest request(pseudo, parent_style, origin->GetComputedStyle());
    PseudoElement* target =
        HighlightPseudoElement::EnsureTarget(*origin, request);
    ASSERT_TRUE(target);
    for (bool resolve_on_origin : {false, true}) {
      SCOPED_TRACE(resolve_on_origin);
      target->SetComputedStyle(nullptr);
      StyleRequest resolve_request(resolve_on_origin ? pseudo : kPseudoIdNone,
                                   parent_style, origin->GetComputedStyle());
      resolve_request.can_trigger_animations = false;
      Element* resolve_element = resolve_on_origin ? origin : target;
      const ComputedStyle* style = resolve_element->StyleForPseudoElement(
          StyleRecalcContext(), resolve_request);
      ASSERT_TRUE(style);
      EXPECT_EQ(style, target->GetComputedStyle());
      EXPECT_EQ(Color(200, 100, 0),
                style->VisitedDependentColor(GetCSSPropertyColor()));
    }
    EXPECT_FALSE(target->GetLayoutObject());
    EXPECT_FALSE(target->GetElementAnimations());
  }
  const ComputedStyle* current_parent = origin->parentElement()
                                            ->GetComputedStyle()
                                            ->HighlightData()
                                            .SearchTextCurrent();
  StyleRequest current_request(kPseudoIdSearchText, current_parent,
                               origin->GetComputedStyle());
  current_request.search_text_request = StyleRequest::kCurrent;
  PseudoElement* current =
      HighlightPseudoElement::EnsureTarget(*origin, current_request);
  ASSERT_TRUE(current);
  EXPECT_NE(current, origin->GetPseudoElement(kPseudoIdSearchText));
  for (bool resolve_on_origin : {false, true}) {
    SCOPED_TRACE(resolve_on_origin);
    current->SetComputedStyle(nullptr);
    StyleRequest resolve_request = current_request;
    if (!resolve_on_origin) {
      resolve_request.pseudo_id = kPseudoIdNone;
    }
    resolve_request.can_trigger_animations = false;
    Element* resolve_element = resolve_on_origin ? origin : current;
    const ComputedStyle* style = resolve_element->StyleForPseudoElement(
        StyleRecalcContext(), resolve_request);
    ASSERT_TRUE(style);
    EXPECT_EQ(style, current->GetComputedStyle());
    EXPECT_EQ(Color(0, 100, 200),
              style->VisitedDependentColor(GetCSSPropertyColor()));
  }
}

TEST_F(StyleResolverTest, HighlightPseudoSelfLinkState) {
  ScopedCSSCustomHighlightExtensionsForTest feature(true);
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #target:link::highlight(test) { color: rgb(200, 0, 0); }
      #target:visited::highlight(test) { color: rgb(0, 200, 0); }
    </style>
    <a id="target" href="">Text</a>
  )HTML");
  HighlightRegistry::From(*GetDocument().domWindow())
      ->SetForTesting(AtomicString("test"), Highlight::Create({}));
  Element* origin = GetElementById("target");
  for (bool is_visited : {true, false}) {
    SCOPED_TRACE(is_visited);
    origin->setAttribute(
        html_names::kHrefAttr,
        AtomicString(is_visited ? "" : "https://example.test/unvisited"));
    UpdateAllLifecyclePhasesForTest();
    const ComputedStyle* parent_style =
        origin->parentElement()
            ->GetComputedStyle()
            ->HighlightData()
            .CustomHighlight(AtomicString("test"));
    StyleRequest request(kPseudoIdHighlight, parent_style,
                         origin->GetComputedStyle());
    request.pseudo_argument = AtomicString("test");
    PseudoElement* target =
        HighlightPseudoElement::EnsureTarget(*origin, request);
    ASSERT_TRUE(target);
    StyleRequest self_request(kPseudoIdNone, parent_style,
                              origin->GetComputedStyle());
    self_request.can_trigger_animations = false;
    const ComputedStyle* style =
        target->StyleForPseudoElement(StyleRecalcContext(), self_request);
    ASSERT_TRUE(style);
    EXPECT_EQ(is_visited ? EInsideLink::kInsideVisitedLink
                         : EInsideLink::kInsideUnvisitedLink,
              style->InsideLink());
    EXPECT_EQ(is_visited ? Color(0, 200, 0) : Color(200, 0, 0),
              style->VisitedDependentColor(GetCSSPropertyColor()));
  }
}

TEST_F(StyleResolverTest, HighlightPseudoUnregisteredTargetLookup) {
  ScopedCSSCustomHighlightExtensionsForTest feature(true);
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #target::highlight(one) { color: red; }
      #target.changed::highlight(one) { color: blue; }
    </style>
    <span id="target">Text</span>
  )HTML");
  auto* registry = HighlightRegistry::From(*GetDocument().domWindow());
  auto* highlight = Highlight::Create({});
  const AtomicString name("one");
  registry->SetForTesting(name, highlight);
  UpdateAllLifecyclePhasesForTest();
  Element* origin = GetElementById("target");
  StyleRequest request(kPseudoIdHighlight, nullptr, origin->GetComputedStyle(),
                       name);
  request.can_trigger_animations = false;
  PseudoElement* target =
      HighlightPseudoElement::EnsureTarget(*origin, request);
  ASSERT_TRUE(target);
  const ComputedStyle* initial_style =
      origin->StyleForPseudoElement(StyleRecalcContext(), request);
  ASSERT_TRUE(initial_style);
  EXPECT_EQ(initial_style,
            origin->EnsureComputedStyle(kPseudoIdHighlight, name));

  registry->RemoveForTesting(name, highlight);
  origin->setAttribute(html_names::kClassAttr, AtomicString("changed"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(target, origin->GetPseudoElement(kPseudoIdHighlight, name));
  EXPECT_FALSE(HighlightPseudoElement::FindTarget(*origin, request));
  EXPECT_FALSE(origin->GetStyledPseudoElement(kPseudoIdHighlight, name));
  const ComputedStyle* queried_style =
      origin->EnsureComputedStyle(kPseudoIdHighlight, name);
  ASSERT_TRUE(queried_style);
  EXPECT_NE(initial_style, queried_style);
  EXPECT_EQ(Color(0, 0, 255),
            queried_style->VisitedDependentColor(GetCSSPropertyColor()));
  EXPECT_EQ(initial_style, target->GetComputedStyle());
}

TEST_F(StyleResolverTest, HasEmUnits) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
      "<div id=div>Test</div>");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(StyleForId("div")->HasEmUnits());

  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
      "<div id=div style='width:1em'>Test</div>");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(StyleForId("div")->HasEmUnits());
}

TEST_F(StyleResolverTest, BaseReusableIfFontRelativeUnitsAbsent) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
      "<div id=div>Test</div>");
  UpdateAllLifecyclePhasesForTest();
  Element* div = GetElementById("div");

  auto* effect = CreateSimpleKeyframeEffectForTest(
      div, CSSPropertyID::kFontSize, "50px", "100px");
  GetDocument().Timeline().Play(effect);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ("50px", ComputedValue("font-size", *StyleForId("div")));

  div->SetNeedsAnimationStyleRecalc();
  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
  StyleForId("div");

  StyleResolverState state(GetDocument(), *div);
  EXPECT_TRUE(StyleResolver::CanReuseBaseComputedStyle(state));
}

TEST_F(StyleResolverTest, AnimationNotMaskedByImportant) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      div {
        width: 10px;
        height: 10px !important;
      }
    </style>
    <div id=div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  Element* div = GetElementById("div");

  auto* effect = CreateSimpleKeyframeEffectForTest(div, CSSPropertyID::kWidth,
                                                   "50px", "100px");
  GetDocument().Timeline().Play(effect);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ("50px", ComputedValue("width", *StyleForId("div")));
  EXPECT_EQ("10px", ComputedValue("height", *StyleForId("div")));

  div->SetNeedsAnimationStyleRecalc();
  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
  const auto* style = StyleForId("div");

  const CSSBitset* bitset = style->GetBaseImportantSet();
  EXPECT_FALSE(CSSAnimations::IsAnimatingStandardProperties(
      div->GetElementAnimations(), bitset, KeyframeEffect::kDefaultPriority));
  EXPECT_TRUE(style->GetBaseComputedStyle());
  EXPECT_FALSE(bitset && bitset->Has(CSSPropertyID::kWidth));
  EXPECT_TRUE(bitset && bitset->Has(CSSPropertyID::kHeight));
}

TEST_F(StyleResolverTest, AnimationNotMaskedWithoutElementAnimations) {
  EXPECT_FALSE(CSSAnimations::IsAnimatingStandardProperties(
      /* ElementAnimations */ nullptr, std::make_unique<CSSBitset>().get(),
      KeyframeEffect::kDefaultPriority));
}

TEST_F(StyleResolverTest, AnimationNotMaskedWithoutBitset) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      div {
        width: 10px;
        height: 10px !important;
      }
    </style>
    <div id=div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  Element* div = GetElementById("div");

  auto* effect = CreateSimpleKeyframeEffectForTest(div, CSSPropertyID::kWidth,
                                                   "50px", "100px");
  GetDocument().Timeline().Play(effect);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ("50px", ComputedValue("width", *StyleForId("div")));
  EXPECT_EQ("10px", ComputedValue("height", *StyleForId("div")));

  div->SetNeedsAnimationStyleRecalc();
  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
  StyleForId("div");

  ASSERT_TRUE(div->GetElementAnimations());
  EXPECT_FALSE(CSSAnimations::IsAnimatingStandardProperties(
      div->GetElementAnimations(), /* CSSBitset */ nullptr,
      KeyframeEffect::kDefaultPriority));
}

TEST_F(StyleResolverTest, AnimationMaskedByImportant) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      div {
        width: 10px;
        height: 10px !important;
      }
    </style>
    <div id=div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  Element* div = GetElementById("div");

  auto* effect = CreateSimpleKeyframeEffectForTest(div, CSSPropertyID::kHeight,
                                                   "50px", "100px");
  GetDocument().Timeline().Play(effect);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ("10px", ComputedValue("width", *StyleForId("div")));
  EXPECT_EQ("10px", ComputedValue("height", *StyleForId("div")));

  div->SetNeedsAnimationStyleRecalc();
  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
  const auto* style = StyleForId("div");

  EXPECT_TRUE(style->GetBaseComputedStyle());
  EXPECT_TRUE(style->GetBaseImportantSet());

  StyleResolverState state(GetDocument(), *div);
  EXPECT_FALSE(StyleResolver::CanReuseBaseComputedStyle(state));
}

TEST_F(StyleResolverTest, AnimationWithRevertRuleVoidsBase) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      div {
        height: 10px;
      }
    </style>
    <div id=div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  Element* div = GetElementById("div");

  auto* effect = CreateSimpleKeyframeEffectForTest(div, CSSPropertyID::kHeight,
                                                   "revert-rule", "100px");
  GetDocument().Timeline().Play(effect);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ("10px", ComputedValue("height", *StyleForId("div")));

  div->SetNeedsAnimationStyleRecalc();
  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
  const ComputedStyle* style = StyleForId("div");
  ASSERT_TRUE(style);
  EXPECT_TRUE(style->GetBaseComputedStyle());

  StyleResolverState state(GetDocument(), *div);
  // We cannot use the base style due to a revert-rule-dependent animation.
  EXPECT_FALSE(StyleResolver::CanReuseBaseComputedStyle(state));
}

TEST_F(StyleResolverTest,
       TransitionRetargetRelativeFontSizeOnParentlessElement) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      html {
        font-size: 20px;
        transition: font-size 100ms;
      }
      .adjust { font-size: 50%; }
    </style>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* element = GetDocument().documentElement();
  element->setAttribute(html_names::kIdAttr, AtomicString("target"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ("20px", ComputedValue("font-size", *StyleForId("target")));
  ElementAnimations* element_animations = element->GetElementAnimations();
  EXPECT_FALSE(element_animations);

  // Trigger a transition with a dependency on the parent style.
  element->setAttribute(html_names::kClassAttr, AtomicString("adjust"));
  UpdateAllLifecyclePhasesForTest();
  element_animations = element->GetElementAnimations();
  EXPECT_TRUE(element_animations);
  Animation* transition = (*element_animations->Animations().begin()).key;
  EXPECT_TRUE(transition);
  EXPECT_EQ("20px", ComputedValue("font-size", *StyleForId("target")));

  // Bump the animation time to ensure a transition reversal.
  transition->setCurrentTime(MakeGarbageCollected<V8CSSNumberish>(50),
                             ASSERT_NO_EXCEPTION);
  transition->pause();
  UpdateAllLifecyclePhasesForTest();
  const String before_reversal_font_size =
      ComputedValue("font-size", *StyleForId("target"));

  // Verify there is no discontinuity in the font-size on transition reversal.
  element->setAttribute(html_names::kClassAttr, g_empty_atom);
  UpdateAllLifecyclePhasesForTest();
  element_animations = element->GetElementAnimations();
  EXPECT_TRUE(element_animations);
  Animation* reverse_transition =
      (*element_animations->Animations().begin()).key;
  EXPECT_TRUE(reverse_transition);
  EXPECT_EQ(before_reversal_font_size,
            ComputedValue("font-size", *StyleForId("target")));
}

TEST_F(StyleResolverTest, TransitionOnNewlyInsertedElement) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #target {
        opacity: 0;
        transition: opacity 1000s steps(2, start);
      }
      #target.visible { opacity: 1; }
      #no-transition {
        opacity: 0;
        transition: none;
      }
      #no-transition.visible { opacity: 1; }
    </style>
    <div id=target></div>
    <div id=no-transition></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target");
  ASSERT_TRUE(target);
  // Merely declaring a transition does not require a base computed style.
  EXPECT_FALSE(target->GetElementAnimations());
  EXPECT_FALSE(target->GetComputedStyle()->GetBaseComputedStyle());
  EXPECT_EQ("0", ComputedValue("opacity", *StyleForId("target")));

  Element* no_transition = GetElementById("no-transition");
  ASSERT_TRUE(no_transition);
  EXPECT_FALSE(no_transition->GetElementAnimations());
  EXPECT_FALSE(no_transition->GetComputedStyle()->GetBaseComputedStyle());

  target->setAttribute(html_names::kClassAttr, AtomicString("visible"));
  no_transition->setAttribute(html_names::kClassAttr, AtomicString("visible"));
  UpdateAllLifecyclePhasesForTest();

  ElementAnimations* element_animations = target->GetElementAnimations();
  ASSERT_TRUE(element_animations);
  EXPECT_EQ(1u, element_animations->Animations().size());
  EXPECT_TRUE(target->GetComputedStyle()->GetBaseComputedStyle());
  EXPECT_EQ("0.5", ComputedValue("opacity", *StyleForId("target")));

  EXPECT_FALSE(no_transition->GetElementAnimations());
  EXPECT_FALSE(no_transition->GetComputedStyle()->GetBaseComputedStyle());
  EXPECT_EQ("1", ComputedValue("opacity", *StyleForId("no-transition")));
}

TEST_F(StyleResolverTest, TransitionWithIncrementalInlineStyle) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #target {
        transition: opacity 1000s steps(2, start);
      }
    </style>
    <div id=target style="opacity: 0"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target");
  ASSERT_TRUE(target);
  EXPECT_FALSE(target->GetElementAnimations());
  EXPECT_FALSE(target->GetComputedStyle()->GetBaseComputedStyle());
  EXPECT_EQ("0", ComputedValue("opacity", *StyleForId("target")));

  // Mutating an existing independent inline property via CSSStyleDeclaration
  // sets kIndependentStyleChange, which must still fall back to full
  // cascade resolution when a transition can start.
  target->style()->setProperty(GetDocument().GetExecutionContext(), "opacity",
                               "1", "", ASSERT_NO_EXCEPTION);
  EXPECT_EQ(kIndependentStyleChange, target->GetStyleChangeType());
  UpdateAllLifecyclePhasesForTest();

  ElementAnimations* element_animations = target->GetElementAnimations();
  ASSERT_TRUE(element_animations);
  EXPECT_EQ(1u, element_animations->Animations().size());
  EXPECT_TRUE(target->GetComputedStyle()->GetBaseComputedStyle());
  EXPECT_EQ("0.5", ComputedValue("opacity", *StyleForId("target")));
}

class StyleResolverFontRelativeUnitTest
    : public testing::WithParamInterface<const char*>,
      public StyleResolverTest {};

TEST_P(StyleResolverFontRelativeUnitTest,
       BaseNotReusableIfFontRelativeUnitPresent) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
      Format("<div id=div style='width:1{}'>Test</div>", GetParam()));
  UpdateAllLifecyclePhasesForTest();

  Element* div = GetElementById("div");
  auto* effect = CreateSimpleKeyframeEffectForTest(
      div, CSSPropertyID::kFontSize, "50px", "100px");
  GetDocument().Timeline().Play(effect);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ("50px", ComputedValue("font-size", *StyleForId("div")));

  div->SetNeedsAnimationStyleRecalc();
  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
  const auto* computed_style = StyleForId("div");

  EXPECT_TRUE(computed_style->HasFontRelativeUnits());
  EXPECT_TRUE(computed_style->GetBaseComputedStyle());

  StyleResolverState state(GetDocument(), *div);
  EXPECT_FALSE(StyleResolver::CanReuseBaseComputedStyle(state));
}

TEST_P(StyleResolverFontRelativeUnitTest,
       BaseReusableIfNoFontAffectingAnimation) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
      Format("<div id=div style='width:1{}'>Test</div>", GetParam()));
  UpdateAllLifecyclePhasesForTest();

  Element* div = GetElementById("div");
  auto* effect = CreateSimpleKeyframeEffectForTest(div, CSSPropertyID::kHeight,
                                                   "50px", "100px");
  GetDocument().Timeline().Play(effect);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ("50px", ComputedValue("height", *StyleForId("div")));

  div->SetNeedsAnimationStyleRecalc();
  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
  const auto* computed_style = StyleForId("div");

  EXPECT_TRUE(computed_style->HasFontRelativeUnits());
  EXPECT_TRUE(computed_style->GetBaseComputedStyle());

  StyleResolverState state(GetDocument(), *div);
  EXPECT_TRUE(StyleResolver::CanReuseBaseComputedStyle(state));
}

INSTANTIATE_TEST_SUITE_P(All,
                         StyleResolverFontRelativeUnitTest,
                         testing::Values("em", "rem", "ex", "ch"));

namespace {

const CSSImageValue& GetBackgroundImageValue(const ComputedStyle& style) {
  const CSSValue* computed_value = ComputedStyleUtils::ComputedPropertyValue(
      GetCSSPropertyBackgroundImage(), style);

  const CSSValueList* bg_img_list = To<CSSValueList>(computed_value);

  return To<CSSImageValue>(bg_img_list->Item(0));
}

const CSSImageValue& GetBackgroundImageValue(const Element* element) {
  DCHECK(element);
  return GetBackgroundImageValue(element->ComputedStyleRef());
}

const CSSImageSetValue& GetBackgroundImageSetValue(const ComputedStyle& style) {
  const CSSValue* computed_value = ComputedStyleUtils::ComputedPropertyValue(
      GetCSSPropertyBackgroundImage(), style);

  const CSSValueList* bg_img_list = To<CSSValueList>(computed_value);

  return To<CSSImageSetValue>(bg_img_list->Item(0));
}

const CSSImageSetValue& GetBackgroundImageSetValue(const Element* element) {
  DCHECK(element);
  return GetBackgroundImageSetValue(element->ComputedStyleRef());
}

}  // namespace

TEST_F(StyleResolverTest, BackgroundImageFetch) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #none {
        display: none;
        background-image: url(img-none.png);
      }
      #inside-none {
        background-image: url(img-inside-none.png);
      }
      #none-image-set {
        display: none;
        background-image: image-set(url(img-none.png) 1x);
      }
      #hidden {
        visibility: hidden;
        background-image: url(img-hidden.png);
      }
      #inside-hidden {
        background-image: url(img-inside-hidden.png);
      }
      #contents {
        display: contents;
        background-image: url(img-contents.png);
      }
      #inside-contents-parent {
        display: contents;
        background-image: url(img-inside-contents.png);
      }
      #inside-contents {
        background-image: inherit;
      }
      #non-slotted {
        background-image: url(img-non-slotted.png);
      }
      #no-pseudo::before {
        background-image: url(img-no-pseudo.png);
      }
      #first-line::first-line {
        background-image: url(first-line.png);
      }
      #first-line-span::first-line {
        background-image: url(first-line-span.png);
      }
      #first-line-none { display: none; }
      #first-line-none::first-line {
        background-image: url(first-line-none.png);
      }
      frameset {
        display: none;
        border-color: currentColor; /* UA inherit defeats caching */
        background-image: url(frameset-none.png);
      }
    </style>
    <div id="none">
      <div id="inside-none"></div>
    </div>
    <div id="none-image-set">
    </div>
    <div id="hidden">
      <div id="inside-hidden"></div>
    </div>
    <div id="contents"></div>
    <div id="inside-contents-parent">
      <div id="inside-contents"></div>
    </div>
    <div id="host">
      <div id="non-slotted"></div>
    </div>
    <div id="no-pseudo"></div>
    <div id="first-line">XXX</div>
    <span id="first-line-span">XXX</span>
    <div id="first-line-none">XXX</div>
  )HTML");

  auto* frameset1 = GetDocument().CreateRawElement(html_names::kFramesetTag);
  auto* frameset2 = GetDocument().CreateRawElement(html_names::kFramesetTag);
  GetDocument().documentElement()->AppendChild(frameset1);
  GetDocument().documentElement()->AppendChild(frameset2);

  GetElementById("host")->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  UpdateAllLifecyclePhasesForTest();

  auto* none = GetElementById("none");
  auto* inside_none = GetElementById("inside-none");
  auto* none_image_set = GetElementById("none-image-set");
  auto* hidden = GetElementById("hidden");
  auto* inside_hidden = GetElementById("inside-hidden");
  auto* contents = GetElementById("contents");
  auto* inside_contents = GetElementById("inside-contents");
  auto* non_slotted = GetElementById("non-slotted");
  auto* no_pseudo = GetElementById("no-pseudo");
  auto* first_line = GetElementById("first-line");
  auto* first_line_span = GetElementById("first-line-span");
  auto* first_line_none = GetElementById("first-line-none");

  inside_none->EnsureComputedStyle();
  non_slotted->EnsureComputedStyle();
  none_image_set->EnsureComputedStyle();
  auto* before_style = no_pseudo->EnsureComputedStyle(kPseudoIdBefore);
  auto* first_line_style = first_line->EnsureComputedStyle(kPseudoIdFirstLine);
  auto* first_line_span_style =
      first_line_span->EnsureComputedStyle(kPseudoIdFirstLine);
  auto* first_line_none_style =
      first_line_none->EnsureComputedStyle(kPseudoIdFirstLine);

  ASSERT_TRUE(before_style);
  EXPECT_TRUE(GetBackgroundImageValue(*before_style)
                  .IsCachePending(GetDocument().Fetcher()))
      << "No fetch for non-generated ::before";
  ASSERT_TRUE(first_line_style);
  EXPECT_FALSE(GetBackgroundImageValue(*first_line_style)
                   .IsCachePending(GetDocument().Fetcher()))
      << "Fetched by layout of ::first-line";
  ASSERT_TRUE(first_line_span_style);
  EXPECT_TRUE(GetBackgroundImageValue(*first_line_span_style)
                  .IsCachePending(GetDocument().Fetcher()))
      << "No fetch for inline with ::first-line";
  ASSERT_TRUE(first_line_none_style);
  EXPECT_TRUE(GetBackgroundImageValue(*first_line_none_style)
                  .IsCachePending(GetDocument().Fetcher()))
      << "No fetch for display:none with ::first-line";
  EXPECT_TRUE(
      GetBackgroundImageValue(none).IsCachePending(GetDocument().Fetcher()))
      << "No fetch for display:none";
  EXPECT_TRUE(GetBackgroundImageValue(inside_none)
                  .IsCachePending(GetDocument().Fetcher()))
      << "No fetch inside display:none";
  EXPECT_TRUE(GetBackgroundImageSetValue(none_image_set)
                  .IsCachePending(GetDocument().Fetcher(), 1.0f))
      << "No fetch for display:none";
  EXPECT_FALSE(
      GetBackgroundImageValue(hidden).IsCachePending(GetDocument().Fetcher()))
      << "Fetch for visibility:hidden";
  EXPECT_FALSE(GetBackgroundImageValue(inside_hidden)
                   .IsCachePending(GetDocument().Fetcher()))
      << "Fetch for inherited visibility:hidden";
  EXPECT_FALSE(
      GetBackgroundImageValue(contents).IsCachePending(GetDocument().Fetcher()))
      << "Fetch for display:contents";
  EXPECT_FALSE(GetBackgroundImageValue(inside_contents)
                   .IsCachePending(GetDocument().Fetcher()))
      << "Fetch for image inherited from display:contents";

  EXPECT_EQ(non_slotted->GetComputedStyle(), nullptr);

  // Added two frameset elements to hit the MatchedPropertiesCache for the
  // second one. Frameset adjusts style to display:block in StyleAdjuster, but
  // adjustments are not run before ComputedStyle is added to the
  // MatchedPropertiesCache leaving the cached style with StylePendingImage
  // unless we also check for LayoutObjectIsNeeded in
  // StyleResolverState::LoadPendingImages.
  EXPECT_FALSE(GetBackgroundImageValue(frameset1).IsCachePending(
      GetDocument().Fetcher()))
      << "Fetch for display:none frameset";
  EXPECT_FALSE(GetBackgroundImageValue(frameset2).IsCachePending(
      GetDocument().Fetcher()))
      << "Fetch for display:none frameset - cached";
}

TEST_F(StyleResolverTest, FetchForAtPage) {
  // The background-image property applies in an @page context, according to
  // https://drafts.csswg.org/css-page-3/#page-property-list
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @page {
        background-image: url(bg-img.png);
      }
    </style>
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  const ComputedStyle& page_style =
      GetDocument().GetStyleResolver().StyleForPage(0, g_empty_atom);
  const CSSValue* computed_value = ComputedStyleUtils::ComputedPropertyValue(
      GetCSSPropertyBackgroundImage(), page_style);

  const CSSValueList* bg_img_list = To<CSSValueList>(computed_value);
  EXPECT_FALSE(To<CSSImageValue>(bg_img_list->Item(0))
                   .IsCachePending(GetDocument().Fetcher()));
}

TEST_F(StyleResolverTest, SingleAxisAdjustOverflow) {
  auto run_test = [&](String overflow_style, EOverflow expected_x,
                      EOverflow expected_y) {
    StringBuilder builder;
    builder.Append("<div id='target' style='overflow-x: ");
    builder.Append(overflow_style);
    builder.Append("; overflow-y: scroll;'></div>");
    SetBodyInnerHTML(builder.ReleaseString());
    const auto* style = StyleForId("target");
    EXPECT_EQ(expected_x, style->OverflowX());
    EXPECT_EQ(expected_y, style->OverflowY());
  };

  {
    ScopedSingleAxisScrollContainersForTest single_axis_feature(false);
    run_test("clip", EOverflow::kHidden, EOverflow::kScroll);
    run_test("visible", EOverflow::kAuto, EOverflow::kScroll);
  }

  // The MPC is not automatically reset when we manually flip a feature flag.
  GetDocument().GetStyleResolver().InvalidateMatchedPropertiesCache();

  {
    ScopedSingleAxisScrollContainersForTest single_axis_feature(true);
    run_test("clip", EOverflow::kClip, EOverflow::kScroll);
    run_test("visible", EOverflow::kAuto, EOverflow::kScroll);
  }
}

TEST_F(StyleResolverTest, NoFetchForAtPage) {
  // The list-style-image property doesn't apply in an @page context, since
  // it's not in https://drafts.csswg.org/css-page-3/#page-property-list
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @page {
        list-style-image: url(bg-img.png);
      }
    </style>
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  const ComputedStyle& page_style =
      GetDocument().GetStyleResolver().StyleForPage(0, g_empty_atom);
  const CSSValue* computed_value = ComputedStyleUtils::ComputedPropertyValue(
      GetCSSPropertyListStyleImage(), page_style);
  const auto* keyword = DynamicTo<CSSIdentifierValue>(computed_value);
  ASSERT_TRUE(keyword);
  EXPECT_EQ(keyword->GetValueID(), CSSValueID::kNone);
}

// The computed style for a page context isn't web-exposed, so here's a unit
// test for it. See https://drafts.csswg.org/css-page-3/#page-property-list for
// applicable properties within a page context.
TEST_F(StyleResolverTest, PageComputedStyle) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      html {
        font-size: 32px;
        margin: 66px;
        width: 123px;
      }
      body {
        /* Note: @page inherits from html, but not body. */
        font-size: 13px;
        margin: 13px;
      }
      @page {
        size: 100px 150px;
        margin: inherit;
        margin-top: 11px;
        margin-inline-end: 12px;
        page-orientation: rotate-left;
        padding-top: 7px;
        line-height: 2em;
        font-family: cursive,fantasy,monospace,sans-serif,serif,UnquotedFont,"QuotedFont\",";

        /* Non-applicable properties will be ignored. */
        columns: 100px 7;
        column-gap: 13px;
      }
    </style>
    <body></body>
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  const ComputedStyle& style =
      GetDocument().GetStyleResolver().StyleForPage(0, g_empty_atom);

  EXPECT_EQ(style.GetPageSizeType(), PageSizeType::kFixed);
  gfx::SizeF page_size = style.PageSize();
  EXPECT_EQ(page_size.width(), 100);
  EXPECT_EQ(page_size.height(), 150);

  EXPECT_EQ(style.MarginTop(), Length::Fixed(11));
  EXPECT_EQ(style.MarginRight(), Length::Fixed(12));
  EXPECT_EQ(style.MarginBottom(), Length::Fixed(66));
  EXPECT_EQ(style.MarginLeft(), Length::Fixed(66));
  EXPECT_EQ(style.GetPageOrientation(), PageOrientation::kRotateLeft);

  EXPECT_EQ(style.PaddingTop(), Length::Fixed(7));

  EXPECT_EQ(style.Width(), Length::Auto());

  EXPECT_EQ(style.LineHeight(), Length::Fixed(64));
  EXPECT_EQ(style.FontSize(), 32);
  String font_family = ComputedStyleUtils::ValueForFontFamily(
                           style.GetFontDescription().Family())
                           ->CssText();
  EXPECT_EQ(
      font_family,
      R"(cursive, fantasy, monospace, sans-serif, serif, UnquotedFont, "QuotedFont\",")");

  // Non-applicable properties:
  EXPECT_TRUE(style.HasAutoColumnCount());
  EXPECT_TRUE(style.HasAutoColumnWidth());
  EXPECT_FALSE(style.ColumnGap().has_value());
}

TEST_F(StyleResolverTest, NoFetchForHighlightPseudoElements) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body::target-text, body::selection {
        color: green;
        background-image: url(bg-img.png);
        cursor: url(cursor.ico), auto;
      }
    </style>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  auto* body = GetDocument().body();
  ASSERT_TRUE(body);
  const auto* element_style = body->GetComputedStyle();
  ASSERT_TRUE(element_style);

  StyleRequest pseudo_style_request;
  pseudo_style_request.parent_override = element_style;
  pseudo_style_request.layout_parent_override = element_style;
  pseudo_style_request.originating_element_style = element_style;

  StyleRequest target_text_style_request = pseudo_style_request;
  target_text_style_request.pseudo_id = kPseudoIdTargetText;

  const ComputedStyle* target_text_style =
      GetDocument().GetStyleResolver().ResolveStyle(GetDocument().body(),
                                                    StyleRecalcContext(),
                                                    target_text_style_request);
  ASSERT_TRUE(target_text_style);

  StyleRequest selection_style_style_request = pseudo_style_request;
  selection_style_style_request.pseudo_id = kPseudoIdSelection;

  const ComputedStyle* selection_style =
      GetDocument().GetStyleResolver().ResolveStyle(
          GetDocument().body(), StyleRecalcContext(),
          selection_style_style_request);
  ASSERT_TRUE(selection_style);

  // Check that the cursor does not apply to ::selection.
  ASSERT_FALSE(selection_style->Cursors());

  // Check that the cursor does not apply to ::target-text.
  ASSERT_FALSE(target_text_style->Cursors());

  // Check that we don't fetch the cursor url() for ::target-text.
  CursorList* cursor_list = target_text_style->Cursors();
  ASSERT_FALSE(cursor_list);

  for (const auto* pseudo_style : {target_text_style, selection_style}) {
    // Check that the color applies.
    EXPECT_EQ(Color(0, 128, 0),
              pseudo_style->VisitedDependentColor(GetCSSPropertyColor()));

    // Check that the background-image does not apply.
    const CSSValue* computed_value = ComputedStyleUtils::ComputedPropertyValue(
        GetCSSPropertyBackgroundImage(), *pseudo_style);
    const CSSValueList* list = DynamicTo<CSSValueList>(computed_value);
    ASSERT_TRUE(list);
    ASSERT_EQ(1u, list->length());
    const auto* keyword = DynamicTo<CSSIdentifierValue>(list->Item(0));
    ASSERT_TRUE(keyword);
    EXPECT_EQ(CSSValueID::kNone, keyword->GetValueID());
  }
}

TEST_F(StyleResolverTest, CSSMarkerPseudoElement) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      b::before {
        content: "[before]";
        display: list-item;
      }
      #marker ::marker {
        color: blue;
      }
      #before-marker ::before::marker {
        color: blue;
      }
    </style>
    <ul>
      <li style="list-style: decimal outside"><b></b></li>
      <li style="list-style: decimal inside"><b></b></li>
      <li style="list-style: disc outside"><b></b></li>
      <li style="list-style: disc inside"><b></b></li>
      <li style="list-style: '- ' outside"><b></b></li>
      <li style="list-style: '- ' inside"><b></b></li>
      <li style="list-style: linear-gradient(blue, cyan) outside"><b></b></li>
      <li style="list-style: linear-gradient(blue, cyan) inside"><b></b></li>
      <li style="list-style: none outside"><b></b></li>
      <li style="list-style: none inside"><b></b></li>
    </ul>
  )HTML");
  StaticElementList* lis = GetDocument().QuerySelectorAll(AtomicString("li"));
  EXPECT_EQ(lis->length(), 10U);

  UpdateAllLifecyclePhasesForTest();
  for (unsigned i = 0; i < lis->length(); ++i) {
    Element* li = lis->item(i);
    PseudoElement* marker = li->GetPseudoElement(kPseudoIdMarker);
    PseudoElement* before =
        li->QuerySelector(AtomicString("b"))->GetPseudoElement(kPseudoIdBefore);
    PseudoElement* nested_marker = before->GetPseudoElement(kPseudoIdMarker);

    // Check that UA styles for list markers don't set HasPseudoElementStyle
    const ComputedStyle* li_style = li->GetComputedStyle();
    EXPECT_FALSE(li_style->HasPseudoElementStyle(kPseudoIdMarker));
    EXPECT_FALSE(li_style->HasAnyPseudoElementStyles());
    // Check that UA's ::before::marker rule doesn't set HasPseudoElementStyle.
    // For performance reason we do not SetHasPseudoElementStyle() for ::marker
    // pseudo-element selectors from UA stylesheets for now.
    const ComputedStyle* before_style = before->GetComputedStyle();
    EXPECT_FALSE(before_style->HasPseudoElementStyle(kPseudoIdMarker));
    EXPECT_FALSE(before_style->HasAnyPseudoElementStyles());

    if (i >= 8) {
      EXPECT_FALSE(marker);
      EXPECT_FALSE(nested_marker);
      continue;
    }

    // Check that list markers have UA styles
    EXPECT_TRUE(marker);
    EXPECT_TRUE(nested_marker);
    EXPECT_EQ(marker->GetComputedStyle()->GetUnicodeBidi(),
              UnicodeBidi::kIsolate);
    EXPECT_EQ(nested_marker->GetComputedStyle()->GetUnicodeBidi(),
              UnicodeBidi::kIsolate);
  }

  GetDocument().body()->SetIdAttribute(AtomicString("marker"));
  UpdateAllLifecyclePhasesForTest();
  for (unsigned i = 0; i < lis->length(); ++i) {
    Element* li = lis->item(i);
    PseudoElement* before =
        li->QuerySelector(AtomicString("b"))->GetPseudoElement(kPseudoIdBefore);

    // Check that author styles for list markers do set HasPseudoElementStyle
    const ComputedStyle* li_style = li->GetComputedStyle();
    EXPECT_TRUE(li_style->HasPseudoElementStyle(kPseudoIdMarker));
    EXPECT_TRUE(li_style->HasAnyPseudoElementStyles());

    // But #marker ::marker styles don't match a ::before::marker
    const ComputedStyle* before_style = before->GetComputedStyle();
    EXPECT_FALSE(before_style->HasPseudoElementStyle(kPseudoIdMarker));
    EXPECT_FALSE(before_style->HasAnyPseudoElementStyles());
  }

  GetDocument().body()->SetIdAttribute(AtomicString("before-marker"));
  UpdateAllLifecyclePhasesForTest();
  Element* li = lis->item(0);
  PseudoElement* before =
      li->QuerySelector(AtomicString("b"))->GetPseudoElement(kPseudoIdBefore);
  // And #before-marker ::before::marker styles match a ::before::marker
  const ComputedStyle* before_style = before->GetComputedStyle();
  EXPECT_TRUE(before_style->HasPseudoElementStyle(kPseudoIdMarker));
  EXPECT_TRUE(before_style->HasAnyPseudoElementStyles());
}

TEST_F(StyleResolverTest, ApplyInheritedOnlyCustomPropertyChange) {
  // This test verifies that when we get a "apply inherited only"-type
  // hit in the MatchesPropertiesCache, we're able to detect that custom
  // properties changed, and that we therefore need to apply the non-inherited
  // properties as well.

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #parent1 { --a: 10px; }
      #parent2 { --a: 20px; }
      #child1, #child2 {
        --b: var(--a);
        width: var(--b);
      }
    </style>
    <div id=parent1><div id=child1></div></div>
    <div id=parent2><div id=child2></div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ("10px", ComputedValue("width", *StyleForId("child1")));
  EXPECT_EQ("20px", ComputedValue("width", *StyleForId("child2")));
}

TEST_F(StyleResolverTest, CssRulesForElementIncludedRules) {
  UpdateAllLifecyclePhasesForTest();

  Element* body = GetDocument().body();
  ASSERT_TRUE(body);

  // Don't crash when only getting one type of rule.
  auto& resolver = GetDocument().GetStyleResolver();
  resolver.CssRulesForElement(body, StyleResolver::kUACSSRules);
  resolver.CssRulesForElement(body, StyleResolver::kUserCSSRules);
  resolver.CssRulesForElement(body, StyleResolver::kAuthorCSSRules);
}

TEST_F(StyleResolverTest, NestedPseudoElement) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      div::before { content: "Hello"; display: list-item; }
      div::before::marker { color: green; }
    </style>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  // Don't crash when calculating style for nested pseudo-elements.
}

TEST_F(StyleResolverTest, CascadedValuesForElement) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #div {
        top: 1em;
      }
      div {
        top: 10em;
        right: 20em;
        bottom: 30em;
        left: 40em;

        width: 50em;
        width: 51em;
        height: 60em !important;
        height: 61em;
      }
    </style>
    <div id=div style="bottom:300em;"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto& resolver = GetDocument().GetStyleResolver();
  Element* div = GetElementById("div");
  ASSERT_TRUE(div);

  auto map = resolver.CascadedValuesForElement(div, kPseudoIdNone);

  CSSPropertyName top(CSSPropertyID::kTop);
  CSSPropertyName right(CSSPropertyID::kRight);
  CSSPropertyName bottom(CSSPropertyID::kBottom);
  CSSPropertyName left(CSSPropertyID::kLeft);
  CSSPropertyName width(CSSPropertyID::kWidth);
  CSSPropertyName height(CSSPropertyID::kHeight);

  ASSERT_TRUE(map.at(top));
  ASSERT_TRUE(map.at(right));
  ASSERT_TRUE(map.at(bottom));
  ASSERT_TRUE(map.at(left));
  ASSERT_TRUE(map.at(width));
  ASSERT_TRUE(map.at(height));

  EXPECT_EQ("1em", map.at(top)->CssText());
  EXPECT_EQ("20em", map.at(right)->CssText());
  EXPECT_EQ("300em", map.at(bottom)->CssText());
  EXPECT_EQ("40em", map.at(left)->CssText());
  EXPECT_EQ("51em", map.at(width)->CssText());
  EXPECT_EQ("60em", map.at(height)->CssText());
}

TEST_F(StyleResolverTest, CascadedValuesForPseudoElement) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #div::before {
        top: 1em;
      }
      div::before {
        top: 10em;
      }
    </style>
    <div id=div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto& resolver = GetDocument().GetStyleResolver();
  Element* div = GetElementById("div");
  ASSERT_TRUE(div);

  auto map = resolver.CascadedValuesForElement(div, kPseudoIdBefore);

  CSSPropertyName top(CSSPropertyID::kTop);
  ASSERT_TRUE(map.at(top));
  EXPECT_EQ("1em", map.at(top)->CssText());
}

TEST_F(StyleResolverTestCQ, CascadedValuesForElementInContainer) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #container { container-type: inline-size; }
      @container (min-width: 1px) {
        #inner {
          top: 1em;
        }
      }
      div {
        top: 10em;
      }
    </style>
    <div id="container">
      <div id="inner"></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto& resolver = GetDocument().GetStyleResolver();
  Element* inner = GetElementById("inner");
  ASSERT_TRUE(inner);

  auto map = resolver.CascadedValuesForElement(inner, kPseudoIdNone);

  CSSPropertyName top(CSSPropertyID::kTop);
  ASSERT_TRUE(map.at(top));
  EXPECT_EQ("1em", map.at(top)->CssText());
}

TEST_F(StyleResolverTestCQ, CascadedValuesForPseudoElementInContainer) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #container { container-type: inline-size; }
      @container (min-width: 1px) {
        #inner::before {
          top: 1em;
        }
      }
      div::before {
        top: 10em;
      }
    </style>
    <div id="container">
      <div id="inner"></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto& resolver = GetDocument().GetStyleResolver();
  Element* inner = GetElementById("inner");
  ASSERT_TRUE(inner);

  auto map = resolver.CascadedValuesForElement(inner, kPseudoIdBefore);

  CSSPropertyName top(CSSPropertyID::kTop);
  ASSERT_TRUE(map.at(top));
  EXPECT_EQ("1em", map.at(top)->CssText());
}

TEST_F(StyleResolverTest, EnsureComputedStyleForExistingScrollMarkerGroup) {
  SetBodyInnerHTML(R"HTML(
      <style>
        #scroller {
          overflow: auto;
          width: 100px;
          height: 100px;
          scroll-marker-group: before;
        }
        #scroller::scroll-marker-group {
          background: green;
        }
      </style>
      <div id="scroller"></div>
    )HTML");
  Element* scroller = GetElementById("scroller");
  PseudoElement* smg =
      scroller->GetPseudoElement(kPseudoIdScrollMarkerGroupBefore);
  ASSERT_TRUE(smg);
  const ComputedStyle* smg_style = smg->GetComputedStyle();
  const ComputedStyle* smg_ensured_style =
      scroller->EnsureComputedStyle(kPseudoIdScrollMarkerGroup);
  EXPECT_TRUE(smg_style);
  EXPECT_EQ(smg_style, smg_ensured_style)
      << "Ensuring ComputedStyle for kPseudoIdScrollMarkerGroup should "
         "retrieve the style directly from the generated before or after group "
         "when present";
}

TEST_F(StyleResolverTest, ComputeValueStandardProperty) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #target { --color: green }
    </style>
    <div id="target"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target");
  ASSERT_TRUE(target);

  // Unable to parse a variable reference with css_test_helpers::ParseLonghand.
  CSSPropertyID property_id = CSSPropertyID::kColor;
  auto* set =
      MakeGarbageCollected<MutableCSSPropertyValueSet>(kHTMLStandardMode);
  MutableCSSPropertyValueSet::SetResult result = set->ParseAndSetProperty(
      property_id, "var(--color)", false, SecureContextMode::kInsecureContext,
      /*context_style_sheet=*/nullptr);
  ASSERT_NE(MutableCSSPropertyValueSet::kParseError, result);
  const CSSValue* parsed_value = set->GetPropertyCSSValue(property_id);
  ASSERT_TRUE(parsed_value);
  const CSSValue* computed_value = StyleResolver::ComputeValue(
      target, CSSPropertyName(property_id), *parsed_value);
  ASSERT_TRUE(computed_value);
  EXPECT_EQ("rgb(0, 128, 0)", computed_value->CssText());
}

TEST_F(StyleResolverTest, ComputedValueRootElement) {
  UpdateAllLifecyclePhasesForTest();
  Element* target = GetDocument().documentElement();
  ASSERT_TRUE(target);
  CSSPropertyID property_id = CSSPropertyID::kFontSize;
  const CSSValue* parsed_value = css_test_helpers::ParseLonghand(
      GetDocument(), GetCSSPropertyFontSize(), "calc(40px + 2px)");
  ASSERT_TRUE(parsed_value);
  const CSSValue* computed_value = StyleResolver::ComputeValue(
      target, CSSPropertyName(property_id), *parsed_value);
  ASSERT_TRUE(computed_value);
  EXPECT_EQ("42px", computed_value->CssText());
}

TEST_F(StyleResolverTest, ComputedValueFontSizeRelative) {
  Element* target = GetDocument().documentElement();
  ASSERT_TRUE(target);
  target->SetInlineStyleProperty(CSSPropertyID::kFontSize, "30px");
  UpdateAllLifecyclePhasesForTest();
  CSSPropertyID property_id = CSSPropertyID::kWidth;
  const CSSValue* parsed_value = css_test_helpers::ParseLonghand(
      GetDocument(), GetCSSPropertyWidth(), "2em");
  ASSERT_TRUE(parsed_value);
  const CSSValue* computed_value = StyleResolver::ComputeValue(
      target, CSSPropertyName(property_id), *parsed_value);
  ASSERT_TRUE(computed_value);
  EXPECT_EQ("60px", computed_value->CssText());
}

TEST_F(StyleResolverTest, ComputedValueLineHeight) {
  Element* target = GetDocument().documentElement();
  ASSERT_TRUE(target);
  target->SetInlineStyleProperty(CSSPropertyID::kLineHeight, "50px");
  UpdateAllLifecyclePhasesForTest();
  CSSPropertyID property_id = CSSPropertyID::kWidth;
  const CSSValue* parsed_value = css_test_helpers::ParseLonghand(
      GetDocument(), GetCSSPropertyWidth(), "2lh");
  ASSERT_TRUE(parsed_value);
  const CSSValue* computed_value = StyleResolver::ComputeValue(
      target, CSSPropertyName(property_id), *parsed_value);
  ASSERT_TRUE(computed_value);
  EXPECT_EQ("100px", computed_value->CssText());
}

namespace {

const CSSValue* ParseCustomProperty(Document& document,
                                    const CustomProperty& property,
                                    const String& value) {
  const auto* context = MakeGarbageCollected<CSSParserContext>(document);
  CSSParserLocalContext local_context =
      CSSParserLocalContext::CreateWithoutPropertyForTest();

  return property.Parse(value, *context, local_context);
}

}  // namespace

TEST_F(StyleResolverTest, ComputeValueCustomProperty) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #target { --color: green }
    </style>
    <div id="target"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target");
  ASSERT_TRUE(target);

  AtomicString custom_property_name("--color");
  const CSSValue* parsed_value = ParseCustomProperty(
      GetDocument(), CustomProperty(&custom_property_name, GetDocument()),
      "blue");
  ASSERT_TRUE(parsed_value);
  const CSSValue* computed_value = StyleResolver::ComputeValue(
      target, CSSPropertyName(custom_property_name), *parsed_value);
  ASSERT_TRUE(computed_value);
  EXPECT_EQ("blue", computed_value->CssText());
}

TEST_F(StyleResolverTest, TreeScopedReferences) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #host { animation-name: anim }
    </style>
    <div id="host">
      <span id="slotted"></span>
    </host>
  )HTML");

  Element* host = GetElementById("host");
  ASSERT_TRUE(host);
  ShadowRoot& root = host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  root.SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      ::slotted(span) { animation-name: anim-slotted }
      :host { font-family: myfont }
    </style>
    <div id="inner-host">
      <slot></slot>
    </div>
  )HTML");

  Element* inner_host = root.getElementById(AtomicString("inner-host"));
  ASSERT_TRUE(inner_host);
  ShadowRoot& inner_root =
      inner_host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  inner_root.SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      ::slotted(span) { animation-name: anim-inner-slotted }
    </style>
    <slot></slot>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  {
    StyleResolverState state(GetDocument(), *host);
    SelectorFilter filter;
    MatchResult match_result;
    ElementRuleCollector collector(state.ElementContext(), StyleRecalcContext(),
                                   filter, match_result,
                                   EInsideLink::kNotInsideLink);
    GetDocument().GetStyleEngine().GetStyleResolver().MatchAllRules(
        state, collector, false /* include_smil_properties */);
    const auto& properties = match_result.GetMatchedProperties();
    ASSERT_EQ(properties.size(), 4u);

    // div { display: block }
    EXPECT_EQ(properties[0].data_.origin, CascadeOrigin::kUserAgent);

    // div { unicode-bidi: isolate; }
    EXPECT_EQ(properties[1].data_.origin, CascadeOrigin::kUserAgent);

    // :host { font-family: myfont }
    EXPECT_EQ(match_result.ScopeFromTreeOrder(properties[2].data_.tree_order),
              root.GetTreeScope());
    EXPECT_EQ(properties[2].data_.origin, CascadeOrigin::kAuthor);

    // #host { animation-name: anim }
    EXPECT_EQ(properties[3].data_.origin, CascadeOrigin::kAuthor);
    EXPECT_EQ(match_result.ScopeFromTreeOrder(properties[3].data_.tree_order),
              host->GetTreeScope());
  }

  {
    auto* span = GetElementById("slotted");
    StyleResolverState state(GetDocument(), *span);
    SelectorFilter filter;
    MatchResult match_result;
    ElementRuleCollector collector(state.ElementContext(), StyleRecalcContext(),
                                   filter, match_result,
                                   EInsideLink::kNotInsideLink);
    GetDocument().GetStyleEngine().GetStyleResolver().MatchAllRules(
        state, collector, false /* include_smil_properties */);
    const auto& properties = match_result.GetMatchedProperties();
    ASSERT_EQ(properties.size(), 2u);

    // ::slotted(span) { animation-name: anim-inner-slotted }
    EXPECT_EQ(properties[0].data_.origin, CascadeOrigin::kAuthor);
    EXPECT_EQ(match_result.ScopeFromTreeOrder(properties[0].data_.tree_order),
              inner_root.GetTreeScope());

    // ::slotted(span) { animation-name: anim-slotted }
    EXPECT_EQ(properties[1].data_.origin, CascadeOrigin::kAuthor);
    EXPECT_EQ(match_result.ScopeFromTreeOrder(properties[1].data_.tree_order),
              root.GetTreeScope());
  }
}

TEST_F(StyleResolverTest, QuietlySwapActiveStyleSheets) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      div { z-index: 1; }
    </style>
    <div id=div>Test</div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* div = GetElementById("div");
  ASSERT_TRUE(div);

  // Before swap:
  {
    MatchedPropertiesVector matched_properties =
        MatchedAuthorProperties(GetDocument(), *div);
    ASSERT_EQ(1u, matched_properties.size());
    EXPECT_EQ("1", matched_properties.back().properties->GetPropertyValue(
                       CSSPropertyID::kZIndex));
  }

  ScopedStyleResolver* scoped_resolver = GetDocument().GetScopedStyleResolver();
  ASSERT_TRUE(scoped_resolver);

  RuleSet* alt_rule_set = css_test_helpers::CreateRuleSet(GetDocument(), R"CSS(
    div { z-index: 2; }
    div:is(div) { z-index: 3; }
  )CSS");

  ActiveStyleSheetVector active_stylesheets =
      scoped_resolver->GetActiveStyleSheets();
  ASSERT_EQ(1u, active_stylesheets.size());
  active_stylesheets.front().second = alt_rule_set;

  // Quietly swapping out the active stylesheets should not make anything dirty.
  EXPECT_FALSE(GetDocument().NeedsLayoutTreeUpdate());
  scoped_resolver->QuietlySwapActiveStyleSheets(active_stylesheets);
  EXPECT_FALSE(GetDocument().NeedsLayoutTreeUpdate());

  // After the swap, we should be able to match rules against the swapped
  // stylesheet vector.
  {
    MatchedPropertiesVector matched_properties =
        MatchedAuthorProperties(GetDocument(), *div);
    ASSERT_EQ(2u, matched_properties.size());
    EXPECT_EQ("2", matched_properties[0].properties->GetPropertyValue(
                       CSSPropertyID::kZIndex));
    EXPECT_EQ("3", matched_properties[1].properties->GetPropertyValue(
                       CSSPropertyID::kZIndex));
  }

  // Restore the original active stylesheets:
  EXPECT_FALSE(GetDocument().NeedsLayoutTreeUpdate());
  scoped_resolver->QuietlySwapActiveStyleSheets(active_stylesheets);
  EXPECT_FALSE(GetDocument().NeedsLayoutTreeUpdate());

  {
    MatchedPropertiesVector matched_properties =
        MatchedAuthorProperties(GetDocument(), *div);
    ASSERT_EQ(1u, matched_properties.size());
    EXPECT_EQ("1", matched_properties.back().properties->GetPropertyValue(
                       CSSPropertyID::kZIndex));
  }
}

TEST_F(StyleResolverTest, QuietlySwapActiveStyleSheets_ImplicitScope) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id=outer>
      Test
      <style id=inner></style>
    </div>
    <div id=aside>
      <style>
        @scope {
          .foo {}
        }
      </style>
      <style>
        @scope {
          .bar {}
        }
      </style>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* outer = GetElementById("outer");
  ASSERT_TRUE(outer);
  Element* inner = GetElementById("inner");
  ASSERT_TRUE(inner);
  Element* aside = GetElementById("aside");
  ASSERT_TRUE(aside);

  // Before swap:
  ASSERT_TRUE(aside->GetStyleScopeData());
  EXPECT_EQ(2u, aside->GetStyleScopeData()->GetTriggeredScopes().size());

  // Create a "fake" stylesheet owned by #inner, and quietly swap to that.
  const auto* context = MakeGarbageCollected<CSSParserContext>(GetDocument());
  auto* contents = MakeGarbageCollected<StyleSheetContents>(context);

  contents->ParseString(R"CSS(
    @scope {
      div {}
    }
  )CSS",
                        /*allow_imports=*/false);

  auto* sheet =
      MakeGarbageCollected<CSSStyleSheet>(contents, /*owner_node=*/*inner);

  MediaQueryEvaluator* mq_evaluator =
      MakeGarbageCollected<MediaQueryEvaluator>(&GetFrame());
  RuleSet& rule_set = contents->EnsureRuleSet(*mq_evaluator, /*mixins=*/{});

  ActiveStyleSheetVector active_stylesheets;
  active_stylesheets.push_back(std::make_pair(sheet, &rule_set));

  ScopedStyleResolver* scoped_resolver = GetDocument().GetScopedStyleResolver();
  ASSERT_TRUE(scoped_resolver);
  scoped_resolver->QuietlySwapActiveStyleSheets(active_stylesheets);

  // After swap:
  ASSERT_TRUE(aside->GetStyleScopeData());
  EXPECT_EQ(0u, aside->GetStyleScopeData()->GetTriggeredScopes().size());

  ASSERT_TRUE(outer->GetStyleScopeData());
  EXPECT_EQ(1u, outer->GetStyleScopeData()->GetTriggeredScopes().size());
}

TEST_F(StyleResolverTest, CreateUnconnectedRuleSets_LayeredPageRule) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @layer foo, bar;
    </style>
    <style id=style></style>
    <style>
      @layer bar {
        @page { margin-top: 100px; }
      }
      @layer foo {
        @page { margin-top: 50px; }
      }
    </style>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  gfx::SizeF page_size(400, 400);
  GetDocument().GetFrame()->StartPrinting(WebPrintParams(page_size));
  GetDocument().View()->UpdateLifecyclePhasesForPrinting();

  // "bar" wins:
  EXPECT_EQ(100, GetDocument().GetPageDescription(/*page_index=*/0).margin_top);
  GetDocument().GetFrame()->EndPrinting();
  UpdateAllLifecyclePhasesForTest();

  ScopedStyleResolver* scoped_resolver = GetDocument().GetScopedStyleResolver();
  ASSERT_TRUE(scoped_resolver);

  // This should have no side effects.
  CreateUnconnectedRuleSets(scoped_resolver->GetActiveStyleSheets());

  // Add a layer that should not matter.
  SetInnerText("#style", "@layer { div {} }");

  // The result should be the same if we print again:
  GetDocument().GetFrame()->StartPrinting(WebPrintParams(page_size));
  GetDocument().View()->UpdateLifecyclePhasesForPrinting();
  EXPECT_EQ(100, GetDocument().GetPageDescription(/*page_index=*/0).margin_top);
}

TEST_F(StyleResolverTest, CreateUnconnectedRuleSets_LayeredFontFaceRule) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @layer foo, bar;
    </style>
    <style id=style></style>
    <style>
      @layer bar {
        @font-face { font-family: foo; src: url('a.woff'); }
      }
      @layer foo {
        @font-face { font-family: foo; src: url('b.woff'); }
      }
    </style>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  ScopedStyleResolver* scoped_resolver = GetDocument().GetScopedStyleResolver();
  ASSERT_TRUE(scoped_resolver);
  // This should have no side effects:
  CreateUnconnectedRuleSets(scoped_resolver->GetActiveStyleSheets());
  // Add a layer that causes a rebuild of the CascadeLayer map:
  SetInnerText("#style", "@layer { div {} }");
  // Don't crash:
  UpdateAllLifecyclePhasesForTest();
}

TEST_F(StyleResolverTest, CreateUnconnectedRuleSets_LayeredFontFeatureValues) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @layer foo, bar;
    </style>
    <style id=style></style>
    <style>
      @layer bar {
        @font-feature-values name { fancy: 1; }
      }
      @layer foo {
        @font-feature-values name { fancy: 2; }
      }
    </style>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  ScopedStyleResolver* scoped_resolver = GetDocument().GetScopedStyleResolver();
  ASSERT_TRUE(scoped_resolver);
  // This should have no side effects:
  CreateUnconnectedRuleSets(scoped_resolver->GetActiveStyleSheets());
  // Add a layer that causes a rebuild of the CascadeLayer map:
  SetInnerText("#style", "@layer { div {} }");
  // Don't crash:
  UpdateAllLifecyclePhasesForTest();
}

TEST_F(StyleResolverTest, CreateUnconnectedRuleSets_LayeredKeyframes) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @layer foo, bar;
    </style>
    <style id=style></style>
    <style>
      @layer bar {
        @keyframes anim {}
      }
      @layer foo {
        @keyframes anim {}
      }
    </style>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  ScopedStyleResolver* scoped_resolver = GetDocument().GetScopedStyleResolver();
  ASSERT_TRUE(scoped_resolver);
  // This should have no side effects:
  CreateUnconnectedRuleSets(scoped_resolver->GetActiveStyleSheets());
  // Add a layer that causes a rebuild of the CascadeLayer map:
  SetInnerText("#style", "@layer { div {} }");
  // Don't crash:
  UpdateAllLifecyclePhasesForTest();
}

TEST_F(StyleResolverTest, CreateUnconnectedRuleSets_LayeredPropertyRules) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @layer foo, bar;
    </style>
    <style id=style></style>
    <style>
      @layer bar {
        @property --x {
          syntax: "<length>";
          inherits: false;
          initial-value: 0px;
        }
      }
      @layer foo {
        @property --x {
          syntax: "<length>";
          inherits: false;
          initial-value: 1px;
        }
      }
    </style>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  ScopedStyleResolver* scoped_resolver = GetDocument().GetScopedStyleResolver();
  ASSERT_TRUE(scoped_resolver);
  // This should have no side effects:
  CreateUnconnectedRuleSets(scoped_resolver->GetActiveStyleSheets());
  // Add a layer that causes a rebuild of the CascadeLayer map:
  SetInnerText("#style", "@layer { div {} }");
  // Don't crash:
  UpdateAllLifecyclePhasesForTest();
}

TEST_F(StyleResolverTest, CreateUnconnectedRuleSets_CounterStyleRules) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @layer foo, bar;
    </style>
    <style id=style></style>
    <style>
      @layer bar {
        @counter-style cs {
          system: fixed;
          symbols: A B C;
          suffix: " ";
        }
      }
      @layer foo {
        @counter-style cs {
          system: fixed;
          symbols: X Y Z;
          suffix: " ";
        }
      }
    </style>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  ScopedStyleResolver* scoped_resolver = GetDocument().GetScopedStyleResolver();
  ASSERT_TRUE(scoped_resolver);
  // This should have no side effects:
  CreateUnconnectedRuleSets(scoped_resolver->GetActiveStyleSheets());
  // Add a layer that causes a rebuild of the CascadeLayer map:
  SetInnerText("#style", "@layer { div {} }");
  // Don't crash:
  UpdateAllLifecyclePhasesForTest();
}

TEST_F(StyleResolverTest, CreateUnconnectedRuleSets_ViewTransitionRules) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @layer foo, bar;
    </style>
    <style id=style></style>
    <style>
      @layer bar {
        @view-transition {
          types: --foo;
        }
      }
      @layer foo {
        @view-transition {
          types: --bar;
        }
      }
    </style>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  ScopedStyleResolver* scoped_resolver = GetDocument().GetScopedStyleResolver();
  ASSERT_TRUE(scoped_resolver);
  // This should have no side effects:
  CreateUnconnectedRuleSets(scoped_resolver->GetActiveStyleSheets());
  // Add a layer that causes a rebuild of the CascadeLayer map:
  SetInnerText("#style", "@layer { div {} }");
  // Don't crash:
  UpdateAllLifecyclePhasesForTest();
}

TEST_F(StyleResolverTest, CreateUnconnectedRuleSets_PositionTryRules) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @layer foo, bar;
    </style>
    <style id=style></style>
    <style>
      @layer bar {
        @position-try --pt { left: 1px; }
      }
      @layer foo {
        @position-try --pt { left: 2px; }
      }
    </style>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  ScopedStyleResolver* scoped_resolver = GetDocument().GetScopedStyleResolver();
  ASSERT_TRUE(scoped_resolver);
  // This should have no side effects:
  CreateUnconnectedRuleSets(scoped_resolver->GetActiveStyleSheets());
  // Add a layer that causes a rebuild of the CascadeLayer map:
  SetInnerText("#style", "@layer { div {} }");
  // Don't crash:
  UpdateAllLifecyclePhasesForTest();
}

TEST_F(StyleResolverTest, CreateUnconnectedRuleSets_FunctionRules) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @layer foo, bar;
    </style>
    <style id=style></style>
    <style>
      @layer bar {
        @function --a() { result: 1; }
      }
      @layer foo {
        @function --a() { result: 2; }
      }
    </style>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  ScopedStyleResolver* scoped_resolver = GetDocument().GetScopedStyleResolver();
  ASSERT_TRUE(scoped_resolver);
  // This should have no side effects:
  CreateUnconnectedRuleSets(scoped_resolver->GetActiveStyleSheets());
  // Add a layer that causes a rebuild of the CascadeLayer map:
  SetInnerText("#style", "@layer { div {} }");
  // Don't crash:
  UpdateAllLifecyclePhasesForTest();
}

TEST_F(StyleResolverTest, InheritStyleImagesFromDisplayContents) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #parent {
        display: contents;

        background-image: url(1.png);
        border-image-source: url(2.png);
        cursor: url(3.ico), text;
        list-style-image: url(4.png);
        shape-outside: url(5.png);
        -webkit-box-reflect: below 0 url(6.png);
        -webkit-mask-box-image-source: url(7.png);
        -webkit-mask-image: url(8.png);
      }
      #child {
        background-image: inherit;
        border-image-source: inherit;
        cursor: inherit;
        list-style-image: inherit;
        shape-outside: inherit;
        -webkit-box-reflect: inherit;
        -webkit-mask-box-image-source: inherit;
        -webkit-mask-image: inherit;
      }
    </style>
    <div id="parent">
      <div id="child"></div>
    </div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  auto* child = GetElementById("child");
  auto* style = child->GetComputedStyle();
  ASSERT_TRUE(style);

  ASSERT_TRUE(style->BackgroundLayers().GetImage());
  EXPECT_FALSE(style->BackgroundLayers().GetImage()->IsPendingImage())
      << "background-image is fetched";

  ASSERT_TRUE(style->BorderImageSource());
  EXPECT_FALSE(style->BorderImageSource()->IsPendingImage())
      << "border-image-source is fetched";

  ASSERT_TRUE(style->Cursors());
  ASSERT_TRUE(style->Cursors()->size());
  ASSERT_TRUE(style->Cursors()->at(0).GetImage());
  EXPECT_FALSE(style->Cursors()->at(0).GetImage()->IsPendingImage())
      << "cursor is fetched";

  ASSERT_TRUE(style->ListStyleImage());
  EXPECT_FALSE(style->ListStyleImage()->IsPendingImage())
      << "list-style-image is fetched";

  ASSERT_TRUE(style->ShapeOutside());
  ASSERT_TRUE(style->ShapeOutside()->GetImage());
  EXPECT_FALSE(style->ShapeOutside()->GetImage()->IsPendingImage())
      << "shape-outside is fetched";

  ASSERT_TRUE(style->BoxReflect());
  ASSERT_TRUE(style->BoxReflect()->Mask().GetImage());
  EXPECT_FALSE(style->BoxReflect()->Mask().GetImage()->IsPendingImage())
      << "-webkit-box-reflect is fetched";

  ASSERT_TRUE(style->MaskBoxImageSource());
  EXPECT_FALSE(style->MaskBoxImageSource()->IsPendingImage())
      << "-webkit-mask-box-image-source";

  ASSERT_TRUE(style->MaskLayers().GetImage());
  EXPECT_FALSE(style->MaskLayers().GetImage()->IsPendingImage())
      << "-webkit-mask-image is fetched";
}

TEST_F(StyleResolverTest, TextShadowInHighlightPseudoNotCounted1) {
  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kTextShadowInHighlightPseudo));
  EXPECT_FALSE(GetDocument().IsUseCounted(
      WebFeature::kTextShadowNotNoneInHighlightPseudo));

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      * {
        text-shadow: 5px 5px green;
      }
    </style>
    <div id="target">target</div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target");
  ASSERT_TRUE(target);
  const auto* element_style = target->GetComputedStyle();
  ASSERT_TRUE(element_style);

  StyleRequest pseudo_style_request;
  pseudo_style_request.parent_override = element_style;
  pseudo_style_request.layout_parent_override = element_style;
  pseudo_style_request.originating_element_style = element_style;
  pseudo_style_request.pseudo_id = kPseudoIdSelection;
  const ComputedStyle* selection_style =
      GetDocument().GetStyleResolver().ResolveStyle(
          target, StyleRecalcContext(), pseudo_style_request);
  ASSERT_FALSE(selection_style);

  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kTextShadowInHighlightPseudo));
  EXPECT_FALSE(GetDocument().IsUseCounted(
      WebFeature::kTextShadowNotNoneInHighlightPseudo));
}

TEST_F(StyleResolverTest, TextShadowInHighlightPseudoNotCounted2) {
  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kTextShadowInHighlightPseudo));
  EXPECT_FALSE(GetDocument().IsUseCounted(
      WebFeature::kTextShadowNotNoneInHighlightPseudo));

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      * {
        text-shadow: 5px 5px green;
      }
      ::selection {
        color: white;
        background: blue;
      }
    </style>
    <div id="target">target</div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target");
  ASSERT_TRUE(target);
  const auto* element_style = target->GetComputedStyle();
  ASSERT_TRUE(element_style);

  StyleRequest pseudo_style_request;
  pseudo_style_request.parent_override = element_style;
  pseudo_style_request.layout_parent_override = element_style;
  pseudo_style_request.originating_element_style = element_style;
  pseudo_style_request.pseudo_id = kPseudoIdSelection;
  const ComputedStyle* selection_style =
      GetDocument().GetStyleResolver().ResolveStyle(
          target, StyleRecalcContext(), pseudo_style_request);
  ASSERT_TRUE(selection_style);

  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kTextShadowInHighlightPseudo));
  EXPECT_FALSE(GetDocument().IsUseCounted(
      WebFeature::kTextShadowNotNoneInHighlightPseudo));
}

TEST_F(StyleResolverTest, TextShadowInHighlightPseudotNone) {
  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kTextShadowInHighlightPseudo));
  EXPECT_FALSE(GetDocument().IsUseCounted(
      WebFeature::kTextShadowNotNoneInHighlightPseudo));

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      * {
        text-shadow: 5px 5px green;
      }
      ::selection {
        text-shadow: none;
      }
    </style>
    <div id="target">target</div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target");
  ASSERT_TRUE(target);
  const auto* element_style = target->GetComputedStyle();
  ASSERT_TRUE(element_style);

  StyleRequest pseudo_style_request;
  pseudo_style_request.parent_override = element_style;
  pseudo_style_request.layout_parent_override = element_style;
  pseudo_style_request.originating_element_style = element_style;
  pseudo_style_request.pseudo_id = kPseudoIdSelection;
  const ComputedStyle* selection_style =
      GetDocument().GetStyleResolver().ResolveStyle(
          target, StyleRecalcContext(), pseudo_style_request);
  ASSERT_TRUE(selection_style);

  EXPECT_TRUE(
      GetDocument().IsUseCounted(WebFeature::kTextShadowInHighlightPseudo));
  EXPECT_FALSE(GetDocument().IsUseCounted(
      WebFeature::kTextShadowNotNoneInHighlightPseudo));
}

TEST_F(StyleResolverTest, TextShadowInHighlightPseudoNotNone1) {
  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kTextShadowInHighlightPseudo));
  EXPECT_FALSE(GetDocument().IsUseCounted(
      WebFeature::kTextShadowNotNoneInHighlightPseudo));

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      ::selection {
        text-shadow: 5px 5px green;
      }
    </style>
    <div id="target">target</div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target");
  ASSERT_TRUE(target);
  const auto* element_style = target->GetComputedStyle();
  ASSERT_TRUE(element_style);

  StyleRequest pseudo_style_request;
  pseudo_style_request.parent_override = element_style;
  pseudo_style_request.layout_parent_override = element_style;
  pseudo_style_request.originating_element_style = element_style;
  pseudo_style_request.pseudo_id = kPseudoIdSelection;
  const ComputedStyle* selection_style =
      GetDocument().GetStyleResolver().ResolveStyle(
          target, StyleRecalcContext(), pseudo_style_request);
  ASSERT_TRUE(selection_style);

  EXPECT_TRUE(
      GetDocument().IsUseCounted(WebFeature::kTextShadowInHighlightPseudo));
  EXPECT_TRUE(GetDocument().IsUseCounted(
      WebFeature::kTextShadowNotNoneInHighlightPseudo));
}

TEST_F(StyleResolverTest, TextShadowInHighlightPseudoNotNone2) {
  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kTextShadowInHighlightPseudo));
  EXPECT_FALSE(GetDocument().IsUseCounted(
      WebFeature::kTextShadowNotNoneInHighlightPseudo));

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      * {
        text-shadow: 5px 5px green;
      }
      ::selection {
        text-shadow: 5px 5px green;
      }
    </style>
    <div id="target">target</div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target");
  ASSERT_TRUE(target);
  const auto* element_style = target->GetComputedStyle();
  ASSERT_TRUE(element_style);

  StyleRequest pseudo_style_request;
  pseudo_style_request.parent_override = element_style;
  pseudo_style_request.layout_parent_override = element_style;
  pseudo_style_request.originating_element_style = element_style;
  pseudo_style_request.pseudo_id = kPseudoIdSelection;
  const ComputedStyle* selection_style =
      GetDocument().GetStyleResolver().ResolveStyle(
          target, StyleRecalcContext(), pseudo_style_request);
  ASSERT_TRUE(selection_style);

  EXPECT_TRUE(
      GetDocument().IsUseCounted(WebFeature::kTextShadowInHighlightPseudo));
  EXPECT_TRUE(GetDocument().IsUseCounted(
      WebFeature::kTextShadowNotNoneInHighlightPseudo));
}

TEST_F(StyleResolverTestCQ, DependsOnSizeContainerQueries) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #a { color: red; }
      @container (min-width: 0px) {
        #b { color: blue; }
        span { color: green; }
        #d { color: coral; }
      }
    </style>
    <div id=a></div>
    <span id=b></span>
    <span id=c></span>
    <div id=d></div>
    <div id=e></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  auto* a = GetElementById("a");
  auto* b = GetElementById("b");
  auto* c = GetElementById("c");
  auto* d = GetElementById("d");
  auto* e = GetElementById("e");

  ASSERT_TRUE(a);
  ASSERT_TRUE(b);
  ASSERT_TRUE(c);
  ASSERT_TRUE(d);
  ASSERT_TRUE(e);

  EXPECT_FALSE(a->ComputedStyleRef().DependsOnSizeContainerQueries());
  EXPECT_TRUE(b->ComputedStyleRef().DependsOnSizeContainerQueries());
  EXPECT_TRUE(c->ComputedStyleRef().DependsOnSizeContainerQueries());
  EXPECT_TRUE(d->ComputedStyleRef().DependsOnSizeContainerQueries());
  EXPECT_FALSE(e->ComputedStyleRef().DependsOnSizeContainerQueries());

  EXPECT_FALSE(a->ComputedStyleRef().DependsOnStyleContainerQueries());
  EXPECT_FALSE(b->ComputedStyleRef().DependsOnStyleContainerQueries());
  EXPECT_FALSE(c->ComputedStyleRef().DependsOnStyleContainerQueries());
  EXPECT_FALSE(d->ComputedStyleRef().DependsOnStyleContainerQueries());
  EXPECT_FALSE(e->ComputedStyleRef().DependsOnStyleContainerQueries());
}

TEST_F(StyleResolverTestCQ, DependsOnSizeContainerQueriesPseudo) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      main { container-type: size; width: 100px; }
      #a::before { content: "before"; }
      @container (min-width: 0px) {
        #a::after { content: "after"; }
      }
    </style>
    <main>
      <div id=a></div>
    </main>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  auto* a = GetElementById("a");
  auto* before = a->GetPseudoElement(kPseudoIdBefore);
  auto* after = a->GetPseudoElement(kPseudoIdAfter);

  ASSERT_TRUE(a);
  ASSERT_TRUE(before);
  ASSERT_TRUE(after);

  EXPECT_TRUE(a->ComputedStyleRef().DependsOnSizeContainerQueries());
  EXPECT_FALSE(before->ComputedStyleRef().DependsOnSizeContainerQueries());
  EXPECT_TRUE(after->ComputedStyleRef().DependsOnSizeContainerQueries());
}

// Verify that the ComputedStyle::DependsOnSizeContainerQuery flag does
// not end up in the MatchedPropertiesCache (MPC).
TEST_F(StyleResolverTestCQ, DependsOnSizeContainerQueriesMPC) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @container (min-width: 9999999px) {
        #a { color: green; }
      }
    </style>
    <div id=a></div>
    <div id=b></div>
  )HTML");

  // In the above example, both <div id=a> and <div id=b> match the same
  // rules (i.e. whatever is provided by UA style). The selector inside
  // the @container rule does ultimately _not_ match <div id=a> (because the
  // container query evaluates to 'false'), however, it _does_ cause the
  // ComputedStyle::DependsOnSizeContainerQuery flag to be set on #a.
  //
  // We must ensure that we don't add the DependsOnSizeContainerQuery-flagged
  // style to the MPC, otherwise the subsequent cache hit for #b would result
  // in the flag being (incorrectly) set for that element.

  UpdateAllLifecyclePhasesForTest();

  auto* a = GetElementById("a");
  auto* b = GetElementById("b");

  ASSERT_TRUE(a);
  ASSERT_TRUE(b);

  EXPECT_TRUE(a->ComputedStyleRef().DependsOnSizeContainerQueries());
  EXPECT_FALSE(b->ComputedStyleRef().DependsOnSizeContainerQueries());
}

TEST_F(StyleResolverTestCQ, DependsOnStyleContainerQueries) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #a { color: red; }
      @container style(--foo: bar) {
        #b { color: blue; }
        span { color: green; }
        #d { color: coral; }
      }
    </style>
    <div id=a></div>
    <span id=b></span>
    <span id=c></span>
    <div id=d></div>
    <div id=e></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  auto* a = GetElementById("a");
  auto* b = GetElementById("b");
  auto* c = GetElementById("c");
  auto* d = GetElementById("d");
  auto* e = GetElementById("e");

  ASSERT_TRUE(a);
  ASSERT_TRUE(b);
  ASSERT_TRUE(c);
  ASSERT_TRUE(d);
  ASSERT_TRUE(e);

  EXPECT_FALSE(a->ComputedStyleRef().DependsOnStyleContainerQueries());
  EXPECT_TRUE(b->ComputedStyleRef().DependsOnStyleContainerQueries());
  EXPECT_TRUE(c->ComputedStyleRef().DependsOnStyleContainerQueries());
  EXPECT_TRUE(d->ComputedStyleRef().DependsOnStyleContainerQueries());
  EXPECT_FALSE(e->ComputedStyleRef().DependsOnStyleContainerQueries());

  EXPECT_FALSE(a->ComputedStyleRef().DependsOnSizeContainerQueries());
  EXPECT_FALSE(b->ComputedStyleRef().DependsOnSizeContainerQueries());
  EXPECT_FALSE(c->ComputedStyleRef().DependsOnSizeContainerQueries());
  EXPECT_FALSE(d->ComputedStyleRef().DependsOnSizeContainerQueries());
  EXPECT_FALSE(e->ComputedStyleRef().DependsOnSizeContainerQueries());
}

TEST_F(StyleResolverTest, AffectedByFunctionalMedia) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @function --a() {
        result: 10px;
      }
      @function --b() {
        result: 10px;
        @media (width) {
          result: 20px;
        }
      }
      #a { width: --a(); }
      #b { width: --b(); }
    </style>
    <div id=a></div>
    <div id=b></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* a = GetElementById("a");
  Element* b = GetElementById("b");

  ASSERT_TRUE(a);
  ASSERT_TRUE(b);

  EXPECT_FALSE(a->ComputedStyleRef().AffectedByFunctionalMedia());
  EXPECT_TRUE(b->ComputedStyleRef().AffectedByFunctionalMedia());
}

TEST_F(StyleResolverTest, AnchorQueriesMPC) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .anchor {
        position: absolute;
        width: 100px;
        height: 100px;
      }
      #anchor1 {
        anchor-name: --anchor1;
        left: 100px;
      }
      #anchor2 {
        anchor-name: --anchor2;
        left: 150px;
      }
      .anchored {
        position: absolute;
        left: anchor(left);
      }
      #a {
        position-anchor: --anchor1;
      }
      #b {
        position-anchor: --anchor2;
      }
    </style>
    <div class=anchor id=anchor1>X</div>
    <div class=anchor id=anchor2>Y</div>
    <div class=anchored id=a>A</div>
    <div class=anchored id=b>B</div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  // #a and #b have identical styles, but the implicit anchor makes
  // the anchor() queries give two different answers.

  auto* a = GetElementById("a");
  auto* b = GetElementById("b");

  ASSERT_TRUE(a);
  ASSERT_TRUE(b);

  EXPECT_EQ("100px", ComputedValue("left", a->ComputedStyleRef()));
  EXPECT_EQ("150px", ComputedValue("left", b->ComputedStyleRef()));
}

TEST_F(StyleResolverTest, AnchorQueryNoOldStyle) {
  // This captures any calls to StoreOldStyleIfNeeded made during
  // StyleResolver::ResolveStyle.
  PostStyleUpdateScope post_style_update_scope(GetDocument());

  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #anchored {
        position: absolute;
        left: anchor(--a left, 42px);
      }
    </style>
    <div id=anchored>A</div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(0u, GetCurrentOldStylesCount());
}

TEST_F(StyleResolverTest, AnchorQueryStoreOldStyle) {
  // This captures any calls to StoreOldStyleIfNeeded made during
  // StyleResolver::ResolveStyle.
  PostStyleUpdateScope post_style_update_scope(GetDocument());

  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #anchored {
        position: absolute;
        left: anchor(--a left, 42px);
        transition: left 1s;
      }
    </style>
    <div id=anchored>A</div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(1u, GetCurrentOldStylesCount());
}

TEST_F(StyleResolverTest, AnchorQueryStoreOldStyleWithActiveAnimations) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #anchored {
        position: absolute;
        left: anchor(--a left, 42px);
      }
    </style>
    <div id=anchored>A</div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  Element* anchored = GetElementById("anchored");
  const ComputedStyle* old_style = anchored->GetComputedStyle();
  ASSERT_FALSE(old_style->CanAffectAnimations());

  auto* effect = CreateSimpleKeyframeEffectForTest(
      anchored, CSSPropertyID::kWidth, "50px", "100px");
  GetDocument().Timeline().Play(effect);

  PostStyleUpdateScope post_style_update_scope(GetDocument());
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(1u, GetCurrentOldStylesCount());
  EXPECT_EQ(old_style, PostStyleUpdateScope::GetOldStyle(*anchored));
  post_style_update_scope.Apply();
}

TEST_F(StyleResolverTest, AnchorQueryBaseComputedStyle) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #div {
        position: absolute;
        left: anchor(--a left, 42px);
      }
    </style>
    <div id=div>A</div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  Element* div = GetElementById("div");

  // Create a situation where the base computed style optimization
  // would normally be used.
  auto* effect = CreateSimpleKeyframeEffectForTest(div, CSSPropertyID::kWidth,
                                                   "50px", "100px");
  GetDocument().Timeline().Play(effect);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ("50px", ComputedValue("width", *StyleForId("div")));
  div->SetNeedsAnimationStyleRecalc();

  // TODO(crbug.com/41483417): Enable this optimization for styles with
  // anchor queries.
  StyleResolverState state(GetDocument(), *div);
  EXPECT_FALSE(StyleResolver::CanReuseBaseComputedStyle(state));
}

TEST_F(StyleResolverTest, NoCascadeLayers) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #a { color: green; }
      .b { font-size: 16px; }
    </style>
    <div id=a class=b></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  StyleResolverState state(GetDocument(), *GetElementById("a"));
  SelectorFilter filter;
  MatchResult match_result;
  ElementRuleCollector collector(state.ElementContext(), StyleRecalcContext(),
                                 filter, match_result,
                                 EInsideLink::kNotInsideLink);
  MatchAllRules(state, collector);
  const auto& properties = match_result.GetMatchedProperties();
  ASSERT_EQ(properties.size(), 4u);

  const uint16_t kImplicitOuterLayerOrder =
      ClampTo<uint16_t>(CascadeLayerMap::kImplicitOuterLayerOrder);

  // div { display: block; }
  EXPECT_TRUE(properties[0].properties->HasProperty(CSSPropertyID::kDisplay));
  EXPECT_EQ(kImplicitOuterLayerOrder, properties[0].data_.layer_order);
  EXPECT_EQ(properties[0].data_.origin, CascadeOrigin::kUserAgent);

  // div { unicode-bidi: isolate; }
  EXPECT_TRUE(
      properties[1].properties->HasProperty(CSSPropertyID::kUnicodeBidi));
  EXPECT_EQ(kImplicitOuterLayerOrder, properties[1].data_.layer_order);
  EXPECT_EQ(properties[1].data_.origin, CascadeOrigin::kUserAgent);

  // .b { font-size: 16px; }
  EXPECT_TRUE(properties[2].properties->HasProperty(CSSPropertyID::kFontSize));
  EXPECT_EQ(kImplicitOuterLayerOrder, properties[2].data_.layer_order);
  EXPECT_EQ(properties[2].data_.origin, CascadeOrigin::kAuthor);

  // #a { color: green; }
  EXPECT_TRUE(properties[3].properties->HasProperty(CSSPropertyID::kColor));
  EXPECT_EQ(kImplicitOuterLayerOrder, properties[3].data_.layer_order);
  EXPECT_EQ(properties[3].data_.origin, CascadeOrigin::kAuthor);
}

TEST_F(StyleResolverTest, CascadeLayersInDifferentSheets) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @layer foo, bar;
      @layer bar {
        .b { color: green; }
      }
    </style>
    <style>
      @layer foo {
        #a { font-size: 16px; }
      }
    </style>
    <div id=a class=b style="font-family: custom"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  StyleResolverState state(GetDocument(), *GetElementById("a"));
  SelectorFilter filter;
  MatchResult match_result;
  ElementRuleCollector collector(state.ElementContext(), StyleRecalcContext(),
                                 filter, match_result,
                                 EInsideLink::kNotInsideLink);
  MatchAllRules(state, collector);
  const auto& properties = match_result.GetMatchedProperties();
  ASSERT_EQ(properties.size(), 5u);

  const uint16_t kImplicitOuterLayerOrder =
      ClampTo<uint16_t>(CascadeLayerMap::kImplicitOuterLayerOrder);

  // div { display: block; }
  EXPECT_TRUE(properties[0].properties->HasProperty(CSSPropertyID::kDisplay));
  EXPECT_EQ(kImplicitOuterLayerOrder, properties[0].data_.layer_order);
  EXPECT_EQ(properties[0].data_.origin, CascadeOrigin::kUserAgent);

  // div { unicode-bidi: isolate; }
  EXPECT_TRUE(
      properties[1].properties->HasProperty(CSSPropertyID::kUnicodeBidi));
  EXPECT_EQ(kImplicitOuterLayerOrder, properties[1].data_.layer_order);
  EXPECT_EQ(properties[1].data_.origin, CascadeOrigin::kUserAgent);

  // @layer foo { #a { font-size: 16px } }"
  EXPECT_TRUE(properties[2].properties->HasProperty(CSSPropertyID::kFontSize));
  EXPECT_EQ(0u, properties[2].data_.layer_order);
  EXPECT_EQ(properties[2].data_.origin, CascadeOrigin::kAuthor);

  // @layer bar { .b { color: green } }"
  EXPECT_TRUE(properties[3].properties->HasProperty(CSSPropertyID::kColor));
  EXPECT_EQ(1u, properties[3].data_.layer_order);
  EXPECT_EQ(properties[3].data_.origin, CascadeOrigin::kAuthor);

  // style="font-family: custom"
  EXPECT_TRUE(
      properties[4].properties->HasProperty(CSSPropertyID::kFontFamily));
  EXPECT_TRUE(properties[4].data_.is_inline_style);
  EXPECT_EQ(properties[4].data_.origin, CascadeOrigin::kAuthor);
  // There's no layer order for inline style; it's always above all layers.
}

TEST_F(StyleResolverTest, CascadeLayersInDifferentTreeScopes) {
  GetDocument().documentElement()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      @layer foo {
        #host { color: green; }
      }
    </style>
    <div id=host>
      <template shadowrootmode=open>
        <style>
          @layer bar {
            :host { font-size: 16px; }
          }
        </style>
      </template>
    </div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  StyleResolverState state(GetDocument(), *GetElementById("host"));
  SelectorFilter filter;
  MatchResult match_result;
  ElementRuleCollector collector(state.ElementContext(), StyleRecalcContext(),
                                 filter, match_result,
                                 EInsideLink::kNotInsideLink);
  MatchAllRules(state, collector);
  const auto& properties = match_result.GetMatchedProperties();
  ASSERT_EQ(properties.size(), 4u);

  const uint16_t kImplicitOuterLayerOrder =
      ClampTo<uint16_t>(CascadeLayerMap::kImplicitOuterLayerOrder);

  // div { display: block }
  EXPECT_TRUE(properties[0].properties->HasProperty(CSSPropertyID::kDisplay));
  EXPECT_EQ(kImplicitOuterLayerOrder, properties[0].data_.layer_order);
  EXPECT_EQ(properties[0].data_.origin, CascadeOrigin::kUserAgent);

  // div { unicode-bidi: isolate; }
  EXPECT_TRUE(
      properties[1].properties->HasProperty(CSSPropertyID::kUnicodeBidi));
  EXPECT_EQ(kImplicitOuterLayerOrder, properties[1].data_.layer_order);
  EXPECT_EQ(properties[1].data_.origin, CascadeOrigin::kUserAgent);

  // @layer bar { :host { font-size: 16px } }
  EXPECT_TRUE(properties[2].properties->HasProperty(CSSPropertyID::kFontSize));
  EXPECT_EQ(0u, properties[2].data_.layer_order);
  EXPECT_EQ(properties[2].data_.origin, CascadeOrigin::kAuthor);
  EXPECT_EQ(match_result.ScopeFromTreeOrder(properties[2].data_.tree_order),
            GetElementById("host")->GetShadowRoot());

  // @layer foo { #host { color: green } }
  EXPECT_TRUE(properties[3].properties->HasProperty(CSSPropertyID::kColor));
  EXPECT_EQ(0u, properties[3].data_.layer_order);
  EXPECT_EQ(match_result.ScopeFromTreeOrder(properties[3].data_.tree_order),
            &GetDocument());
}

// https://crbug.com/1313357
TEST_F(StyleResolverTest, CascadeLayersAfterModifyingAnotherSheet) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @layer {
        target { color: red; }
      }
    </style>
    <style id="addrule"></style>
    <target></target>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  GetElementById("addrule")->appendChild(
      GetDocument().createTextNode("target { font-size: 10px; }"));

  UpdateAllLifecyclePhasesForTest();

  ASSERT_TRUE(GetDocument().GetScopedStyleResolver()->GetCascadeLayerMap());

  StyleResolverState state(
      GetDocument(), *GetDocument().QuerySelector(AtomicString("target")));
  SelectorFilter filter;
  MatchResult match_result;
  ElementRuleCollector collector(state.ElementContext(), StyleRecalcContext(),
                                 filter, match_result,
                                 EInsideLink::kNotInsideLink);
  MatchAllRules(state, collector);
  const auto& properties = match_result.GetMatchedProperties();
  ASSERT_EQ(properties.size(), 2u);

  const uint16_t kImplicitOuterLayerOrder =
      ClampTo<uint16_t>(CascadeLayerMap::kImplicitOuterLayerOrder);

  // @layer { target { color: red } }"
  EXPECT_TRUE(properties[0].properties->HasProperty(CSSPropertyID::kColor));
  EXPECT_EQ(0u, properties[0].data_.layer_order);
  EXPECT_EQ(properties[0].data_.origin, CascadeOrigin::kAuthor);

  // target { font-size: 10px }
  EXPECT_TRUE(properties[1].properties->HasProperty(CSSPropertyID::kFontSize));
  EXPECT_EQ(kImplicitOuterLayerOrder, properties[1].data_.layer_order);
  EXPECT_EQ(properties[1].data_.origin, CascadeOrigin::kAuthor);
}

// https://crbug.com/1326791
TEST_F(StyleResolverTest, CascadeLayersAddLayersWithImportantDeclarations) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style id="addrule"></style>
    <target></target>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  GetElementById("addrule")->appendChild(GetDocument().createTextNode(
      "@layer { target { font-size: 20px !important; } }"
      "@layer { target { font-size: 10px !important; } }"));

  UpdateAllLifecyclePhasesForTest();

  ASSERT_TRUE(GetDocument().GetScopedStyleResolver()->GetCascadeLayerMap());

  StyleResolverState state(
      GetDocument(), *GetDocument().QuerySelector(AtomicString("target")));
  SelectorFilter filter;
  MatchResult match_result;
  ElementRuleCollector collector(state.ElementContext(), StyleRecalcContext(),
                                 filter, match_result,
                                 EInsideLink::kNotInsideLink);
  MatchAllRules(state, collector);
  const auto& properties = match_result.GetMatchedProperties();
  ASSERT_EQ(properties.size(), 2u);

  // @layer { target { font-size: 20px !important } }
  EXPECT_TRUE(properties[0].properties->HasProperty(CSSPropertyID::kFontSize));
  EXPECT_TRUE(
      properties[0].properties->PropertyIsImportant(CSSPropertyID::kFontSize));
  EXPECT_EQ("20px", properties[0].properties->GetPropertyValue(
                        CSSPropertyID::kFontSize));
  EXPECT_EQ(0u, properties[0].data_.layer_order);
  EXPECT_EQ(properties[0].data_.origin, CascadeOrigin::kAuthor);

  // @layer { target { font-size: 10px !important } }
  EXPECT_TRUE(properties[1].properties->HasProperty(CSSPropertyID::kFontSize));
  EXPECT_TRUE(
      properties[1].properties->PropertyIsImportant(CSSPropertyID::kFontSize));
  EXPECT_EQ("10px", properties[1].properties->GetPropertyValue(
                        CSSPropertyID::kFontSize));
  EXPECT_EQ(1u, properties[1].data_.layer_order);
  EXPECT_EQ(properties[1].data_.origin, CascadeOrigin::kAuthor);
}

TEST_F(StyleResolverTest, CascadeLayeredPageRule) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @layer foo, bar;
      @layer bar {
        @page { margin-top: 100px; }
      }
      @layer foo {
        @page { margin-top: 50px; }
      }
    </style>
  )HTML");

  gfx::SizeF page_size(400, 400);
  GetDocument().GetFrame()->StartPrinting(WebPrintParams(page_size));
  GetDocument().View()->UpdateLifecyclePhasesForPrinting();

  WebPrintPageDescription description =
      GetDocument().GetPageDescription(/*page_index=*/0);

  // "bar" wins:
  EXPECT_EQ(100, description.margin_top);
}

TEST_F(StyleResolverTest, CascadeLayeredPageRuleVsSpecificity) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @layer foo {
        @page { margin-top: 50px; }
      }
      @layer foo {
        @page :first { margin-top: 100px; }
      }
    </style>
  )HTML");

  gfx::SizeF page_size(400, 400);
  GetDocument().GetFrame()->StartPrinting(WebPrintParams(page_size));
  GetDocument().View()->UpdateLifecyclePhasesForPrinting();

  WebPrintPageDescription description =
      GetDocument().GetPageDescription(/*page_index=*/0);

  // The rules are in the same layer, but the latter one has higher
  // specificity.
  EXPECT_EQ(100, description.margin_top);
}

// Same as previous test, but the first rule has higher specificity.
TEST_F(StyleResolverTest, CascadeLayeredPageRuleVsSpecificity_Reverse) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @layer foo {
        @page :first { margin-top: 100px; }
      }
      @layer foo {
        @page { margin-top: 50px; }
      }
    </style>
  )HTML");

  gfx::SizeF page_size(400, 400);
  GetDocument().GetFrame()->StartPrinting(WebPrintParams(page_size));
  GetDocument().View()->UpdateLifecyclePhasesForPrinting();

  WebPrintPageDescription description =
      GetDocument().GetPageDescription(/*page_index=*/0);

  // The rules are in the same layer, but the former one has higher
  // specificity.
  EXPECT_EQ(100, description.margin_top);
}

TEST_F(StyleResolverTest, BodyPropagationLayoutImageContain) {
  GetDocument().documentElement()->setAttribute(
      html_names::kStyleAttr,
      AtomicString("contain:size; display:inline-table; content:url(img);"));
  GetDocument().body()->SetInlineStyleProperty(CSSPropertyID::kBackgroundColor,
                                               "red");

  // Should not trigger DCHECK
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(Color::kTransparent,
            GetDocument().GetLayoutView()->Style().VisitedDependentColor(
                GetCSSPropertyBackgroundColor()));
}

TEST_F(StyleResolverTest, IsInertWithAttributeAndDialog) {
  Document& document = GetDocument();
  NonThrowableExceptionState exception_state;

  document.body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div inert>
      div_text
      <dialog>dialog_text</dialog>
    </div>
  )HTML");
  Element* html = document.documentElement();
  Element* body = document.body();
  Element* div = document.QuerySelector(AtomicString("div"));
  Node* div_text = div->firstChild();
  auto* dialog =
      To<HTMLDialogElement>(document.QuerySelector(AtomicString("dialog")));
  Node* dialog_text = dialog->firstChild();
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(html->GetComputedStyle()->IsInert());
  EXPECT_FALSE(body->GetComputedStyle()->IsInert());
  EXPECT_TRUE(div->GetComputedStyle()->IsInert());
  EXPECT_TRUE(div_text->GetLayoutObject()->Style().IsInert());
  EXPECT_EQ(dialog->GetComputedStyle(), nullptr);
  EXPECT_EQ(dialog_text->GetLayoutObject(), nullptr);

  div->SetBooleanAttribute(html_names::kInertAttr, false);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(html->GetComputedStyle()->IsInert());
  EXPECT_FALSE(body->GetComputedStyle()->IsInert());
  EXPECT_FALSE(div->GetComputedStyle()->IsInert());
  EXPECT_FALSE(div_text->GetLayoutObject()->Style().IsInert());
  EXPECT_EQ(dialog->GetComputedStyle(), nullptr);
  EXPECT_EQ(dialog_text->GetLayoutObject(), nullptr);

  dialog->showModal(exception_state);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(html->GetComputedStyle()->IsInert());
  EXPECT_TRUE(body->GetComputedStyle()->IsInert());
  EXPECT_TRUE(div->GetComputedStyle()->IsInert());
  EXPECT_TRUE(div_text->GetLayoutObject()->Style().IsInert());
  EXPECT_FALSE(dialog->GetComputedStyle()->IsInert());
  EXPECT_FALSE(dialog_text->GetLayoutObject()->Style().IsInert());

  div->SetBooleanAttribute(html_names::kInertAttr, true);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(html->GetComputedStyle()->IsInert());
  EXPECT_TRUE(body->GetComputedStyle()->IsInert());
  EXPECT_TRUE(div->GetComputedStyle()->IsInert());
  EXPECT_TRUE(div_text->GetLayoutObject()->Style().IsInert());
  EXPECT_FALSE(dialog->GetComputedStyle()->IsInert());
  EXPECT_FALSE(dialog_text->GetLayoutObject()->Style().IsInert());

  dialog->close();
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(html->GetComputedStyle()->IsInert());
  EXPECT_FALSE(body->GetComputedStyle()->IsInert());
  EXPECT_TRUE(div->GetComputedStyle()->IsInert());
  EXPECT_TRUE(div_text->GetLayoutObject()->Style().IsInert());
  EXPECT_EQ(dialog->GetComputedStyle(), nullptr);
  EXPECT_EQ(dialog_text->GetLayoutObject(), nullptr);
}

TEST_F(StyleResolverTest, IsInertWithDialogs) {
  Document& document = GetDocument();
  NonThrowableExceptionState exception_state;

  document.body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <dialog>
      dialog1_text
      <dialog>dialog2_text</dialog>
    </dialog>
    <div>
      <dialog>dialog3_text</dialog>
    </div>
  )HTML");
  StaticElementList* dialogs =
      document.QuerySelectorAll(AtomicString("dialog"));
  Element* html = document.documentElement();
  Element* body = document.body();
  auto* dialog1 = To<HTMLDialogElement>(dialogs->item(0));
  Node* dialog1_text = dialog1->firstChild();
  auto* dialog2 = To<HTMLDialogElement>(dialogs->item(1));
  Node* dialog2_text = dialog2->firstChild();
  Element* div = document.QuerySelector(AtomicString("div"));
  auto* dialog3 = To<HTMLDialogElement>(dialogs->item(2));
  Node* dialog3_text = dialog3->firstChild();
  UpdateAllLifecyclePhasesForTest();

  auto ExpectState0 = [&]() {
    EXPECT_FALSE(html->GetComputedStyle()->IsInert());
    EXPECT_FALSE(body->GetComputedStyle()->IsInert());
    EXPECT_EQ(dialog1->GetComputedStyle(), nullptr);
    EXPECT_EQ(dialog1_text->GetLayoutObject(), nullptr);
    EXPECT_EQ(dialog2->GetComputedStyle(), nullptr);
    EXPECT_EQ(dialog2_text->GetLayoutObject(), nullptr);
    EXPECT_FALSE(div->GetComputedStyle()->IsInert());
    EXPECT_EQ(dialog3->GetComputedStyle(), nullptr);
    EXPECT_EQ(dialog3_text->GetLayoutObject(), nullptr);
  };
  ExpectState0();

  dialog1->showModal(exception_state);
  UpdateAllLifecyclePhasesForTest();

  auto ExpectState1 = [&]() {
    EXPECT_TRUE(html->GetComputedStyle()->IsInert());
    EXPECT_TRUE(body->GetComputedStyle()->IsInert());
    EXPECT_FALSE(dialog1->GetComputedStyle()->IsInert());
    EXPECT_FALSE(dialog1_text->GetLayoutObject()->Style().IsInert());
    EXPECT_EQ(dialog2->GetComputedStyle(), nullptr);
    EXPECT_EQ(dialog2_text->GetLayoutObject(), nullptr);
    EXPECT_TRUE(div->GetComputedStyle()->IsInert());
    EXPECT_EQ(dialog3->GetComputedStyle(), nullptr);
    EXPECT_EQ(dialog3_text->GetLayoutObject(), nullptr);
  };
  ExpectState1();

  dialog2->showModal(exception_state);
  UpdateAllLifecyclePhasesForTest();

  auto ExpectState2 = [&]() {
    EXPECT_TRUE(html->GetComputedStyle()->IsInert());
    EXPECT_TRUE(body->GetComputedStyle()->IsInert());
    EXPECT_TRUE(dialog1->GetComputedStyle()->IsInert());
    EXPECT_TRUE(dialog1_text->GetLayoutObject()->Style().IsInert());
    EXPECT_FALSE(dialog2->GetComputedStyle()->IsInert());
    EXPECT_FALSE(dialog2_text->GetLayoutObject()->Style().IsInert());
    EXPECT_TRUE(div->GetComputedStyle()->IsInert());
    EXPECT_EQ(dialog3->GetComputedStyle(), nullptr);
    EXPECT_EQ(dialog3_text->GetLayoutObject(), nullptr);
  };
  ExpectState2();

  dialog3->showModal(exception_state);
  UpdateAllLifecyclePhasesForTest();

  auto ExpectState3 = [&]() {
    EXPECT_TRUE(html->GetComputedStyle()->IsInert());
    EXPECT_TRUE(body->GetComputedStyle()->IsInert());
    EXPECT_TRUE(dialog1->GetComputedStyle()->IsInert());
    EXPECT_TRUE(dialog1_text->GetLayoutObject()->Style().IsInert());
    EXPECT_TRUE(dialog2->GetComputedStyle()->IsInert());
    EXPECT_TRUE(dialog2_text->GetLayoutObject()->Style().IsInert());
    EXPECT_TRUE(div->GetComputedStyle()->IsInert());
    EXPECT_FALSE(dialog3->GetComputedStyle()->IsInert());
    EXPECT_FALSE(dialog3_text->GetLayoutObject()->Style().IsInert());
  };
  ExpectState3();

  dialog3->close();
  UpdateAllLifecyclePhasesForTest();

  ExpectState2();

  dialog2->close();
  UpdateAllLifecyclePhasesForTest();

  ExpectState1();

  dialog1->close();
  UpdateAllLifecyclePhasesForTest();

  ExpectState0();
}

static void EnterFullscreen(Document& document, Element& element) {
  LocalFrame::NotifyUserActivation(
      document.GetFrame(), mojom::UserActivationNotificationType::kTest);
  Fullscreen::RequestFullscreen(element);
  Fullscreen::DidResolveEnterFullscreenRequest(document, /*granted*/ true);
  EXPECT_EQ(Fullscreen::FullscreenElementFrom(document), element);
}

static void ExitFullscreen(Document& document) {
  Fullscreen::FullyExitFullscreen(document);
  Fullscreen::DidExitFullscreen(document);
  EXPECT_EQ(Fullscreen::FullscreenElementFrom(document), nullptr);
}

TEST_F(StyleResolverTest, IsInertWithFullscreen) {
  Document& document = GetDocument();
  document.body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div>
      div_text
      <span>span_text</span>
    </div>
    <p>p_text</p>
  )HTML");
  Element* html = document.documentElement();
  Element* body = document.body();
  Element* div = document.QuerySelector(AtomicString("div"));
  Node* div_text = div->firstChild();
  Element* span = document.QuerySelector(AtomicString("span"));
  Node* span_text = span->firstChild();
  Element* p = document.QuerySelector(AtomicString("p"));
  Node* p_text = p->firstChild();
  UpdateAllLifecyclePhasesForTest();

  auto ExpectState0 = [&]() {
    EXPECT_FALSE(html->GetComputedStyle()->IsInert());
    EXPECT_FALSE(body->GetComputedStyle()->IsInert());
    EXPECT_FALSE(div->GetComputedStyle()->IsInert());
    EXPECT_FALSE(div_text->GetLayoutObject()->Style().IsInert());
    EXPECT_FALSE(span->GetComputedStyle()->IsInert());
    EXPECT_FALSE(span_text->GetLayoutObject()->Style().IsInert());
    EXPECT_FALSE(p->GetComputedStyle()->IsInert());
    EXPECT_FALSE(p_text->GetLayoutObject()->Style().IsInert());
  };
  ExpectState0();

  EnterFullscreen(document, *div);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(html->GetComputedStyle()->IsInert());
  EXPECT_TRUE(body->GetComputedStyle()->IsInert());
  EXPECT_FALSE(div->GetComputedStyle()->IsInert());
  EXPECT_FALSE(div_text->GetLayoutObject()->Style().IsInert());
  EXPECT_FALSE(span->GetComputedStyle()->IsInert());
  EXPECT_FALSE(span_text->GetLayoutObject()->Style().IsInert());
  EXPECT_TRUE(p->GetComputedStyle()->IsInert());
  EXPECT_TRUE(p_text->GetLayoutObject()->Style().IsInert());

  EnterFullscreen(document, *span);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(html->GetComputedStyle()->IsInert());
  EXPECT_TRUE(body->GetComputedStyle()->IsInert());
  EXPECT_TRUE(div->GetComputedStyle()->IsInert());
  EXPECT_TRUE(div_text->GetLayoutObject()->Style().IsInert());
  EXPECT_FALSE(span->GetComputedStyle()->IsInert());
  EXPECT_FALSE(span_text->GetLayoutObject()->Style().IsInert());
  EXPECT_TRUE(p->GetComputedStyle()->IsInert());
  EXPECT_TRUE(p_text->GetLayoutObject()->Style().IsInert());

  EnterFullscreen(document, *p);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(html->GetComputedStyle()->IsInert());
  EXPECT_TRUE(body->GetComputedStyle()->IsInert());
  EXPECT_TRUE(div->GetComputedStyle()->IsInert());
  EXPECT_TRUE(div_text->GetLayoutObject()->Style().IsInert());
  EXPECT_TRUE(span->GetComputedStyle()->IsInert());
  EXPECT_TRUE(span_text->GetLayoutObject()->Style().IsInert());
  EXPECT_FALSE(p->GetComputedStyle()->IsInert());
  EXPECT_FALSE(p_text->GetLayoutObject()->Style().IsInert());

  ExitFullscreen(document);
  UpdateAllLifecyclePhasesForTest();

  ExpectState0();
}

TEST_F(StyleResolverTest, IsInertWithFrameAndFullscreen) {
  Document& document = GetDocument();
  document.body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div>div_text</div>
  )HTML");
  Element* html = document.documentElement();
  Element* body = document.body();
  Element* div = document.QuerySelector(AtomicString("div"));
  Node* div_text = div->firstChild();
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(html->GetComputedStyle()->IsInert());
  EXPECT_FALSE(body->GetComputedStyle()->IsInert());
  EXPECT_FALSE(div->GetComputedStyle()->IsInert());
  EXPECT_FALSE(div_text->GetLayoutObject()->Style().IsInert());

  EnterFullscreen(document, *div);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(html->GetComputedStyle()->IsInert());
  EXPECT_TRUE(body->GetComputedStyle()->IsInert());
  EXPECT_FALSE(div->GetComputedStyle()->IsInert());
  EXPECT_FALSE(div_text->GetLayoutObject()->Style().IsInert());

  EnterFullscreen(document, *body);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(html->GetComputedStyle()->IsInert());
  EXPECT_FALSE(body->GetComputedStyle()->IsInert());
  EXPECT_FALSE(div->GetComputedStyle()->IsInert());
  EXPECT_FALSE(div_text->GetLayoutObject()->Style().IsInert());

  EnterFullscreen(document, *html);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(html->GetComputedStyle()->IsInert());
  EXPECT_FALSE(body->GetComputedStyle()->IsInert());
  EXPECT_FALSE(div->GetComputedStyle()->IsInert());
  EXPECT_FALSE(div_text->GetLayoutObject()->Style().IsInert());
  ExitFullscreen(document);
}

TEST_F(StyleResolverTest, IsInertWithBackdrop) {
  Document& document = GetDocument();
  NonThrowableExceptionState exception_state;

  document.documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>:root:fullscreen::backdrop { --enable: true }</style>
    <dialog></dialog>
  )HTML");
  Element* html = document.documentElement();
  Element* body = document.body();
  auto* dialog =
      To<HTMLDialogElement>(document.QuerySelector(AtomicString("dialog")));

  auto IsBackdropInert = [](Element* element) {
    PseudoElement* backdrop = element->GetPseudoElement(kPseudoIdBackdrop);
    EXPECT_NE(backdrop, nullptr) << element;
    return backdrop->GetComputedStyle()->IsInert();
  };

  EnterFullscreen(document, *body);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(html->GetPseudoElement(kPseudoIdBackdrop), nullptr);
  EXPECT_FALSE(IsBackdropInert(body));
  EXPECT_EQ(dialog->GetPseudoElement(kPseudoIdBackdrop), nullptr);

  dialog->showModal(exception_state);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(html->GetPseudoElement(kPseudoIdBackdrop), nullptr);
  EXPECT_TRUE(IsBackdropInert(body));
  EXPECT_FALSE(IsBackdropInert(dialog));

  dialog->close();
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(html->GetPseudoElement(kPseudoIdBackdrop), nullptr);
  EXPECT_FALSE(IsBackdropInert(body));
  EXPECT_EQ(dialog->GetPseudoElement(kPseudoIdBackdrop), nullptr);

  EnterFullscreen(document, *html);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(IsBackdropInert(html));
  EXPECT_FALSE(IsBackdropInert(body));
  EXPECT_EQ(dialog->GetPseudoElement(kPseudoIdBackdrop), nullptr);

  dialog->showModal(exception_state);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(IsBackdropInert(html));
  EXPECT_TRUE(IsBackdropInert(body));
  EXPECT_FALSE(IsBackdropInert(dialog));
  ExitFullscreen(document);
}

TEST_F(StyleResolverTest, IsInertWithDialogAndFullscreen) {
  Document& document = GetDocument();
  NonThrowableExceptionState exception_state;

  document.body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div></div>
    <dialog></dialog>
  )HTML");
  Element* html = document.documentElement();
  Element* body = document.body();
  Element* div = document.QuerySelector(AtomicString("div"));
  auto* dialog =
      To<HTMLDialogElement>(document.QuerySelector(AtomicString("dialog")));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(html->GetComputedStyle()->IsInert());
  EXPECT_FALSE(body->GetComputedStyle()->IsInert());
  EXPECT_FALSE(div->GetComputedStyle()->IsInert());
  EXPECT_EQ(dialog->GetComputedStyle(), nullptr);

  EnterFullscreen(document, *div);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(html->GetComputedStyle()->IsInert());
  EXPECT_TRUE(body->GetComputedStyle()->IsInert());
  EXPECT_FALSE(div->GetComputedStyle()->IsInert());
  EXPECT_EQ(dialog->GetComputedStyle(), nullptr);

  dialog->showModal(exception_state);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(html->GetComputedStyle()->IsInert());
  EXPECT_TRUE(body->GetComputedStyle()->IsInert());
  EXPECT_TRUE(div->GetComputedStyle()->IsInert());
  EXPECT_FALSE(dialog->GetComputedStyle()->IsInert());

  dialog->close();
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(html->GetComputedStyle()->IsInert());
  EXPECT_TRUE(body->GetComputedStyle()->IsInert());
  EXPECT_FALSE(div->GetComputedStyle()->IsInert());
  EXPECT_EQ(dialog->GetComputedStyle(), nullptr);

  ExitFullscreen(document);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(html->GetComputedStyle()->IsInert());
  EXPECT_FALSE(body->GetComputedStyle()->IsInert());
  EXPECT_FALSE(div->GetComputedStyle()->IsInert());
  EXPECT_EQ(dialog->GetComputedStyle(), nullptr);

  dialog->showModal(exception_state);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(html->GetComputedStyle()->IsInert());
  EXPECT_TRUE(body->GetComputedStyle()->IsInert());
  EXPECT_TRUE(div->GetComputedStyle()->IsInert());
  EXPECT_FALSE(dialog->GetComputedStyle()->IsInert());

  EnterFullscreen(document, *div);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(html->GetComputedStyle()->IsInert());
  EXPECT_TRUE(body->GetComputedStyle()->IsInert());
  EXPECT_TRUE(div->GetComputedStyle()->IsInert());
  EXPECT_FALSE(dialog->GetComputedStyle()->IsInert());

  ExitFullscreen(document);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(html->GetComputedStyle()->IsInert());
  EXPECT_TRUE(body->GetComputedStyle()->IsInert());
  EXPECT_TRUE(div->GetComputedStyle()->IsInert());
  EXPECT_FALSE(dialog->GetComputedStyle()->IsInert());

  dialog->close();
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(html->GetComputedStyle()->IsInert());
  EXPECT_FALSE(body->GetComputedStyle()->IsInert());
  EXPECT_FALSE(div->GetComputedStyle()->IsInert());
  EXPECT_EQ(dialog->GetComputedStyle(), nullptr);
}

TEST_F(StyleResolverTestCQ, StyleRulesForElementContainerQuery) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #container { container-type: inline-size }
      @container (min-width: 1px) {
        #target { }
      }
      @container (min-width: 99999px) {
        #target { color: red }
      }
    </style>
    <div id="container">
      <div id="target"></div>
    </div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  auto* target = GetElementById("target");
  auto& resolver = GetDocument().GetStyleResolver();

  auto* rule_list =
      resolver.StyleRulesForElement(target, StyleResolver::kAuthorCSSRules);
  ASSERT_TRUE(rule_list);
  ASSERT_EQ(rule_list->size(), 1u)
      << "The empty #target rule in the container query should be collected";
  EXPECT_TRUE(rule_list->at(0)->Properties().IsEmpty())
      << "Check that it is in fact the empty rule";
}

TEST_F(StyleResolverTest, StyleRulesForSVGUseInstanceElement) {
  SetBodyInnerHTML(R"HTML(
      <style>
        rect { fill: green; }
      </style>
      <svg>
        <defs>
          <rect id="rect" width="100" height="100"></rect>
        </defs>
        <use id="use" href="#rect"></use>
      </svg>
    )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* use = GetElementById("use");
  ShadowRoot* shadow_root = use->UserAgentShadowRoot();
  Element* rect = shadow_root->getElementById(AtomicString("rect"));

  RuleIndexList* rule_list =
      GetDocument().GetStyleResolver().PseudoCSSRulesForElement(
          rect, kPseudoIdNone, g_null_atom, StyleResolver::kAuthorCSSRules);
  ASSERT_TRUE(rule_list);
  EXPECT_EQ(rule_list->size(), 1u)
      << "The rule from the corresponding element's scope should be collected";
}

TEST_F(StyleResolverTest, LegacyOverlapPerspectiveOrigin_Single) {
  SetBodyInnerHTML(R"HTML(
      <style>
        div {
          perspective-origin: 1px 2px;
        }
      </style>
      <div>target</div>
    )HTML");
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSLegacyPerspectiveOrigin))
      << "Not counted when only perspective-origin is used";
}

TEST_F(StyleResolverTest, LegacyOverlapPerspectiveOrigin_Order) {
  SetBodyInnerHTML(R"HTML(
      <style>
        div {
          -webkit-perspective-origin-x: 1px;
          -webkit-perspective-origin-y: 2px;
          perspective-origin: 3px 4px;
        }
      </style>
      <div>target</div>
    )HTML");
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSLegacyPerspectiveOrigin))
      << "Not counted when perspective-origin is last";
}

TEST_F(StyleResolverTest, LegacyOverlapPerspectiveOrigin_Values) {
  SetBodyInnerHTML(R"HTML(
      <style>
        div {
          perspective-origin: 1px 2px;
          -webkit-perspective-origin-x: 1px;
          -webkit-perspective-origin-y: 2px;
        }
      </style>
      <div>target</div>
    )HTML");
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSLegacyPerspectiveOrigin))
      << "Not counted when values are the same";
}

TEST_F(StyleResolverTest, LegacyOverlapPerspectiveOrigin_Last) {
  SetBodyInnerHTML(R"HTML(
      <style>
        div {
          perspective-origin: 1px 2px;
          -webkit-perspective-origin-x: 3px;
          -webkit-perspective-origin-y: 4px;
        }
      </style>
      <div>target</div>
    )HTML");
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSLegacyPerspectiveOrigin))
      << "Counted when -webkit-perspective-* is last with different values";
}

TEST_F(StyleResolverTest, LegacyOverlapTransformOrigin_Single) {
  SetBodyInnerHTML(R"HTML(
      <style>
        div {
          transform-origin: 1px 2px 3px;
        }
      </style>
      <div>target</div>
    )HTML");
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSLegacyTransformOrigin))
      << "Not counted when only transform-origin is used";
}

TEST_F(StyleResolverTest, LegacyOverlapTransformOrigin_Order) {
  SetBodyInnerHTML(R"HTML(
      <style>
        div {
          -webkit-transform-origin-x: 1px;
          -webkit-transform-origin-y: 2px;
          -webkit-transform-origin-z: 3px;
          transform-origin: 4px 5px 6px;
        }
      </style>
      <div>target</div>
    )HTML");
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSLegacyTransformOrigin))
      << "Not counted when transform-origin is last";
}

TEST_F(StyleResolverTest, LegacyOverlapTransformOrigin_Values) {
  SetBodyInnerHTML(R"HTML(
      <style>
        div {
          transform-origin: 1px 2px 3px;
          -webkit-transform-origin-x: 1px;
          -webkit-transform-origin-y: 2px;
          -webkit-transform-origin-z: 3px;
        }
      </style>
      <div>target</div>
    )HTML");
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSLegacyTransformOrigin))
      << "Not counted when values are the same";
}

TEST_F(StyleResolverTest, LegacyOverlapTransformOrigin_Last) {
  SetBodyInnerHTML(R"HTML(
      <style>
        div {
          transform-origin: 1px 2px 3px;
          -webkit-transform-origin-x: 4px;
          -webkit-transform-origin-y: 5px;
          -webkit-transform-origin-z: 6px;
        }
      </style>
      <div>target</div>
    )HTML");
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSLegacyTransformOrigin))
      << "Counted when -webkit-transform-origin-* is last with different "
         "values";
}

TEST_F(StyleResolverTest, LegacyOverlapBorderImage_Single) {
  SetBodyInnerHTML(R"HTML(
      <style>
        div {
          border-image: url("#a") 1 fill / 2 / 3 round;
        }
      </style>
      <div>target</div>
    )HTML");
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSLegacyBorderImage))
      << "Not counted when only border-image is used";
}

TEST_F(StyleResolverTest, LegacyOverlapBorderImage_Order) {
  SetBodyInnerHTML(R"HTML(
      <style>
        div {
          -webkit-border-image: url("#b") 2 fill / 3 / 4 round;
          border-image: url("#a") 1 fill / 2 / 3 round;
        }
      </style>
      <div>target</div>
    )HTML");
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSLegacyBorderImage))
      << "Not counted when border-image is last";
}

TEST_F(StyleResolverTest, LegacyOverlapBorderImage_Values) {
  SetBodyInnerHTML(R"HTML(
      <style>
        div {
          border-image: url("#a") 1 fill / 2 / 3 round;
          -webkit-border-image: url("#a") 1 fill / 2 / 3 round;
        }
      </style>
      <div>target</div>
    )HTML");
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSLegacyBorderImage))
      << "Not counted when values are the same";
}

TEST_F(StyleResolverTest, LegacyOverlapBorderImage_Last_Source) {
  SetBodyInnerHTML(R"HTML(
      <style>
        div {
          border-image: url("#a") 1 fill / 2 / 3 round;
          -webkit-border-image: url("#b") 1 fill / 2 / 3 round;
        }
      </style>
      <div>target</div>
    )HTML");
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSLegacyBorderImage))
      << "Counted when border-image-source differs";
}

TEST_F(StyleResolverTest, LegacyOverlapBorderImage_Last_Slice) {
  SetBodyInnerHTML(R"HTML(
      <style>
        div {
          border-image: url("#a") 1 fill / 2 / 3 round;
          -webkit-border-image: url("#a") 2 fill / 2 / 3 round;
        }
      </style>
      <div>target</div>
    )HTML");
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSLegacyBorderImage))
      << "Counted when border-image-slice differs";
}

TEST_F(StyleResolverTest, LegacyOverlapBorderImage_Last_SliceFill) {
  SetBodyInnerHTML(R"HTML(
      <style>
        div {
          border-image: url("#a") 1 / 2 / 3 round;
          -webkit-border-image: url("#a") 1 fill / 2 / 3 round;
        }
      </style>
      <div>target</div>
    )HTML");
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSLegacyBorderImage))
      << "Counted when the fill keyword of border-image-slice differs";
}

TEST_F(StyleResolverTest, LegacyOverlapBorderImage_SliceFillImplicit) {
  SetBodyInnerHTML(R"HTML(
      <style>
        div {
          border-image: url("#a") 1 / 2 / 3 round;
          -webkit-border-image: url("#a") 1 / 2 / 3 round;
        }
      </style>
      <div>target</div>
    )HTML");
  // Note that -webkit-border-image implicitly adds "fill", but
  // border-image does not.
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSLegacyBorderImage))
      << "Counted when fill-less values are the same";
}

TEST_F(StyleResolverTest, LegacyOverlapBorderImage_Last_Width) {
  SetBodyInnerHTML(R"HTML(
      <style>
        div {
          border-image: url("#a") 1 fill / 2 / 3 round;
          -webkit-border-image: url("#a") 1 fill / 5 / 3 round;
        }
      </style>
      <div>target</div>
    )HTML");
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSLegacyBorderImage))
      << "Counted when border-image-slice differs";
}

TEST_F(StyleResolverTest, LegacyOverlapBorderImage_Last_Outset) {
  SetBodyInnerHTML(R"HTML(
      <style>
        div {
          border-image: url("#a") 1 fill / 2 / 3 round;
          -webkit-border-image: url("#a") 1 fill / 2 / 5 round;
        }
      </style>
      <div>target</div>
    )HTML");
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSLegacyBorderImage))
      << "Counted when border-image-outset differs";
}

TEST_F(StyleResolverTest, LegacyOverlapBorderImage_Last_Repeat) {
  SetBodyInnerHTML(R"HTML(
      <style>
        div {
          border-image: url("#a") 1 fill / 2 / 3 round;
          -webkit-border-image: url("#a") 1 fill / 2 / 3 space;
        }
      </style>
      <div>target</div>
    )HTML");
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSLegacyBorderImage))
      << "Counted when border-image-repeat differs";
}

TEST_F(StyleResolverTest, LegacyOverlapBorderImageWidth_Single) {
  SetBodyInnerHTML(R"HTML(
    <style>
      div {
        border: 1px solid black;
      }
    </style>
    <div>target</div>
  )HTML");
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSLegacyBorderImageWidth))
      << "Not counted when only border is used";
}

TEST_F(StyleResolverTest, LegacyOverlapBorderImageWidth_Order) {
  SetBodyInnerHTML(R"HTML(
    <style>
      div {
        -webkit-border-image: url("#b") 2 fill / 3px / 4 round;
        border: 1px solid black;
      }
    </style>
    <div>target</div>
  )HTML");
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSLegacyBorderImageWidth))
      << "Not counted when border is last";
}

TEST_F(StyleResolverTest, LegacyOverlapBorderImageWidth_Values) {
  SetBodyInnerHTML(R"HTML(
    <style>
      div {
        border: 1px solid black;
        -webkit-border-image: url("#b") 2 fill / 1px / 4 round;
      }
    </style>
    <div>target</div>
  )HTML");
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSLegacyBorderImageWidth))
      << "Not counted when values are the same";
}

TEST_F(StyleResolverTest, LegacyOverlapBorderImageWidth_Last_Border) {
  SetBodyInnerHTML(R"HTML(
      <style>
        div {
          border: 1px solid black;
          -webkit-border-image: url("#a") 1 fill / 2px / 3 round;
        }
      </style>
      <div>target</div>
    )HTML");
  // Since -webkit-border-image also sets border-width, we would normally
  // expect TRUE here. However, StyleCascade always applies
  // -webkit-border-image *first*, and does not do anything to prevent
  // border-width properties from also being applied. Hence border-width
  // always wins.
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSLegacyBorderImageWidth))
      << "Not even counted when -webkit-border-image is last";
}

TEST_F(StyleResolverTest, LegacyOverlapBorderImageWidth_Last_Style) {
  // Note that border-style is relevant here because the used border-width
  // is 0px if we don'y have any border-style. See e.g.
  // ComputedStyle::BorderLeftWidth.
  SetBodyInnerHTML(R"HTML(
      <style>
        div {
          border-style: solid;
          -webkit-border-image: url("#b") 1 fill / 2px / 3 round;
        }
      </style>
      <div>target</div>
    )HTML");
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSLegacyBorderImageWidth))
      << "Counted when -webkit-border-image is last and there's no "
         "border-width";
}

TEST_F(StyleResolverTest, PositionTryStylesBasic_Cascade) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @position-try --f1 { left: 100px; }
      @position-try --f2 { top: 100px; }
      @position-try --f3 { inset: 50px; }
      #target {
        position: absolute;
        position-try-fallbacks: --f1, --f2, --f3;
      }
    </style>
    <div id="target"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target");
  const ComputedStyle* base_style = target->GetComputedStyle();
  ASSERT_TRUE(base_style);
  EXPECT_EQ(Length::Auto(), GetTop(*base_style));
  EXPECT_EQ(Length::Auto(), GetLeft(*base_style));

  UpdateStyleAndLayoutTreeForOutOfFlow(*target, AtomicString("--f1"));
  const ComputedStyle* try1 = target->GetComputedStyle();
  ASSERT_TRUE(try1);
  EXPECT_EQ(Length::Auto(), GetTop(*try1));
  EXPECT_EQ(Length::Fixed(100), GetLeft(*try1));

  UpdateStyleAndLayoutTreeForOutOfFlow(*target, AtomicString("--f2"));
  const ComputedStyle* try2 = target->GetComputedStyle();
  ASSERT_TRUE(try2);
  EXPECT_EQ(Length::Fixed(100), GetTop(*try2));
  EXPECT_EQ(Length::Auto(), GetLeft(*try2));

  // Shorthand should also work
  UpdateStyleAndLayoutTreeForOutOfFlow(*target, AtomicString("--f3"));
  const ComputedStyle* try3 = target->GetComputedStyle();
  ASSERT_TRUE(try3);
  EXPECT_EQ(Length::Fixed(50), GetTop(*try3));
  EXPECT_EQ(Length::Fixed(50), GetLeft(*try3));
  EXPECT_EQ(Length::Fixed(50), GetBottom(*try3));
  EXPECT_EQ(Length::Fixed(50), GetRight(*try3));
}

TEST_F(StyleResolverTest, PositionTryStylesResolveLogicalProperties_Cascade) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @position-try --f1 { inset-inline-start: 100px; }
      @position-try --f2 { inset-block: 100px 90px; }
      #target {
        position: absolute;
        writing-mode: vertical-rl;
        direction: rtl;
        inset: 50px;
        position-try-fallbacks: --f1, --f2;
      }
    </style>
    <div id="target"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target");
  const ComputedStyle* base_style = target->GetComputedStyle();
  ASSERT_TRUE(base_style);
  EXPECT_EQ(Length::Fixed(50), GetTop(*base_style));
  EXPECT_EQ(Length::Fixed(50), GetLeft(*base_style));
  EXPECT_EQ(Length::Fixed(50), GetBottom(*base_style));
  EXPECT_EQ(Length::Fixed(50), GetRight(*base_style));

  // 'inset-inline-start' should resolve to 'bottom'
  UpdateStyleAndLayoutTreeForOutOfFlow(*target, AtomicString("--f1"));
  const ComputedStyle* try1 = target->GetComputedStyle();
  ASSERT_TRUE(try1);
  EXPECT_EQ(Length::Fixed(50), GetTop(*try1));
  EXPECT_EQ(Length::Fixed(50), GetLeft(*try1));
  EXPECT_EQ(Length::Fixed(100), GetBottom(*try1));
  EXPECT_EQ(Length::Fixed(50), GetRight(*try1));

  // 'inset-block' with two parameters should set 'right' and then 'left'
  UpdateStyleAndLayoutTreeForOutOfFlow(*target, AtomicString("--f2"));
  const ComputedStyle* try2 = target->GetComputedStyle();
  ASSERT_TRUE(try2);
  EXPECT_EQ(Length::Fixed(50), GetTop(*try2));
  EXPECT_EQ(Length::Fixed(90), GetLeft(*try2));
  EXPECT_EQ(Length::Fixed(50), GetBottom(*try2));
  EXPECT_EQ(Length::Fixed(100), GetRight(*try2));
}

TEST_F(StyleResolverTest, PositionTryStylesResolveRelativeLengthUnits_Cascade) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @position-try --f1 { top: 2em; }
      #target {
        position: absolute;
        font-size: 20px;
        position-try-fallbacks: --f1;
      }
    </style>
    <div id="target"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target");
  const ComputedStyle* base_style = target->GetComputedStyle();
  ASSERT_TRUE(base_style);
  EXPECT_EQ(Length::Auto(), GetTop(*base_style));

  // '2em' should resolve to '40px'
  UpdateStyleAndLayoutTreeForOutOfFlow(*target, AtomicString("--f1"));
  const ComputedStyle* try1 = target->GetComputedStyle();
  ASSERT_TRUE(try1);
  EXPECT_EQ(Length::Fixed(40), GetTop(*try1));
}

TEST_F(StyleResolverTest, PositionTryStylesInBeforePseudoElement_Cascade) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @position-try --f1 { top: 50px; }
      #target::before {
        display: block;
        content: 'before';
        position: absolute;
        position-try-fallbacks: --f1;
      }
    </style>
    <div id="target"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target");
  Element* before = target->GetPseudoElement(kPseudoIdBefore);
  ASSERT_TRUE(before);

  const ComputedStyle* base_style = before->GetComputedStyle();
  ASSERT_TRUE(base_style);
  EXPECT_EQ(Length::Auto(), GetTop(*base_style));

  // 'position-try-fallbacks' applies to ::before pseudo-element.
  UpdateStyleAndLayoutTreeForOutOfFlow(*before, AtomicString("--f1"));
  const ComputedStyle* try1 = before->GetComputedStyle();
  ASSERT_TRUE(try1);
  EXPECT_EQ(Length::Fixed(50), GetTop(*try1));
}

TEST_F(StyleResolverTest, PositionTryStylesCSSWideKeywords_Cascade) {
  SetBodyInnerHTML(R"HTML(
    <style>
      /* 'revert' and 'revert-layer' are already rejected by parser */
      @position-try --f1 { top: initial }
      @position-try --f2 { left: inherit }
      @position-try --f3 { right: unset }
      #target {
        position: absolute;
        inset: 50px;
        position-try-fallbacks: --f1, --f2, --f3;
      }
      #container {
        position: absolute;
        inset: 100px;
      }
    </style>
    <div id="container">
      <div id="target"></div>
    </div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target");
  const ComputedStyle* base_style = target->GetComputedStyle();
  ASSERT_TRUE(base_style);
  EXPECT_EQ(Length::Fixed(50), GetTop(*base_style));
  EXPECT_EQ(Length::Fixed(50), GetLeft(*base_style));
  EXPECT_EQ(Length::Fixed(50), GetBottom(*base_style));
  EXPECT_EQ(Length::Fixed(50), GetRight(*base_style));

  UpdateStyleAndLayoutTreeForOutOfFlow(*target, AtomicString("--f1"));
  const ComputedStyle* try1 = target->GetComputedStyle();
  ASSERT_TRUE(try1);
  EXPECT_EQ(Length::Auto(), GetTop(*try1));
  EXPECT_EQ(Length::Fixed(50), GetLeft(*try1));
  EXPECT_EQ(Length::Fixed(50), GetBottom(*try1));
  EXPECT_EQ(Length::Fixed(50), GetRight(*try1));

  UpdateStyleAndLayoutTreeForOutOfFlow(*target, AtomicString("--f2"));
  const ComputedStyle* try2 = target->GetComputedStyle();
  ASSERT_TRUE(try2);
  EXPECT_EQ(Length::Fixed(50), GetTop(*try2));
  EXPECT_EQ(Length::Fixed(100), GetLeft(*try2));
  EXPECT_EQ(Length::Fixed(50), GetBottom(*try2));
  EXPECT_EQ(Length::Fixed(50), GetRight(*try2));

  UpdateStyleAndLayoutTreeForOutOfFlow(*target, AtomicString("--f3"));
  const ComputedStyle* try3 = target->GetComputedStyle();
  ASSERT_TRUE(try3);
  EXPECT_EQ(Length::Fixed(50), GetTop(*try3));
  EXPECT_EQ(Length::Fixed(50), GetLeft(*try3));
  EXPECT_EQ(Length::Fixed(50), GetBottom(*try3));
  EXPECT_EQ(Length::Auto(), GetRight(*try3));
}

TEST_F(StyleResolverTest, PositionTryPropertyValueChange_Cascade) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @position-try --foo { top: 100px }
      @position-try --bar { left: 100px }
      #target {
        position: absolute;
        position-try-fallbacks: --foo;
      }
    </style>
    <div id="target"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target");

  {
    const ComputedStyle* base_style = target->GetComputedStyle();
    ASSERT_TRUE(base_style);
    EXPECT_EQ(Length::Auto(), GetTop(*base_style));
    EXPECT_EQ(Length::Auto(), GetLeft(*base_style));

    UpdateStyleAndLayoutTreeForOutOfFlow(*target, AtomicString("--foo"));
    const ComputedStyle* fallback = target->GetComputedStyle();
    ASSERT_TRUE(fallback);
    EXPECT_EQ(Length::Fixed(100), GetTop(*fallback));
    EXPECT_EQ(Length::Auto(), GetLeft(*fallback));
  }

  target->SetInlineStyleProperty(CSSPropertyID::kPositionTryFallbacks, "--bar");
  UpdateAllLifecyclePhasesForTest();

  {
    const ComputedStyle* base_style = target->GetComputedStyle();
    ASSERT_TRUE(base_style);
    EXPECT_EQ(Length::Auto(), GetTop(*base_style));
    EXPECT_EQ(Length::Auto(), GetLeft(*base_style));

    UpdateStyleAndLayoutTreeForOutOfFlow(*target, AtomicString("--bar"));
    const ComputedStyle* fallback = target->GetComputedStyle();
    ASSERT_TRUE(fallback);
    ASSERT_TRUE(fallback);
    EXPECT_EQ(Length::Auto(), GetTop(*fallback));
    EXPECT_EQ(Length::Fixed(100), GetLeft(*fallback));
  }
}

TEST_F(StyleResolverTest, PositionTry_PaintInvalidation) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @position-try --f1 { left: 2222222px; }
      @position-try --f2 { left: 3333333px; }
      @position-try --f3 { top: 100px; left: 0; }
      #target {
        position: absolute;
        left: 1111111px;
        position-try-fallbacks: --f1, --f2, --f3;
      }
    </style>
    <div id="target"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target");
  const ComputedStyle* style = target->GetComputedStyle();
  ASSERT_TRUE(style);
  EXPECT_EQ(Length::Fixed(100), GetTop(*style));
  EXPECT_EQ(Length::Fixed(0), GetLeft(*style));

  EXPECT_FALSE(target->GetLayoutObject()->NeedsLayout());

  // Invalidate paint (but not layout).
  target->SetInlineStyleProperty(CSSPropertyID::kBackgroundColor, "green");
  target->GetDocument().UpdateStyleAndLayoutTreeForThisDocument();

  EXPECT_FALSE(target->GetLayoutObject()->NeedsLayout());
  EXPECT_TRUE(target->GetLayoutObject()->ShouldCheckForPaintInvalidation());
}

TEST_F(StyleResolverTest, TrySet_Basic) {
  SetBodyInnerHTML(R"HTML(
    <style>
      div {
        position: absolute;
        left: 10px;
      }
    </style>
    <div id=div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* div = GetElementById("div");
  ASSERT_TRUE(div);
  EXPECT_EQ("10px", ComputedValue("left", div->ComputedStyleRef()));
  EXPECT_EQ("auto", ComputedValue("right", div->ComputedStyleRef()));

  // Resolving a style with some try set stored on Element,
  // should cause that set to be added to the cascade.

  const CSSPropertyValueSet* try_set =
      css_test_helpers::ParseDeclarationBlock(R"CSS(
      left: 20px;
      right: 30px;
  )CSS");
  ASSERT_TRUE(try_set);

  const ComputedStyle* try_style =
      StyleForId("div", StyleRecalcContext{.try_set = try_set});
  ASSERT_TRUE(try_style);
  EXPECT_EQ("20px", ComputedValue("left", *try_style));
  EXPECT_EQ("30px", ComputedValue("right", *try_style));
}

TEST_F(StyleResolverTest, TrySet_RevertLayer) {
  SetBodyInnerHTML(R"HTML(
    <style>
      div {
        position: absolute;
        left: 10px;
      }
    </style>
    <div id=div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* div = GetElementById("div");
  ASSERT_TRUE(div);

  // Declarations from the try set should appear in a separate layer.

  const CSSPropertyValueSet* try_set =
      css_test_helpers::ParseDeclarationBlock(R"CSS(
      left: revert-layer;
      right: 30px;
  )CSS");
  ASSERT_TRUE(try_set);

  const ComputedStyle* try_style =
      StyleForId("div", StyleRecalcContext{.try_set = try_set});
  ASSERT_TRUE(try_style);
  EXPECT_EQ("10px", ComputedValue("left", *try_style));
  EXPECT_EQ("30px", ComputedValue("right", *try_style));
}

TEST_F(StyleResolverTest, TrySet_Revert) {
  SetBodyInnerHTML(R"HTML(
    <style>
      div {
        position: absolute;
        left: 10px;
      }
    </style>
    <div id=div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* div = GetElementById("div");
  ASSERT_TRUE(div);

  // Declarations from the try set should appear in the author origin.

  const CSSPropertyValueSet* try_set =
      css_test_helpers::ParseDeclarationBlock(R"CSS(
      left: revert;
      right: 30px;
  )CSS");
  ASSERT_TRUE(try_set);

  const ComputedStyle* try_style =
      StyleForId("div", StyleRecalcContext{.try_set = try_set});
  ASSERT_TRUE(try_style);
  EXPECT_EQ("auto", ComputedValue("left", *try_style));
  EXPECT_EQ("30px", ComputedValue("right", *try_style));
}

TEST_F(StyleResolverTest, TrySet_NonAbsPos) {
  SetBodyInnerHTML(R"HTML(
    <style>
      div {
        position: static;
        left: 10px;
      }
    </style>
    <div id=div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* div = GetElementById("div");
  ASSERT_TRUE(div);

  // Declarations from the try set should only apply when absolutely positioned.
  // If not absolutely positioned, they should behave as 'revert-layer'.

  const CSSPropertyValueSet* try_set =
      css_test_helpers::ParseDeclarationBlock(R"CSS(
      left: 20px;
      right: 30px;
  )CSS");
  ASSERT_TRUE(try_set);

  const ComputedStyle* try_style =
      StyleForId("div", StyleRecalcContext{.try_set = try_set});
  ASSERT_TRUE(try_style);
  EXPECT_EQ("10px", ComputedValue("left", *try_style));
  EXPECT_EQ("auto", ComputedValue("right", *try_style));
}

TEST_F(StyleResolverTest, TrySet_NonAbsPosDynamic) {
  SetBodyInnerHTML(R"HTML(
    <style>
      div {
        position: absolute;
        left: 10px;
      }
    </style>
    <div id=div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* div = GetElementById("div");
  ASSERT_TRUE(div);
  EXPECT_EQ("10px", ComputedValue("left", div->ComputedStyleRef()));
  EXPECT_EQ("auto", ComputedValue("right", div->ComputedStyleRef()));

  // Declarations from the try set should only apply when absolutely positioned,
  // including the cases where 'position' changes in the same style resolve.

  const CSSPropertyValueSet* try_set =
      css_test_helpers::ParseDeclarationBlock(R"CSS(
      left: 20px;
      right: 30px;
  )CSS");
  ASSERT_TRUE(try_set);

  div->SetInlineStyleProperty(CSSPropertyID::kPosition, "static");
  const ComputedStyle* try_style =
      StyleForId("div", StyleRecalcContext{.try_set = try_set});
  ASSERT_TRUE(try_style);
  EXPECT_EQ("10px", ComputedValue("left", *try_style));
  EXPECT_EQ("auto", ComputedValue("right", *try_style));
}

TEST_F(StyleResolverTest, TryTacticsSet_Flip) {
  SetBodyInnerHTML(R"HTML(
    <style>
      div {
        position: absolute;
        left: 10px;
        right: 20px;
      }
    </style>
    <div id=div></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* div = GetElementById("div");
  ASSERT_TRUE(div);
  EXPECT_EQ("10px", ComputedValue("left", div->ComputedStyleRef()));
  EXPECT_EQ("20px", ComputedValue("right", div->ComputedStyleRef()));

  const CSSPropertyValueSet* try_set =
      css_test_helpers::ParseDeclarationBlock(R"CSS(
      left: 100px;
      right: 200px;
  )CSS");
  ASSERT_TRUE(try_set);

  // Add a try-tactics set which flips left and right.
  auto* try_tactics_set =
      MakeGarbageCollected<MutableCSSPropertyValueSet>(kHTMLStandardMode);
  try_tactics_set->SetProperty(
      CSSPropertyID::kLeft, *MakeGarbageCollected<cssvalue::CSSFlipRevertValue>(
                                CSSPropertyID::kRight, TryTacticTransform()));
  try_tactics_set->SetProperty(
      CSSPropertyID::kRight,
      *MakeGarbageCollected<cssvalue::CSSFlipRevertValue>(
          CSSPropertyID::kLeft, TryTacticTransform()));
  ASSERT_TRUE(try_tactics_set);

  AnchorEvaluatorImpl anchor_evaluator(
      *div->GetLayoutBox(),
      /*anchor_map=*/nullptr,
      /*implicit_anchor=*/nullptr,
      /*containing_block=*/nullptr,
      /*actual_containing_block=*/nullptr,
      /*grid_layout_data=*/nullptr,
      {WritingMode::kHorizontalTb, TextDirection::kLtr},
      /*container_size=*/LogicalSize(),
      /*container_rect=*/LogicalRect(),
      /*scroll_rect=*/std::nullopt);
  const ComputedStyle* try_style = StyleForId(
      "div", StyleRecalcContext{.anchor_evaluator = &anchor_evaluator,
                                .try_set = try_set,
                                .try_tactics_set = try_tactics_set});
  ASSERT_TRUE(try_style);
  EXPECT_EQ("200px", ComputedValue("left", *try_style));
  EXPECT_EQ("100px", ComputedValue("right", *try_style));
}

TEST_F(StyleResolverTest,
       PseudoElementWithAnimationAndOriginatingElementStyleChange) {
  SetBodyInnerHTML(R"HTML(
      <style>
        div {
          width:100px;
          height:100px;
          background:red;
        }
        div:before {
          content:"blahblahblah";
          background:blue;
          transition:all 1s;
        }
        .content:before {
          content:"blahblah";
        }
        .color:before {
          background:red;
        }
      </style>
      <div class="content color" id="target"></div>
    )HTML");

  UpdateAllLifecyclePhasesForTest();

  auto* element = GetElementById("target");
  ASSERT_TRUE(element);
  auto* before = element->GetPseudoElement(kPseudoIdBefore);
  ASSERT_TRUE(before);

  // Remove the color class to start an animation.
  NonThrowableExceptionState exception_state;
  element->classList().remove({"color"}, exception_state);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(before->GetElementAnimations());

  // Trigger a style invalidation for the transition animation and remove the
  // class from the originating element. The latter should reset the animation
  // bit.
  before->SetNeedsAnimationStyleRecalc();
  EXPECT_TRUE(before->GetElementAnimations()->IsAnimationStyleChange());
  element->classList().remove({"content"}, exception_state);
  EXPECT_TRUE(element->NeedsStyleRecalc());

  // Element::RecalcOwnStyle should detect that the style change on the
  // "target" ancestor node requires re-computing the base style for the
  // pseudo-element and skip the optimization for animation style change.
  UpdateAllLifecyclePhasesForTest();
}

TEST_F(StyleResolverTest, CustomScrollbarStyleAfterInitialStyleInvalidation) {
  SetBodyInnerHTML(R"HTML(
    <style>
      ::-webkit-scrollbar { width: 12px; }
      ::-webkit-scrollbar-thumb { background: #888; }
      ::-webkit-scrollbar-thumb:window-inactive { background: #ccc; }
      body { height: 200vh; overflow: scroll; }
    </style>
    <div>content</div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  // Invalidate the initial style (simulates what happens during a zoom or
  // settings change).
  GetDocument().GetStyleEngine().InvalidateInitialStyle();

  // Trigger a window active state change, which forces custom scrollbars
  // to be invalidated and then re-resolved.
  // This should not crash.
  GetPage().GetFocusController().SetActive(false);
  GetPage().GetFocusController().SetActive(true);
}

TEST_F(StyleResolverTestCQ, ContainerUnitContext) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #container, #div { container-type:size; }
      #container {
        width: 200px;
        height: 200px;
      }
      #between {
        width: 150px;
        height: 150px;
      }
      #div {
        width: 100px;
        height: 100px;
      }
    </style>
    <div id="container">
      <div id="between">
        <div id="div"></div>
      </div>
    </div>
  )HTML");

  Element* div = GetElementById("div");
  ASSERT_TRUE(div);

  // Don't provide a StyleRecalcContext here.
  StyleResolverState state(GetDocument(), *div);

  // To make UpdateLengthConversionData happen.
  state.CreateNewClonedStyle(div->ComputedStyleRef());

  EXPECT_DOUBLE_EQ(200.0, state.CssToLengthConversionData().ContainerWidth());
  EXPECT_DOUBLE_EQ(200.0, state.CssToLengthConversionData().ContainerHeight());
}

TEST_F(StyleResolverTest, ScopedAnchorName) {
  GetDocument().documentElement()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <div id="outer-anchor" style="anchor-name: --outer"></div>
    <style>#host::part(anchor) { anchor-name: --part; }</style>
    <div id="host">
      <template shadowrootmode=open>
        <style>:host { anchor-name: --host; }</style>
        <div id="part" part="anchor"></div>
        <div id="inner-anchor" style="anchor-name: --inner"></div>
      </template>
    </div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* outer_anchor = GetElementById("outer-anchor");
  Element* host = GetElementById("host");
  ShadowRoot* shadow = host->GetShadowRoot();
  Element* part = shadow->getElementById(AtomicString("part"));
  Element* inner_anchor = shadow->getElementById(AtomicString("inner-anchor"));

  EXPECT_EQ(*MakeGarbageCollected<ScopedCSSName>(AtomicString("--outer"),
                                                 &GetDocument()),
            *outer_anchor->ComputedStyleRef().AnchorName()->GetNames()[0]);
  EXPECT_EQ(
      *MakeGarbageCollected<ScopedCSSName>(AtomicString("--host"), shadow),
      *host->ComputedStyleRef().AnchorName()->GetNames()[0]);
  EXPECT_EQ(*MakeGarbageCollected<ScopedCSSName>(AtomicString("--part"),
                                                 &GetDocument()),
            *part->ComputedStyleRef().AnchorName()->GetNames()[0]);
  EXPECT_EQ(
      *MakeGarbageCollected<ScopedCSSName>(AtomicString("--inner"), shadow),
      *inner_anchor->ComputedStyleRef().AnchorName()->GetNames()[0]);
}

TEST_F(StyleResolverTest, ScopedPositionAnchor) {
  GetDocument().documentElement()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <div id="outer-anchor" style="position-anchor: --outer"></div>
    <style>#host::part(anchor) { position-anchor: --part; }</style>
    <div id="host">
      <template shadowrootmode=open>
        <style>:host { position-anchor: --host; }</style>
        <div id="part" part="anchor"></div>
        <div id="inner-anchor" style="position-anchor: --inner"></div>
      </template>
    </div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* outer_anchor = GetElementById("outer-anchor");
  Element* host = GetElementById("host");
  ShadowRoot* shadow = host->GetShadowRoot();
  Element* part = shadow->getElementById(AtomicString("part"));
  Element* inner_anchor = shadow->getElementById(AtomicString("inner-anchor"));

  EXPECT_EQ(*MakeGarbageCollected<ScopedCSSName>(AtomicString("--outer"),
                                                 &GetDocument()),
            outer_anchor->ComputedStyleRef().PositionAnchor().GetName());
  EXPECT_EQ(
      *MakeGarbageCollected<ScopedCSSName>(AtomicString("--host"), shadow),
      host->ComputedStyleRef().PositionAnchor().GetName());
  EXPECT_EQ(*MakeGarbageCollected<ScopedCSSName>(AtomicString("--part"),
                                                 &GetDocument()),
            part->ComputedStyleRef().PositionAnchor().GetName());
  EXPECT_EQ(
      *MakeGarbageCollected<ScopedCSSName>(AtomicString("--inner"), shadow),
      inner_anchor->ComputedStyleRef().PositionAnchor().GetName());
}

TEST_F(StyleResolverTest, NoAnchorFunction) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      div {
        left: 10px;
      }
    </style>
    <div id=div></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  auto* div = GetElementById("div");
  ASSERT_TRUE(div);
  EXPECT_FALSE(div->ComputedStyleRef().HasAnchorFunctions());
}

TEST_F(StyleResolverTest, HasAnchorFunction) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      div {
        left: anchor(--a left);
      }
    </style>
    <div id=div></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  auto* div = GetElementById("div");
  ASSERT_TRUE(div);
  EXPECT_TRUE(div->ComputedStyleRef().HasAnchorFunctions());
}

TEST_F(StyleResolverTest, HasAnchorFunctionImplicit) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      div {
        left: anchor(left);
      }
    </style>
    <div id=div></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  auto* div = GetElementById("div");
  ASSERT_TRUE(div);
  EXPECT_TRUE(div->ComputedStyleRef().HasAnchorFunctions());
}

TEST_F(StyleResolverTest, HasAnchorSizeFunction) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      div {
        width: anchor-size(--a width);
      }
    </style>
    <div id=div></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  auto* div = GetElementById("div");
  ASSERT_TRUE(div);
  EXPECT_TRUE(div->ComputedStyleRef().HasAnchorFunctions());
}

TEST_F(StyleResolverTest, HasAnchorSizeFunctionImplicit) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      div {
        width: anchor-size(width);
      }
    </style>
    <div id=div></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  auto* div = GetElementById("div");
  ASSERT_TRUE(div);
  EXPECT_TRUE(div->ComputedStyleRef().HasAnchorFunctions());
}

TEST_F(StyleResolverTestCQ, CanAffectAnimationsMPC) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #a { transition: color 1s; }
      @container (width > 100000px) {
        #b { animation-name: anim; }
      }
    </style>
    <div id=a></div>
    <div id=b></div>
    <div id=c></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  auto* a = GetElementById("a");
  auto* b = GetElementById("b");
  auto* c = GetElementById("c");

  ASSERT_TRUE(a);
  ASSERT_TRUE(b);
  ASSERT_TRUE(c);

  EXPECT_TRUE(a->ComputedStyleRef().CanAffectAnimations());
  EXPECT_FALSE(b->ComputedStyleRef().CanAffectAnimations());
  EXPECT_FALSE(c->ComputedStyleRef().CanAffectAnimations());
}

TEST_F(StyleResolverTest, CssRulesForElementExcludeStartingStyle) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @starting-style {
        #target {
          color: red;
        }
      }
    </style>
    <div id="wrapper" hidden>
      <span id="target"></span>
    </div>
  )HTML");

  Element* target = GetElementById("target");
  EXPECT_EQ(target->GetComputedStyle(), nullptr);
  EXPECT_EQ(GetStyleEngine().GetStyleResolver().CssRulesForElement(target),
            nullptr);

  GetElementById("wrapper")->removeAttribute(html_names::kHiddenAttr);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_NE(target->GetComputedStyle(), nullptr);
  EXPECT_EQ(GetStyleEngine().GetStyleResolver().CssRulesForElement(target),
            nullptr);
}

TEST_F(StyleResolverTest, PseudoCSSRulesForElementExcludeStartingStyle) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @starting-style {
        #target::before {
          color: red;
        }
      }
      #target::before {
        content: "X";
        color: green;
      }
    </style>
    <div id="wrapper" hidden>
      <span id="target"></span>
    </div>
  )HTML");

  Element* target = GetElementById("target");
  EXPECT_EQ(target->GetComputedStyle(), nullptr);
  EXPECT_EQ(target->GetPseudoElement(kPseudoIdBefore), nullptr);

  RuleIndexList* pseudo_rules =
      GetStyleEngine().GetStyleResolver().PseudoCSSRulesForElement(
          target, kPseudoIdBefore, g_null_atom);
  ASSERT_NE(pseudo_rules, nullptr);
  EXPECT_EQ(pseudo_rules->size(), 1u);

  GetElementById("wrapper")->removeAttribute(html_names::kHiddenAttr);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_NE(target->GetComputedStyle(), nullptr);
  EXPECT_NE(target->GetPseudoElement(kPseudoIdBefore), nullptr);

  pseudo_rules = GetStyleEngine().GetStyleResolver().PseudoCSSRulesForElement(
      target, kPseudoIdBefore, g_null_atom);
  ASSERT_NE(pseudo_rules, nullptr);
  EXPECT_EQ(pseudo_rules->size(), 1u);
  EXPECT_EQ(pseudo_rules->at(0).rule->cssText(),
            "#target::before { content: \"X\"; color: green; }");
}

TEST_F(StyleResolverTest, ResizeAutoInUANotCounted) {
  SetBodyInnerHTML(R"HTML(<textarea></textarea>)HTML");
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSResizeAuto))
      << "resize:auto UA rule for textarea should not be counted";
}

TEST_F(StyleResolverTest, ResizeAutoCounted) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #resize {
        width: 100px;
        height: 100px;
        overflow: scroll;
        resize: auto;
      }
    </style>
    <div id="resize"></div>
  )HTML");
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSResizeAuto))
      << "Author style resize:auto applied to div should be counted";
}

TEST_F(StyleResolverTest, NoCursorHandIfNoCursor) {
  SetBodyInnerHTML(R"HTML(
      <style>
        div {
          color: blue;
        }
      </style>
      <div>target</div>
    )HTML");
  EXPECT_FALSE(IsUseCounted(WebFeature::kQuirksModeCursorHand));
}

TEST_F(StyleResolverTest, CursorHandIsCounted) {
  GetDocument().SetCompatibilityMode(Document::kQuirksMode);
  SetBodyInnerHTML(R"HTML(
      <style>
        div {
          cursor: hand;
        }
      </style>
      <div>target</div>
    )HTML");
  EXPECT_TRUE(IsUseCounted(WebFeature::kQuirksModeCursorHand));
  EXPECT_TRUE(IsUseCounted(WebFeature::kQuirksModeCursorHandApplied));
}

TEST_F(StyleResolverTest, CursorHandInStandardsModeIsIgnored) {
  SetBodyInnerHTML(R"HTML(
      <style>
        div {
          cursor: hand;
        }
      </style>
      <div>target</div>
    )HTML");
  EXPECT_FALSE(IsUseCounted(WebFeature::kQuirksModeCursorHand));
  EXPECT_FALSE(IsUseCounted(WebFeature::kQuirksModeCursorHandApplied));
}

TEST_F(StyleResolverTest, IEIgnoreSyntaxForCursorHandIsIgnored) {
  GetDocument().SetCompatibilityMode(Document::kQuirksMode);
  SetBodyInnerHTML(R"HTML(
      <style>
        div {
          * cursor: hand;
        }
      </style>
      <div>target</div>
    )HTML");
  EXPECT_FALSE(IsUseCounted(WebFeature::kQuirksModeCursorHand));
  EXPECT_FALSE(IsUseCounted(WebFeature::kQuirksModeCursorHandApplied));
}

TEST_F(StyleResolverTest, CursorHandThatLoses) {
  GetDocument().SetCompatibilityMode(Document::kQuirksMode);
  SetBodyInnerHTML(R"HTML(
      <style>
        div {
          color: blue;
          cursor: hand;
          cursor: pointer;
        }
      </style>
      <div>target</div>
    )HTML");
  EXPECT_FALSE(IsUseCounted(WebFeature::kQuirksModeCursorHand));
  EXPECT_FALSE(IsUseCounted(WebFeature::kQuirksModeCursorHandApplied));
}

TEST_F(StyleResolverTest, CursorHandThatWouldNotMatterIfWeIgnored) {
  GetDocument().SetCompatibilityMode(Document::kQuirksMode);
  SetBodyInnerHTML(R"HTML(
      <style>
        div {
          cursor: pointer;
          color: blue;
          cursor: hand;
        }
      </style>
      <div>target</div>
    )HTML");
  EXPECT_FALSE(IsUseCounted(WebFeature::kQuirksModeCursorHand));
  EXPECT_FALSE(IsUseCounted(WebFeature::kQuirksModeCursorHandApplied));
}

TEST_F(StyleResolverTest, CursorHandNotApplied) {
  GetDocument().SetCompatibilityMode(Document::kQuirksMode);
  SetBodyInnerHTML(R"HTML(
      <style>
        .doesnotexist {
          cursor: hand;
        }
      </style>
      <div>target</div>
    )HTML");
  EXPECT_TRUE(IsUseCounted(WebFeature::kQuirksModeCursorHand));
  EXPECT_FALSE(IsUseCounted(WebFeature::kQuirksModeCursorHandApplied));
}

TEST_F(StyleResolverTest, TextSizeAdjustUseCounter) {
  EXPECT_FALSE(IsUseCounted(WebFeature::kTextSizeAdjustNotAuto));
  EXPECT_FALSE(IsUseCounted(WebFeature::kTextSizeAdjustPercentNot100));

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .text-size-adjust-100 { text-size-adjust: 100%; }
      .text-size-adjust-101 { text-size-adjust: 101%; }
    </style>
    <div id="target">target</div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(IsUseCounted(WebFeature::kTextSizeAdjustNotAuto));
  EXPECT_FALSE(IsUseCounted(WebFeature::kTextSizeAdjustPercentNot100));

  Element* target = GetElementById("target");
  target->setAttribute(html_names::kClassAttr,
                       AtomicString("text-size-adjust-100"));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(IsUseCounted(WebFeature::kTextSizeAdjustNotAuto));
  EXPECT_FALSE(IsUseCounted(WebFeature::kTextSizeAdjustPercentNot100));

  target->setAttribute(html_names::kClassAttr,
                       AtomicString("text-size-adjust-101"));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(IsUseCounted(WebFeature::kTextSizeAdjustNotAuto));
  EXPECT_TRUE(IsUseCounted(WebFeature::kTextSizeAdjustPercentNot100));
}

TEST_F(StyleResolverTest, UseCountPseudoElementImplicitAnchor) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style id=style></style>
    <div id=div></div>
  )HTML");

  HTMLElement* style_element = To<HTMLElement>(GetElementById("style"));

  auto set_sheet_text = [this, style_element](const String& sheet_text) {
    GetDocument().ClearUseCounterForTesting(
        WebFeature::kCSSPseudoElementUsesImplicitAnchor);
    style_element->setInnerText(sheet_text);
    UpdateAllLifecyclePhasesForTest();
  };

  // Static positioned element can not be anchor positioned.
  set_sheet_text(R"HTML(
    #div::before {
      content: "";
      position-anchor: auto;
      position-area: top left;
      left: anchor(right);
    }
  )HTML");
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSPseudoElementUsesImplicitAnchor));

  // Non-auto position-anchor means implicit anchor is not used.
  set_sheet_text(R"HTML(
    #div::before {
      content: "";
      position: absolute;
      position-anchor: auto;
      position-anchor: --a;
      position-area: top left;
      left: anchor(right);
    }
  )HTML");
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSPseudoElementUsesImplicitAnchor));

  // ::before element not generated without content property.
  set_sheet_text(R"HTML(
    #div::before {
      position: absolute;
      position-anchor: auto;
      position-area: top left;
      left: anchor(right);
    }
  )HTML");
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSPseudoElementUsesImplicitAnchor));

  // anchor-center using implicit anchor.
  set_sheet_text(R"HTML(
    #div::before {
      content: "";
      position: absolute;
      position-anchor: auto;
      justify-self: anchor-center;
    }
  )HTML");
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSPseudoElementUsesImplicitAnchor));

  // position-area using implicit anchor.
  set_sheet_text(R"HTML(
    #div::before {
      content: "";
      position: fixed;
      position-anchor: auto;
      position-area: inline-start;
    }
  )HTML");
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSPseudoElementUsesImplicitAnchor));

  // position-area using implicit anchor.
  set_sheet_text(R"HTML(
    #div::before {
      content: "";
      position: fixed;
      position-anchor: auto;
      top: anchor(bottom);
    }
  )HTML");
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSPseudoElementUsesImplicitAnchor));

  // Strictly not using implicit anchor, but too complicated to separate for use
  // counting.
  set_sheet_text(R"HTML(
    #div::before {
      content: "";
      position: absolute;
      position-anchor: auto;
      top: anchor(--a bottom);
    }
  )HTML");
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSPseudoElementUsesImplicitAnchor));

  // If position-anchor is initial, we aren't using the implicit anchor (with
  // the CSSPositionAnchorNone feature enabled).
  set_sheet_text(R"HTML(
    #div::before {
      content: "";
      position: absolute;
      left: anchor(right);
    }
  )HTML");
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSPseudoElementUsesImplicitAnchor));
}

TEST_F(StyleResolverTest, FindContainerForElement_LayoutSiblings) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #outer {
        container-type: scroll-state inline-size anchored;
        width: 200px;
        height: 200px;
      }
      #scroller {
        container-type: scroll-state inline-size anchored;
        width: 100px;
        height: 100px;
        overflow: scroll;
        scroll-marker-group: before;
      }
      #scroller::scroll-marker-group { background: lime; }
      #scroller::scroll-button(left) { content: "X"; }
    </style>
    <div id="outer">
      <div id="scroller"></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  ContainerSelector size_selector(g_null_atom, kPhysicalAxesNone,
                                  kLogicalAxesInline,
                                  /*scroll_state=*/false,
                                  /*anchored_query=*/false);
  ContainerSelector scroll_state_selector(g_null_atom, kPhysicalAxesNone,
                                          kLogicalAxesNone,
                                          /*scroll_state=*/true,
                                          /*anchored_query=*/false);
  ContainerSelector anchored_selector(g_null_atom, kPhysicalAxesNone,
                                      kLogicalAxesNone,
                                      /*scroll_state=*/false,
                                      /*anchored_query=*/true);

  Element* outer = GetElementById("outer");
  Element* scroller = GetElementById("scroller");
  Element* group = scroller->GetPseudoElement(kPseudoIdScrollMarkerGroupBefore);
  Element* button =
      scroller->GetPseudoElement(kPseudoIdScrollButtonInlineStart);

  EXPECT_EQ(StyleResolver::FindContainerForElement(group, size_selector),
            outer);
  EXPECT_EQ(
      StyleResolver::FindContainerForElement(group, scroll_state_selector),
      scroller);
  EXPECT_EQ(StyleResolver::FindContainerForElement(group, anchored_selector),
            outer);
  EXPECT_EQ(StyleResolver::FindContainerForElement(button, size_selector),
            outer);
  EXPECT_EQ(
      StyleResolver::FindContainerForElement(button, scroll_state_selector),
      scroller);
  EXPECT_EQ(StyleResolver::FindContainerForElement(button, anchored_selector),
            outer);
}

TEST_F(StyleResolverTest, FindContainerForElement_SkeletonPseudo) {
  ScopedDeclarativeSkeletonsForTest enable(true);

  Element* root = GetDocument().documentElement();
  root->SetInlineStyleProperty(CSSPropertyID::kContainerType, "inline-size");
  root->SetInlineStyleProperty(CSSPropertyID::kContainerName, "--root");
  UpdateAllLifecyclePhasesForTest();

  ContainerSelector size_selector(g_null_atom, kPhysicalAxesNone,
                                  kLogicalAxesInline,
                                  /*scroll_state=*/false,
                                  /*anchored_query=*/false);
  ContainerSelector named_selector(AtomicString("--root"), kPhysicalAxesNone,
                                   kLogicalAxesNone,
                                   /*scroll_state=*/false,
                                   /*anchored_query=*/false);

  PseudoElement& skeleton =
      GetDocument().documentElement()->EnsureSkeletonPseudo();

  EXPECT_EQ(StyleResolver::FindContainerForElement(&skeleton, size_selector),
            nullptr);
  EXPECT_EQ(StyleResolver::FindContainerForElement(&skeleton, named_selector),
            nullptr);
}

TEST_F(StyleResolverTest, IncrementalStyleResetsColorIsDerivedFromParent) {
  SetBodyInnerHTML(R"HTML(
    <div id="target"
         style="color: color-mix(in srgb, currentColor 50%, red)"></div>
  )HTML");
  Element* target = GetElementById("target");
  EXPECT_TRUE(target->GetComputedStyle()->ColorIsDerivedFromParent());

  // Incremental style starts from a copy of the old style.
  target->style()->setProperty(GetDocument().GetExecutionContext(), "color",
                               "blue", "", ASSERT_NO_EXCEPTION);
  EXPECT_EQ(kIndependentStyleChange, target->GetStyleChangeType());
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(target->GetComputedStyle()->ColorIsDerivedFromParent());
}

TEST_F(StyleResolverTest, PreserveParentColorSkipsFastPath) {
  ColorSchemeHelper color_scheme_helper(GetDocument());
  color_scheme_helper.SetInForcedColors(GetDocument(), true);
  SetBodyInnerHTML(R"HTML(
    <style>
      #parent.on { color: rgb(200, 0, 0); }
      #preserve { forced-color-adjust: preserve-parent-color; }
    </style>
    <div id="parent"><div id="preserve"></div></div>
  )HTML");
  auto color_of = [&](const char* id) {
    return GetElementById(id)->GetComputedStyle()->VisitedDependentColor(
        GetCSSPropertyColor());
  };
  GetElementById("parent")->classList().Add(AtomicString("on"));
  UpdateAllLifecyclePhasesForTest();
  // The parent's used color is forced, not its computed rgb(200, 0, 0).
  EXPECT_EQ(color_of("parent"), color_of("preserve"));
}

TEST_F(StyleResolverTest, ForcedColorsInheritedColorChange) {
  ColorSchemeHelper color_scheme_helper(GetDocument());
  color_scheme_helper.SetInForcedColors(GetDocument(), true);
  SetBodyInnerHTML(R"HTML(
    <div id="canvas"
         style="forced-color-adjust: none; background-color: Canvas"></div>
    <div id="mark" style="forced-color-adjust: none; background-color: Mark"></div>
    <div id="button-face"
         style="forced-color-adjust: none; background-color: ButtonFace"></div>
    <div id="parent" style="color: red">
      <div id="target" style="background-color: red"></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  const auto background_color = [this](const char* id) {
    return GetElementById(id)->GetComputedStyle()->VisitedDependentColor(
        GetCSSPropertyBackgroundColor());
  };
  const Color canvas = background_color("canvas");
  const Color mark = background_color("mark");
  const Color button_face = background_color("button-face");
  ASSERT_NE(canvas, mark);
  EXPECT_EQ(canvas, background_color("target"));

  const auto check_color_change = [this, &background_color](
                                      const char* new_color,
                                      const Color& expected_background,
                                      bool expect_propagation,
                                      const char* context) {
    SCOPED_TRACE(new_color);
    GetStyleEngine().SetStatsEnabled(true);
    GetElementById("parent")->SetInlineStyleProperty(CSSPropertyID::kColor,
                                                     new_color);
    GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
    GetStyleEngine().RecalcStyle();
    GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kStyleClean);

    EXPECT_EQ(expected_background, background_color("target"));
    EXPECT_EQ(expect_propagation ? 1u : 0u,
              GetStyleEngine().Stats()->independent_inherited_styles_propagated)
        << context;
  };
  check_color_change(/*new_color=*/"MarkText", /*expected_background=*/mark,
                     /*expect_propagation=*/false,
                     /*context=*/"Non-system to system color requires recalc");
  check_color_change(/*new_color=*/"ButtonText",
                     /*expected_background=*/button_face,
                     /*expect_propagation=*/false,
                     /*context=*/"Changing system colors requires recalc");
  check_color_change(/*new_color=*/"blue", /*expected_background=*/canvas,
                     /*expect_propagation=*/false,
                     /*context=*/"System to non-system color requires recalc");
  check_color_change(
      /*new_color=*/"green", /*expected_background=*/canvas,
      /*expect_propagation=*/true,
      /*context=*/"Non-system to non-system color can propagate");
}

TEST_F(StyleResolverTest, PrecomputeHover) {
  ScopedCompositeHoverStyleForTest precompute(true);

  SetBodyInnerHTML(R"HTML(
    <style>
      #t1 { color: red; }
      #t1:hover { color: green; }
      #t2 { color: red; }
      #t2:hover { color: green; }
      #t2:hover { background-color: lime; }
      #t3 { color: green !important; }
      #t3:hover { color: red; }
      #t4 { color: red; }
      :hover #t4:hover { color: green; }
      #t5 { text-decoration-line: underline; }
      #t5:hover { text-decoration-line: overline; }
      #t6 { text-decoration-line: underline; }
      #t6:hover { text-decoration-style: dotted; }
      #t7 { text-decoration-line: underline; }
      #t7:hover { text-decoration-thickness: 100px; }
      #t8 { text-decoration-line: underline; }
      #t8:hover { text-decoration-line: none; }
      #t9 {
        text-decoration-line: underline;
        text-decoration-style: dotted;
        text-decoration-thickness: 5px;
        text-decoration-color: transparent;
      }
      #t9:hover {
        text-decoration-line: overline;
        text-decoration-style: dashed;
        text-decoration-thickness: 10px;
        text-decoration-color: currentcolor;
      }
    </style>
    <div id="t1"></div>
    <div id="t2"></div>
    <div id="t3"></div>
    <div id="t4"></div>
    <div id="t5"></div>
    <div id="t6"></div>
    <div id="t7"></div>
    <div id="t8"></div>
    <div id="t9"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  const ComputedStyle* t1_style = GetElementById("t1")->GetComputedStyle();
  const ComputedStyle* t2_style = GetElementById("t2")->GetComputedStyle();
  const ComputedStyle* t3_style = GetElementById("t3")->GetComputedStyle();
  const ComputedStyle* t4_style = GetElementById("t4")->GetComputedStyle();
  const ComputedStyle* t5_style = GetElementById("t5")->GetComputedStyle();
  const ComputedStyle* t6_style = GetElementById("t6")->GetComputedStyle();
  const ComputedStyle* t7_style = GetElementById("t7")->GetComputedStyle();
  const ComputedStyle* t8_style = GetElementById("t8")->GetComputedStyle();
  const ComputedStyle* t9_style = GetElementById("t9")->GetComputedStyle();
  const ComputedStyle* t1_hover =
      t1_style->GetCachedPseudoElementStyle(kPseudoIdPrecomputedHover);
  const ComputedStyle* t2_hover =
      t2_style->GetCachedPseudoElementStyle(kPseudoIdPrecomputedHover);
  const ComputedStyle* t3_hover =
      t3_style->GetCachedPseudoElementStyle(kPseudoIdPrecomputedHover);
  const ComputedStyle* t4_hover =
      t4_style->GetCachedPseudoElementStyle(kPseudoIdPrecomputedHover);
  const ComputedStyle* t5_hover =
      t5_style->GetCachedPseudoElementStyle(kPseudoIdPrecomputedHover);
  const ComputedStyle* t6_hover =
      t6_style->GetCachedPseudoElementStyle(kPseudoIdPrecomputedHover);
  const ComputedStyle* t7_hover =
      t7_style->GetCachedPseudoElementStyle(kPseudoIdPrecomputedHover);
  const ComputedStyle* t8_hover =
      t8_style->GetCachedPseudoElementStyle(kPseudoIdPrecomputedHover);
  const ComputedStyle* t9_hover =
      t9_style->GetCachedPseudoElementStyle(kPseudoIdPrecomputedHover);

  EXPECT_EQ(t1_style->VisitedDependentColor(GetCSSPropertyColor()),
            Color(255, 0, 0));

  ASSERT_TRUE(t1_hover);
  EXPECT_EQ(t1_hover->VisitedDependentColor(GetCSSPropertyColor()),
            Color(0, 128, 0));

  EXPECT_EQ(t2_style->VisitedDependentColor(GetCSSPropertyColor()),
            Color(255, 0, 0));
  EXPECT_FALSE(t2_hover);

  EXPECT_EQ(t3_style->VisitedDependentColor(GetCSSPropertyColor()),
            Color(0, 128, 0));
  ASSERT_TRUE(t3_hover);
  EXPECT_EQ(t3_hover->VisitedDependentColor(GetCSSPropertyColor()),
            Color(0, 128, 0));

  EXPECT_EQ(t4_style->VisitedDependentColor(GetCSSPropertyColor()),
            Color(255, 0, 0));
  EXPECT_FALSE(t4_hover);

  EXPECT_FALSE(t5_hover);
  EXPECT_FALSE(t6_hover);
  EXPECT_FALSE(t7_hover);

  EXPECT_EQ(t8_style->GetTextDecorationLine(), TextDecorationLine::kUnderline);
  ASSERT_TRUE(t8_hover);
  EXPECT_EQ(t8_hover->GetTextDecorationLine(), TextDecorationLine::kNone);

  EXPECT_TRUE(t9_hover);
}

TEST_F(StyleResolverTest, PrecomputeHoverAncestor) {
  ScopedCompositeHoverStyleForTest precompute(true);
  SetBodyInnerHTML(R"HTML(
    <style>
      #outer-affected:hover { color: purple; }
      :hover > #outer-affected-descendant { color: purple; }
      :hover + #outer-affected-sibling { color: purple; }
      #foo:hover + #outer-not-affected { color: purple; }
      .precomp:hover { color: color-mix(pink, currentColor); }
    </style>
    <div>
      <div id="outer-affected">
        <div>
          <div class="precomp"></div>
        </div>
      </div>
      <div>
        <div id="outer-affected-descendant">
          <div>
            <div class="precomp"></div>
          </div>
        </div>
      </div>
      <div></div>
      <div id="outer-affected-sibling">
        <div>
          <div class="precomp"></div>
        </div>
      </div>
      <div id="outer-not-affected">
        <div>
          <div class="precomp"></div>
        </div>
      </div>
    </div>
  )HTML");

  Element* outer_affected = GetDocument().querySelector(
      AtomicString("#outer-affected .precomp"), ASSERT_NO_EXCEPTION);
  Element* outer_affected_descendant = GetDocument().querySelector(
      AtomicString("#outer-affected-descendant .precomp"), ASSERT_NO_EXCEPTION);
  Element* outer_affected_sibling = GetDocument().querySelector(
      AtomicString("#outer-affected-sibling .precomp"), ASSERT_NO_EXCEPTION);
  Element* outer_not_affected = GetDocument().querySelector(
      AtomicString("#outer-not-affected .precomp"), ASSERT_NO_EXCEPTION);

  EXPECT_FALSE(outer_affected->ComputedStyleRef().GetCachedPseudoElementStyle(
      kPseudoIdPrecomputedHover));
  EXPECT_FALSE(
      outer_affected_descendant->ComputedStyleRef().GetCachedPseudoElementStyle(
          kPseudoIdPrecomputedHover));
  // The sibling :hover case should not block precomputation, but we don't
  // separate between different combinators when tracking non-subject :hover
  // selectors
  EXPECT_FALSE(
      outer_affected_sibling->ComputedStyleRef().GetCachedPseudoElementStyle(
          kPseudoIdPrecomputedHover));
  EXPECT_TRUE(
      outer_not_affected->ComputedStyleRef().GetCachedPseudoElementStyle(
          kPseudoIdPrecomputedHover));
}

TEST_F(StyleResolverTest, PrecomputeHoverAncestorInvalidation) {
  ScopedCompositeHoverStyleForTest precompute(true);
  SetBodyInnerHTML(R"HTML(
    <style>
      #outer-affected.dynamic:hover { border-width: 10px; }
      #hovered-parent.dynamic:hover > #outer-affected-descendant { border-width: 10px; }
      #hovered-sibling.dynamic:hover + #outer-affected-sibling { border-width: 10px; }
      .precomp:hover { color: green; }
    </style>
    <div>
      <div id="outer-affected">
        <div>
          <div class="precomp"></div>
        </div>
      </div>
      <div id="hovered-parent">
        <div id="outer-affected-descendant">
          <div>
            <div class="precomp"></div>
          </div>
        </div>
      </div>
      <div id="hovered-sibling"></div>
      <div id="outer-affected-sibling">
        <div>
          <div class="precomp"></div>
        </div>
      </div>
    </div>
  )HTML");

  Element* hovered_parent = GetElementById("hovered-parent");
  Element* hovered_sibling = GetElementById("hovered-sibling");
  Element* hovered_subject = GetElementById("outer-affected");

  Element* outer_affected_precomp = GetDocument().querySelector(
      AtomicString("#outer-affected .precomp"), ASSERT_NO_EXCEPTION);
  Element* outer_affected_descendant_precomp = GetDocument().querySelector(
      AtomicString("#outer-affected-descendant .precomp"), ASSERT_NO_EXCEPTION);
  Element* outer_affected_sibling_precomp = GetDocument().querySelector(
      AtomicString("#outer-affected-sibling .precomp"), ASSERT_NO_EXCEPTION);

  EXPECT_TRUE(
      outer_affected_precomp->ComputedStyleRef().GetCachedPseudoElementStyle(
          kPseudoIdPrecomputedHover));
  EXPECT_TRUE(outer_affected_descendant_precomp->ComputedStyleRef()
                  .GetCachedPseudoElementStyle(kPseudoIdPrecomputedHover));
  EXPECT_TRUE(outer_affected_sibling_precomp->ComputedStyleRef()
                  .GetCachedPseudoElementStyle(kPseudoIdPrecomputedHover));

  hovered_parent->setAttribute(html_names::kClassAttr, AtomicString("dynamic"));
  hovered_sibling->setAttribute(html_names::kClassAttr,
                                AtomicString("dynamic"));
  hovered_subject->setAttribute(html_names::kClassAttr,
                                AtomicString("dynamic"));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(
      outer_affected_precomp->ComputedStyleRef().GetCachedPseudoElementStyle(
          kPseudoIdPrecomputedHover));
  EXPECT_FALSE(outer_affected_descendant_precomp->ComputedStyleRef()
                   .GetCachedPseudoElementStyle(kPseudoIdPrecomputedHover));
  EXPECT_FALSE(outer_affected_sibling_precomp->ComputedStyleRef()
                   .GetCachedPseudoElementStyle(kPseudoIdPrecomputedHover));
}

TEST_F(StyleResolverTest, PrecomputeHoverTextDecoration) {
  ScopedCompositeHoverStyleForTest precompute(true);

  SetBodyInnerHTML(R"HTML(
    <style>
      #link:hover { text-decoration: underline dotted green; }
    </style>
    <a id="link"><span id="span">Link</span></a>
  )HTML");

  // The link is the decorating box of the decoration that its :hover style
  // applies. Until the link is hovered, the decoration has the lines of the
  // :hover style, but it is transparent and isn't in effect.
  const ComputedStyle* style = GetElementById("link")->GetComputedStyle();
  EXPECT_FALSE(style->IsDecoratingBox());
  EXPECT_TRUE(style->IsDecoratingBoxIncludingPrecomputedHover());
  ASSERT_EQ(style->AppliedTextDecorations().size(), 1u);
  const AppliedTextDecoration& decoration = style->AppliedTextDecorations()[0];
  EXPECT_FALSE(decoration.IsInEffect());
  EXPECT_EQ(decoration.Lines(), TextDecorationLine::kUnderline);
  EXPECT_EQ(decoration.Style(), ETextDecorationStyle::kDotted);
  EXPECT_EQ(decoration.GetColor(), Color::kTransparent);
  EXPECT_EQ(style->TextDecorationsInEffect(), TextDecorationLine::kNone);
  EXPECT_FALSE(style->LastAppliedTextDecoration());

  // It propagates to the descendants, for which it isn't in effect either.
  const ComputedStyle* span_style = GetElementById("span")->GetComputedStyle();
  EXPECT_EQ(span_style->AppliedTextDecorationData(),
            style->AppliedTextDecorationData());
  EXPECT_FALSE(span_style->IsDecoratingBoxIncludingPrecomputedHover());
  EXPECT_EQ(span_style->TextDecorationsInEffect(), TextDecorationLine::kNone);
  EXPECT_FALSE(span_style->LastAppliedTextDecoration());
}

TEST_F(StyleResolverTest, PrecomputeHoverTextDecorationNotInEffect) {
  ScopedCompositeHoverStyleForTest precompute(true);

  SetBodyInnerHTML(R"HTML(
    <style>
      #link:hover { text-decoration: underline; }
    </style>
    <div style="text-decoration: overline">
      <a id="link"><span id="span">Link</span></a>
    </div>
  )HTML");

  // Until the link is hovered, only the decoration of the <div> is in effect.
  const ComputedStyle* style = GetElementById("span")->GetComputedStyle();
  ASSERT_EQ(style->AppliedTextDecorations().size(), 2u);
  EXPECT_TRUE(style->AppliedTextDecorations()[0].IsInEffect());
  EXPECT_FALSE(style->AppliedTextDecorations()[1].IsInEffect());
  EXPECT_EQ(style->TextDecorationsInEffect(), TextDecorationLine::kOverline);
  EXPECT_EQ(style->LastAppliedTextDecoration()->Lines(),
            TextDecorationLine::kOverline);
}

TEST_F(StyleResolverTest, PrecomputeHoverTextDecorationOnlyIfAdded) {
  ScopedCompositeHoverStyleForTest precompute(true);

  SetBodyInnerHTML(R"HTML(
    <style>
      .underline { text-decoration: underline red; }
      #color:hover { text-decoration-color: green; }
      #removed:hover { text-decoration: none; }
      #no-decoration:hover { text-decoration-color: green; }
    </style>
    <div id="color" class="underline"></div>
    <div id="removed" class="underline"></div>
    <div id="no-decoration"></div>
  )HTML");

  // The :hover styles are precomputed, but only a decoration that a :hover
  // style adds changes the applied text decorations.
  for (const char* id : {"color", "removed"}) {
    SCOPED_TRACE(id);
    const ComputedStyle* style = GetElementById(id)->GetComputedStyle();
    EXPECT_TRUE(style->GetCachedPseudoElementStyle(kPseudoIdPrecomputedHover));
    EXPECT_TRUE(style->HasAppliedTextDecorations());
    ASSERT_EQ(style->AppliedTextDecorations().size(), 1u);
    const AppliedTextDecoration& decoration =
        style->AppliedTextDecorations()[0];
    EXPECT_EQ(decoration.Lines(), TextDecorationLine::kUnderline);
    EXPECT_EQ(decoration.GetColor(), Color(255, 0, 0));
  }
  const ComputedStyle* style =
      GetElementById("no-decoration")->GetComputedStyle();
  EXPECT_TRUE(style->GetCachedPseudoElementStyle(kPseudoIdPrecomputedHover));
  EXPECT_FALSE(style->HasAppliedTextDecorations());
}

TEST_F(StyleResolverTest, PrecomputeHoverTextDecorationState) {
  ScopedCompositeHoverStyleForTest precompute(true);

  SetBodyInnerHTML(R"HTML(
    <style>
      #t1 { text-decoration: underline red; }
      #t1:hover { text-decoration-color: green; }
      #t2 { text-decoration: underline transparent; }
      #t2:hover { text-decoration: overline red; }
      #t3 { text-decoration: underline transparent; }
      #t3:hover { text-decoration: none; }
      #t4 { text-decoration: underline red; }
      #t4:hover { color: green; }
      #t5:hover { text-decoration: underline transparent; }
    </style>
    <div id="t1"></div>
    <div id="t2"></div>
    <div id="t3"></div>
    <div id="t4"></div>
    <div id="t5"></div>
  )HTML");

  const AppliedTextDecoration& t1 =
      GetElementById("t1")->GetComputedStyle()->AppliedTextDecorations()[0];
  const AppliedTextDecoration& t2 =
      GetElementById("t2")->GetComputedStyle()->AppliedTextDecorations()[0];
  const AppliedTextDecoration& t3 =
      GetElementById("t3")->GetComputedStyle()->AppliedTextDecorations()[0];
  const ComputedStyle& t4_style = *GetElementById("t4")->GetComputedStyle();
  const ComputedStyle& t5_style = *GetElementById("t5")->GetComputedStyle();

  // The current style shows the decoration.
  ASSERT_TRUE(t1.GetPrecomputedHoverState());
  EXPECT_EQ(t1.GetPrecomputedHoverState()->source_id,
            DOMNodeIds::IdForNode(GetElementById("t1")));
  EXPECT_TRUE(t1.IsInEffect());
  EXPECT_EQ(t1.GetColor(), Color::FromRGB(255, 0, 0));

  // Only the :hover style shows the decoration, as the current one is
  // transparent. The decoration is that of the :hover style (an overline, not
  // the current underline), transparent until it applies.
  ASSERT_TRUE(t2.GetPrecomputedHoverState());
  EXPECT_EQ(t2.GetPrecomputedHoverState()->source_id,
            DOMNodeIds::IdForNode(GetElementById("t2")));
  EXPECT_FALSE(t2.IsInEffect());
  EXPECT_EQ(t2.Lines(), TextDecorationLine::kOverline);
  EXPECT_EQ(t2.GetColor(), Color::kTransparent);

  // Neither style shows the decoration, so hovering doesn't change it. It
  // remains that of the current style.
  EXPECT_FALSE(t3.GetPrecomputedHoverState());
  EXPECT_EQ(t3.Lines(), TextDecorationLine::kUnderline);

  // The :hover style doesn't change the decoration.
  ASSERT_TRUE(t4_style.GetCachedPseudoElementStyle(kPseudoIdPrecomputedHover));
  EXPECT_FALSE(t4_style.AppliedTextDecorations()[0].GetPrecomputedHoverState());
  // So the element isn't given a DOMNodeId for it.
  EXPECT_EQ(DOMNodeIds::ExistingIdForNode(GetElementById("t4")),
            kInvalidDOMNodeId);

  // Only the :hover style has a decoration, which is invisible.
  ASSERT_TRUE(t5_style.GetCachedPseudoElementStyle(kPseudoIdPrecomputedHover));
  EXPECT_FALSE(t5_style.IsDecoratingBoxIncludingPrecomputedHover());
  EXPECT_FALSE(t5_style.HasAppliedTextDecorations());
}

TEST_F(StyleResolverTest, PrecomputeHoverTextDecorationPropagation) {
  ScopedCompositeHoverStyleForTest precompute(true);

  SetBodyInnerHTML(R"HTML(
    <style>
      #link:hover { text-decoration: underline; }
      #inline-block { display: inline-block; }
      #float { float: left; }
      #abspos { position: absolute; }
    </style>
    <a id="link">
      <span id="span">Text <em id="em">text</em></span>
      <div id="block"><span id="block-child">Block</span></div>
      <span id="inline-block"><span id="inline-block-child">Text</span></span>
      <span id="float">Float</span>
      <span id="abspos">Abspos</span>
    </a>
  )HTML");

  const AppliedTextDecorationVector* decorations =
      GetElementById("link")->GetComputedStyle()->AppliedTextDecorationData();

  // The decoration propagates to in-flow descendants, including blocks, like
  // the other applied text decorations, sharing the same instance.
  for (const char* id : {"span", "em", "block", "block-child"}) {
    SCOPED_TRACE(id);
    const ComputedStyle* style = GetElementById(id)->GetComputedStyle();
    EXPECT_TRUE(style->HasAppliedTextDecorations());
    EXPECT_EQ(style->AppliedTextDecorationData(), decorations);
  }

  // It doesn't propagate to atomic inlines, floats and out-of-flow positioned
  // descendants.
  for (const char* id :
       {"inline-block", "inline-block-child", "float", "abspos"}) {
    SCOPED_TRACE(id);
    EXPECT_FALSE(
        GetElementById(id)->GetComputedStyle()->HasAppliedTextDecorations());
  }
}

TEST_F(StyleResolverTest, PrecomputeHoverTextDecorationInvalidation) {
  ScopedCompositeHoverStyleForTest precompute(true);

  SetBodyInnerHTML(R"HTML(
    <style>
      .underline:hover { text-decoration: underline; }
    </style>
    <a id="link"><span id="span">Text</span></a>
  )HTML");

  Element* link = GetElementById("link");
  Element* span = GetElementById("span");
  EXPECT_FALSE(span->GetComputedStyle()->HasAppliedTextDecorations());

  // Only the precomputed :hover style of the link changes, but the decoration
  // still needs to propagate to the descendants.
  link->classList().Add(AtomicString("underline"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(link->GetComputedStyle()->HasAppliedTextDecorations());
  EXPECT_TRUE(span->GetComputedStyle()->HasAppliedTextDecorations());
  EXPECT_EQ(span->GetComputedStyle()->AppliedTextDecorationData(),
            link->GetComputedStyle()->AppliedTextDecorationData());

  link->classList().Remove(AtomicString("underline"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(link->GetComputedStyle()->HasAppliedTextDecorations());
  EXPECT_FALSE(span->GetComputedStyle()->HasAppliedTextDecorations());
}

TEST_F(StyleResolverTest, PrecomputeHoverTextDecorationStateInvalidation) {
  ScopedCompositeHoverStyleForTest precompute(true);

  SetBodyInnerHTML(R"HTML(
    <style>
      #link { text-decoration: underline red; }
      #link.green:hover { text-decoration-color: green; }
    </style>
    <a id="link"><span id="span">Text</span></a>
  )HTML");

  Element* span = GetElementById("span");
  EXPECT_FALSE(span->GetComputedStyle()
                   ->AppliedTextDecorations()[0]
                   .GetPrecomputedHoverState());

  // Only the precomputed :hover style of the link changes, but the state of
  // the decoration still needs to propagate to the descendants.
  Element* link = GetElementById("link");
  link->classList().Add(AtomicString("green"));
  UpdateAllLifecyclePhasesForTest();
  const AppliedTextDecoration& decoration =
      span->GetComputedStyle()->AppliedTextDecorations()[0];
  ASSERT_TRUE(decoration.GetPrecomputedHoverState());
  EXPECT_EQ(decoration.GetPrecomputedHoverState()->source_id,
            DOMNodeIds::IdForNode(link));
}

TEST_F(StyleResolverTest,
       AppliedTextDecorationEqualityIndependentOfVisitedState) {
  SetBodyInnerHTML(R"HTML(
    <style>
      a { text-decoration: underline; }
      a:link { text-decoration-color: rgb(255, 0, 0); }
      a:visited { text-decoration-color: rgb(0, 0, 255); }
      a.toggled:link { text-decoration-color: rgb(0, 0, 255); }
      #sibling { text-decoration: underline rgb(0, 0, 255); }
    </style>
    <span id="sibling">Sibling</span>
    <a id="visited" href=""><span id="visited-child">Visited</span></a>
    <a id="unvisited" href="https://example.test/unvisited"><span id="unvisited-child">Unvisited</span></a>
  )HTML");

  Element* sibling = GetElementById("sibling");
  Element* visited = GetElementById("visited");
  Element* visited_child = GetElementById("visited-child");
  Element* unvisited = GetElementById("unvisited");
  Element* unvisited_child = GetElementById("unvisited-child");

  const ComputedStyle* visited_before = visited->GetComputedStyle();
  const ComputedStyle* unvisited_before = unvisited->GetComputedStyle();
  const ComputedStyle* visited_child_before = visited_child->GetComputedStyle();
  const ComputedStyle* unvisited_child_before =
      unvisited_child->GetComputedStyle();
  ASSERT_EQ(visited_before->InsideLink(), EInsideLink::kInsideVisitedLink);
  ASSERT_EQ(unvisited_before->InsideLink(), EInsideLink::kInsideUnvisitedLink);

  // Paint colors differ by visited state, while AppliedTextDecorations()
  // equality must be identical for both links and must not match the sibling.
  EXPECT_EQ(visited_before->AppliedTextDecorations()[0].GetColor(),
            Color::FromRGB(0, 0, 255));
  EXPECT_EQ(unvisited_before->AppliedTextDecorations()[0].GetColor(),
            Color::FromRGB(255, 0, 0));
  EXPECT_EQ(visited_before->AppliedTextDecorations(),
            unvisited_before->AppliedTextDecorations());
  EXPECT_NE(sibling->GetComputedStyle()->AppliedTextDecorations(),
            visited_before->AppliedTextDecorations());
  EXPECT_NE(sibling->GetComputedStyle()->AppliedTextDecorations(),
            unvisited_before->AppliedTextDecorations());

  // Toggling .toggled changes unvisited text-decoration-color from red to blue
  // (matching the visited color). Both links must trigger inherited recalc so
  // descendants update identically regardless of :visited state.
  visited->classList().Add(AtomicString("toggled"));
  unvisited->classList().Add(AtomicString("toggled"));
  UpdateAllLifecyclePhasesForTest();

  const ComputedStyle* visited_after = visited->GetComputedStyle();
  const ComputedStyle* unvisited_after = unvisited->GetComputedStyle();
  EXPECT_NE(visited_before->AppliedTextDecorations(),
            visited_after->AppliedTextDecorations());
  EXPECT_NE(unvisited_before->AppliedTextDecorations(),
            unvisited_after->AppliedTextDecorations());
  EXPECT_EQ(visited_after->AppliedTextDecorations(),
            unvisited_after->AppliedTextDecorations());
  EXPECT_NE(visited_child_before, visited_child->GetComputedStyle());
  EXPECT_NE(unvisited_child_before, unvisited_child->GetComputedStyle());
}

TEST_F(StyleResolverTest,
       PrecomputedHoverTextDecorationIndependentOfVisitedState) {
  ScopedCompositeHoverStyleForTest precompute(true);

  SetBodyInnerHTML(R"HTML(
    <style>
      a { text-decoration: underline; }
      a:link { text-decoration-color: rgb(255, 0, 0); }
      a:visited { text-decoration-color: rgb(0, 0, 255); }
      a:hover { text-decoration-color: rgb(0, 0, 255); }
    </style>
    <a id="visited" href="">Visited</a>
    <a id="unvisited" href="https://example.test/unvisited">Unvisited</a>
  )HTML");

  const ComputedStyle* visited_style =
      GetElementById("visited")->GetComputedStyle();
  const ComputedStyle* unvisited_style =
      GetElementById("unvisited")->GetComputedStyle();
  ASSERT_EQ(visited_style->InsideLink(), EInsideLink::kInsideVisitedLink);
  ASSERT_EQ(unvisited_style->InsideLink(), EInsideLink::kInsideUnvisitedLink);

  const AppliedTextDecoration& visited_decoration =
      visited_style->AppliedTextDecorations()[0];
  const AppliedTextDecoration& unvisited_decoration =
      unvisited_style->AppliedTextDecorations()[0];
  ASSERT_TRUE(visited_decoration.GetPrecomputedHoverState().has_value());
  ASSERT_TRUE(unvisited_decoration.GetPrecomputedHoverState().has_value());
  EXPECT_EQ(
      visited_decoration.GetPrecomputedHoverState()->is_current_visible,
      unvisited_decoration.GetPrecomputedHoverState()->is_current_visible);
  EXPECT_EQ(visited_decoration.IsInEffect(), unvisited_decoration.IsInEffect());
}

}  // namespace blink
