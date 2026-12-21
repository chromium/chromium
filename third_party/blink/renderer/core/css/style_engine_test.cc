// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/css/style_engine.h"

#include <algorithm>
#include <array>
#include <limits>
#include <memory>
#include <string_view>

#include "base/containers/span.h"
#include "base/memory/stack_allocated.h"
#include "base/test/gtest_util.h"
#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/css/forced_colors.h"
#include "third_party/blink/public/common/css/navigation_controls.h"
#include "third_party/blink/public/common/page/page_zoom.h"
#include "third_party/blink/public/platform/web_theme_engine.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_shadow_root_init.h"
#include "third_party/blink/renderer/core/animation/animation_clock.h"
#include "third_party/blink/renderer/core/animation/element_animations.h"
#include "third_party/blink/renderer/core/css/cascade_layer.h"
#include "third_party/blink/renderer/core/css/cascade_layer_map.h"
#include "third_party/blink/renderer/core/css/counter_style.h"
#include "third_party/blink/renderer/core/css/css_font_selector.h"
#include "third_party/blink/renderer/core/css/css_media_rule.h"
#include "third_party/blink/renderer/core/css/css_rule_list.h"
#include "third_party/blink/renderer/core/css/css_style_rule.h"
#include "third_party/blink/renderer/core/css/css_style_sheet.h"
#include "third_party/blink/renderer/core/css/css_test_helpers.h"
#include "third_party/blink/renderer/core/css/media_feature_names.h"
#include "third_party/blink/renderer/core/css/media_query_list.h"
#include "third_party/blink/renderer/core/css/media_query_list_listener.h"
#include "third_party/blink/renderer/core/css/media_query_matcher.h"
#include "third_party/blink/renderer/core/css/parser/css_parser_context.h"
#include "third_party/blink/renderer/core/css/parser/css_tokenizer.h"
#include "third_party/blink/renderer/core/css/properties/css_property_ref.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/css/property_registry.h"
#include "third_party/blink/renderer/core/css/resolver/match_request.h"
#include "third_party/blink/renderer/core/css/resolver/scoped_style_resolver.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver_stats.h"
#include "third_party/blink/renderer/core/css/style_change_reason.h"
#include "third_party/blink/renderer/core/css/style_scope_frame.h"
#include "third_party/blink/renderer/core/css/style_sheet_collection.h"
#include "third_party/blink/renderer/core/css/style_sheet_contents.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_context.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/first_letter_pseudo_element.h"
#include "third_party/blink/renderer/core/dom/pseudo_element.h"
#include "third_party/blink/renderer/core/dom/scriptable_document_parser.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/dom/slot_assignment_engine.h"
#include "third_party/blink/renderer/core/dom/text.h"
#include "third_party/blink/renderer/core/execution_context/security_context.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/viewport_data.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/forms/html_select_element.h"
#include "third_party/blink/renderer/core/html/html_anchor_element.h"
#include "third_party/blink/renderer/core/html/html_collection.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/html/html_iframe_element.h"
#include "third_party/blink/renderer/core/html/html_span_element.h"
#include "third_party/blink/renderer/core/html/html_style_element.h"
#include "third_party/blink/renderer/core/html/media/html_media_element.h"
#include "third_party/blink/renderer/core/html/track/text_track.h"
#include "third_party/blink/renderer/core/html/track/text_track_list.h"
#include "third_party/blink/renderer/core/layout/custom_scrollbar.h"
#include "third_party/blink/renderer/core/layout/layout_counter.h"
#include "third_party/blink/renderer/core/layout/layout_custom_scrollbar_part.h"
#include "third_party/blink/renderer/core/layout/layout_text_fragment.h"
#include "third_party/blink/renderer/core/layout/layout_theme.h"
#include "third_party/blink/renderer/core/layout/list/list_marker.h"
#include "third_party/blink/renderer/core/page/focus_controller.h"
#include "third_party/blink/renderer/core/page/page_animator.h"
#include "third_party/blink/renderer/core/page/viewport_description.h"
#include "third_party/blink/renderer/core/testing/color_scheme_helper.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/network/network_state_notifier.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/testing_platform_support.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/text/format.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"
#include "ui/base/mojom/window_show_state.mojom-blink.h"
#include "ui/gfx/geometry/size_f.h"

namespace blink {

class StyleEngineTest : public PageTestBase {
 protected:
  bool IsDocumentStyleSheetCollectionClean() {
    return !GetStyleEngine().ShouldUpdateDocumentStyleSheetCollection();
  }

  void ApplyRuleSetInvalidation(TreeScope&, const String& css_text);

  // A wrapper to add a reason for UpdateAllLifecyclePhases
  void UpdateAllLifecyclePhases() {
    GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  }

  Node* GetStyleRecalcRoot() {
    return GetStyleEngine().style_recalc_root_.GetRootNode();
  }

  const CSSValue* ComputedValue(Element* element, String property_name) {
    AtomicString atomic_name(property_name);
    CSSPropertyRef ref(&atomic_name, GetDocument());
    DCHECK(ref.IsValid());
    return ref.GetProperty().CSSValueFromComputedStyle(
        element->ComputedStyleRef(),
        /* layout_object */ nullptr,
        /* allow_visited_style */ false, CSSValuePhase::kResolvedValue);
  }

  void InjectSheet(String key, WebCssOrigin origin, String text) {
    auto* context = MakeGarbageCollected<CSSParserContext>(GetDocument());
    auto* sheet = MakeGarbageCollected<StyleSheetContents>(context);
    sheet->ParseString(text);
    GetStyleEngine().InjectSheet(StyleSheetKey(key), sheet, origin);
  }

  bool IsUseCounted(mojom::WebFeature feature) {
    return GetDocument().IsUseCounted(feature);
  }

  bool IsWebDXFeatureCounted(mojom::blink::WebDXFeature feature) {
    return GetDocument().IsWebDXFeatureCounted(feature);
  }

  void ClearUseCounter(mojom::WebFeature feature) {
    GetDocument().ClearUseCounterForTesting(feature);
    DCHECK(!IsUseCounted(feature));
  }

  void ClearWebDXFeatureCounter(mojom::blink::WebDXFeature feature) {
    GetDocument().ClearWebDXFeatureCounterForTesting(feature);
    DCHECK(!IsWebDXFeatureCounted(feature));
  }

  String GetListMarkerText(LayoutObject* list_item) {
    LayoutObject* marker = ListMarker::MarkerFromListItem(list_item);
    return ListMarker::Get(marker)->GetTextChild(*marker).TransformedText();
  }

  size_t FillOrClipPathCacheSize() {
    return GetStyleEngine().fill_or_clip_path_uri_value_cache_.size();
  }

  void SimulateFrame() {
    auto new_time = GetAnimationClock().CurrentTime() + base::Milliseconds(100);
    GetPage().Animator().ServiceScriptedAnimations(new_time);
  }

  std::unique_ptr<DummyPageHolder> DummyPageHolderWithHTML(String html) {
    auto holder = std::make_unique<DummyPageHolder>(gfx::Size(800, 600));
    holder->GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
        html);
    holder->GetDocument().View()->UpdateAllLifecyclePhasesForTest();
    return holder;
  }

  wtf_size_t FunctionalMediaQueryResultsSize() {
    return GetStyleEngine().functional_media_query_results_.size();
  }

  StyleSheetCollection& GetDocumentStyleSheetCollection() {
    return GetStyleEngine().GetDocumentStyleSheetCollection();
  }

  wtf_size_t MixinCacheRevisionCount() {
    return GetDocumentStyleSheetCollection().mixin_cache_revisions_.size();
  }

  // Returns the total size of the random() base value caches (element-shared
  // and element-dependent).
  wtf_size_t GetRandomBaseValueCacheSize() {
    return GetStyleEngine().random_base_value_cache_.size() +
           GetStyleEngine().element_shared_random_base_value_cache_.size();
  }

 public:
  static bool HasRegisteredTextTrack(StyleEngine& engine, TextTrack* track) {
    return engine.text_tracks_.Contains(track);
  }
};

class StyleEngineContainerQueryTest : public StyleEngineTest {};

void StyleEngineTest::ApplyRuleSetInvalidation(TreeScope& tree_scope,
                                               const String& css_text) {
  auto* sheet = MakeGarbageCollected<StyleSheetContents>(
      MakeGarbageCollected<CSSParserContext>(
          kHTMLStandardMode, SecureContextMode::kInsecureContext));
  sheet->ParseString(css_text);
  RuleSet& rule_set = sheet->EnsureRuleSet(
      MediaQueryEvaluator(GetDocument().GetFrame()), /*mixins=*/{});
  rule_set.CompactRulesIfNeeded();
  RuleSetGroup rule_set_group(/*rule_set_group_index=*/0u);
  rule_set_group.AddRuleSet(&rule_set);
  SelectorFilter selector_filter;
  selector_filter.PushAllParentsOf(tree_scope);
  StyleScopeFrame style_scope_frame(
      IsA<ShadowRoot>(tree_scope)
          ? To<ShadowRoot>(tree_scope).host()
          : *tree_scope.GetDocument().documentElement());
  GetStyleEngine().ApplyRuleSetInvalidationForTreeScope(
      tree_scope, tree_scope.RootNode(), selector_filter, style_scope_frame,
      base::span_from_ref(rule_set_group), /*changed_rule_flags=*/{},
      InvalidationScope::kCurrentScope);
}

TEST_F(StyleEngineTest, ClearWebDXFeatureCounter) {
  // Chosen arbitrarily.
  WebDXFeature feature = WebDXFeature::kViewportUnitVariants;

  EXPECT_FALSE(IsWebDXFeatureCounted(feature));
  GetDocument().CountWebDXFeature(feature);
  EXPECT_TRUE(IsWebDXFeatureCounted(feature));
  ClearWebDXFeatureCounter(feature);
  EXPECT_FALSE(IsWebDXFeatureCounted(feature));
}

TEST_F(StyleEngineTest, DocumentDirtyAfterInject) {
  auto* parsed_sheet = MakeGarbageCollected<StyleSheetContents>(
      MakeGarbageCollected<CSSParserContext>(GetDocument()));
  parsed_sheet->ParseString("div {}");
  GetStyleEngine().InjectSheet(g_empty_atom, parsed_sheet);
  EXPECT_FALSE(IsDocumentStyleSheetCollectionClean());
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(IsDocumentStyleSheetCollectionClean());
}

TEST_F(StyleEngineTest, UnrelatedStyleChangePreservesMixinMapIdentity) {
  ScopedCSSMixinsForTest scoped_css_mixins(true);
  SetBodyInnerHTML(R"HTML(
    <style id="mixins">
      @mixin --mixin() {
        color: green;
      }
    </style>
    <style id="unrelated">#unused { color: red; }</style>
  )HTML");
  UpdateAllLifecyclePhases();

  StyleSheetCollection& collection = GetDocumentStyleSheetCollection();
  ASSERT_TRUE(collection.Mixins().map_identifier.has_value());
  const uint64_t original_identifier =
      collection.Mixins().map_identifier.value();

  GetElementById("unrelated")->setTextContent("#unused { color: blue; }");
  UpdateAllLifecyclePhases();
  EXPECT_EQ(original_identifier, collection.Mixins().map_identifier);

  GetElementById("mixins")->setTextContent(R"CSS(
        @mixin --mixin() {
          color: blue;
        }
      )CSS");
  UpdateAllLifecyclePhases();
  EXPECT_NE(original_identifier, collection.Mixins().map_identifier);
}

TEST_F(StyleEngineTest, MixinFreeSheetsSkipMixinBookkeeping) {
  ScopedCSSMixinsForTest scoped_css_mixins(true);
  SetBodyInnerHTML(R"HTML(
    <style>
      @media (min-width: 1px) {
        @supports (display: block) {
          #target { color: green; }
        }
      }
    </style>
    <style id="unrelated">#unused { color: red; }</style>
    <div id="target"></div>
  )HTML");
  UpdateAllLifecyclePhases();

  EXPECT_EQ(0u, MixinCacheRevisionCount());
  EXPECT_FALSE(GetDocumentStyleSheetCollection().Mixins().HasMixins());

  GetElementById("unrelated")->setTextContent("#unused { color: blue; }");
  UpdateAllLifecyclePhases();
  EXPECT_EQ(0u, MixinCacheRevisionCount());
}

TEST_F(StyleEngineTest, MixinCacheRevisionsExcludeMixinFreeSheets) {
  ScopedCSSMixinsForTest scoped_css_mixins(true);
  SetBodyInnerHTML(R"HTML(
    <style>
      @mixin --mixin() {
        @result { color: green; }
      }
    </style>
    <style>#target { @apply --mixin; }</style>
    <style>#unused { color: red; }</style>
    <div id="target"></div>
  )HTML");
  UpdateAllLifecyclePhases();

  EXPECT_EQ(1u, MixinCacheRevisionCount());
  EXPECT_TRUE(GetDocumentStyleSheetCollection().Mixins().HasMixins());
}

TEST_F(StyleEngineTest, RemovingLastMixinClearsMixinBookkeeping) {
  ScopedCSSMixinsForTest scoped_css_mixins(true);
  SetBodyInnerHTML(R"HTML(
    <style id="mixins">
      @mixin --mixin() {
        @result { color: green; }
      }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();

  EXPECT_EQ(1u, MixinCacheRevisionCount());
  EXPECT_TRUE(GetDocumentStyleSheetCollection().Mixins().HasMixins());

  GetElementById("mixins")->setTextContent("#unused { color: red; }");
  UpdateAllLifecyclePhases();
  EXPECT_EQ(0u, MixinCacheRevisionCount());
  EXPECT_FALSE(GetDocumentStyleSheetCollection().Mixins().HasMixins());

  GetElementById("mixins")->setTextContent("#unused { color: blue; }");
  UpdateAllLifecyclePhases();
  EXPECT_EQ(0u, MixinCacheRevisionCount());
}

TEST_F(StyleEngineTest, AnalyzedInject) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
     @font-face {
      font-family: 'Cool Font';
      src: url(dummy);
      font-weight: bold;
     }
     :root {
      --stop-color: black !important;
      --go-color: white;
     }
     #t1 { color: red !important }
     #t2 { color: black }
     #t4 { font-family: 'Cool Font'; font-weight: bold; font-style: italic }
     #t5 { animation-name: dummy-animation }
     #t6 { color: var(--stop-color); }
     #t7 { color: var(--go-color); }
     .red { color: red; }
     #t11 { color: white; }
    </style>
    <div id='t1'>Green</div>
    <div id='t2'>White</div>
    <div id='t3' style='color: black !important'>White</div>
    <div id='t4'>I look cool.</div>
    <div id='t5'>I animate!</div>
    <div id='t6'>Stop!</div>
    <div id='t7'>Go</div>
    <div id='t8' style='color: white !important'>screen: Red; print: Black</div>
    <div id='t9' class='red'>Green</div>
    <div id='t10' style='color: black !important'>Black</div>
    <div id='t11'>White</div>
    <div></div>
  )HTML");
  UpdateAllLifecyclePhases();

  Element* t1 = GetElementById("t1");
  Element* t2 = GetElementById("t2");
  Element* t3 = GetElementById("t3");
  ASSERT_TRUE(t1);
  ASSERT_TRUE(t2);
  ASSERT_TRUE(t3);
  ASSERT_TRUE(t1->GetComputedStyle());
  ASSERT_TRUE(t2->GetComputedStyle());
  ASSERT_TRUE(t3->GetComputedStyle());
  EXPECT_EQ(
      Color::FromRGB(255, 0, 0),
      t1->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
  EXPECT_EQ(
      Color::FromRGB(0, 0, 0),
      t2->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
  EXPECT_EQ(
      Color::FromRGB(0, 0, 0),
      t3->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  const unsigned initial_count = GetStyleEngine().StyleForElementCount();

  auto* green_parsed_sheet = MakeGarbageCollected<StyleSheetContents>(
      MakeGarbageCollected<CSSParserContext>(GetDocument()));
  green_parsed_sheet->ParseString(
      "#t1 { color: green !important }"
      "#t2 { color: white !important }"
      "#t3 { color: white }");
  StyleSheetKey green_key("green");
  GetStyleEngine().InjectSheet(green_key, green_parsed_sheet,
                               WebCssOrigin::kUser);
  UpdateAllLifecyclePhases();

  EXPECT_EQ(3u, GetStyleEngine().StyleForElementCount() - initial_count);

  ASSERT_TRUE(t1->GetComputedStyle());
  ASSERT_TRUE(t2->GetComputedStyle());
  ASSERT_TRUE(t3->GetComputedStyle());

  // Important user rules override both regular and important author rules.
  EXPECT_EQ(
      Color::FromRGB(0, 128, 0),
      t1->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
  EXPECT_EQ(
      Color::FromRGB(255, 255, 255),
      t2->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
  EXPECT_EQ(
      Color::FromRGB(0, 0, 0),
      t3->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  auto* blue_parsed_sheet = MakeGarbageCollected<StyleSheetContents>(
      MakeGarbageCollected<CSSParserContext>(GetDocument()));
  blue_parsed_sheet->ParseString(
      "#t1 { color: blue !important }"
      "#t2 { color: silver }"
      "#t3 { color: silver !important }");
  StyleSheetKey blue_key("blue");
  GetStyleEngine().InjectSheet(blue_key, blue_parsed_sheet,
                               WebCssOrigin::kUser);
  UpdateAllLifecyclePhases();

  EXPECT_EQ(6u, GetStyleEngine().StyleForElementCount() - initial_count);

  ASSERT_TRUE(t1->GetComputedStyle());
  ASSERT_TRUE(t2->GetComputedStyle());
  ASSERT_TRUE(t3->GetComputedStyle());

  // Only important user rules override previously set important user rules.
  EXPECT_EQ(
      Color::FromRGB(0, 0, 255),
      t1->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
  EXPECT_EQ(
      Color::FromRGB(255, 255, 255),
      t2->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
  // Important user rules override inline author rules.
  EXPECT_EQ(
      Color::FromRGB(192, 192, 192),
      t3->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  GetStyleEngine().RemoveInjectedSheet(green_key, WebCssOrigin::kUser);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(9u, GetStyleEngine().StyleForElementCount() - initial_count);
  ASSERT_TRUE(t1->GetComputedStyle());
  ASSERT_TRUE(t2->GetComputedStyle());
  ASSERT_TRUE(t3->GetComputedStyle());

  // Regular user rules do not override author rules.
  EXPECT_EQ(
      Color::FromRGB(0, 0, 255),
      t1->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
  EXPECT_EQ(
      Color::FromRGB(0, 0, 0),
      t2->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
  EXPECT_EQ(
      Color::FromRGB(192, 192, 192),
      t3->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  GetStyleEngine().RemoveInjectedSheet(blue_key, WebCssOrigin::kUser);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(12u, GetStyleEngine().StyleForElementCount() - initial_count);
  ASSERT_TRUE(t1->GetComputedStyle());
  ASSERT_TRUE(t2->GetComputedStyle());
  ASSERT_TRUE(t3->GetComputedStyle());
  EXPECT_EQ(
      Color::FromRGB(255, 0, 0),
      t1->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
  EXPECT_EQ(
      Color::FromRGB(0, 0, 0),
      t2->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
  EXPECT_EQ(
      Color::FromRGB(0, 0, 0),
      t3->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  // @font-face rules

  Element* t4 = GetElementById("t4");
  ASSERT_TRUE(t4);
  ASSERT_TRUE(t4->GetComputedStyle());

  // There's only one font and it's bold and normal.
  EXPECT_EQ(1u, GetStyleEngine()
                    .GetFontSelector()
                    ->GetFontFaceCache()
                    ->GetNumSegmentedFacesForTesting());
  CSSSegmentedFontFace* font_face =
      GetStyleEngine().GetFontSelector()->GetFontFaceCache()->Get(
          t4->GetComputedStyle()->GetFontDescription(),
          AtomicString("Cool Font"));
  EXPECT_TRUE(font_face);
  FontSelectionCapabilities capabilities =
      font_face->GetFontSelectionCapabilities();
  ASSERT_EQ(capabilities.weight,
            FontSelectionRange({kBoldWeightValue, kBoldWeightValue}));
  ASSERT_EQ(capabilities.slope,
            FontSelectionRange({kNormalSlopeValue, kNormalSlopeValue}));

  auto* font_face_parsed_sheet = MakeGarbageCollected<StyleSheetContents>(
      MakeGarbageCollected<CSSParserContext>(GetDocument()));
  font_face_parsed_sheet->ParseString(
      "@font-face {"
      " font-family: 'Cool Font';"
      " src: url(dummy);"
      " font-weight: bold;"
      " font-style: italic;"
      "}");
  StyleSheetKey font_face_key("font_face");
  GetStyleEngine().InjectSheet(font_face_key, font_face_parsed_sheet,
                               WebCssOrigin::kUser);
  UpdateAllLifecyclePhases();

  // After injecting a more specific font, now there are two and the
  // bold-italic one is selected.
  EXPECT_EQ(2u, GetStyleEngine()
                    .GetFontSelector()
                    ->GetFontFaceCache()
                    ->GetNumSegmentedFacesForTesting());
  font_face = GetStyleEngine().GetFontSelector()->GetFontFaceCache()->Get(
      t4->GetComputedStyle()->GetFontDescription(), AtomicString("Cool Font"));
  EXPECT_TRUE(font_face);
  capabilities = font_face->GetFontSelectionCapabilities();
  ASSERT_EQ(capabilities.weight,
            FontSelectionRange({kBoldWeightValue, kBoldWeightValue}));
  ASSERT_EQ(capabilities.slope,
            FontSelectionRange({kItalicSlopeValue, kItalicSlopeValue}));

  auto* style_element = MakeGarbageCollected<HTMLStyleElement>(GetDocument());
  style_element->SetInnerHTMLWithoutTrustedTypes(
      "@font-face {"
      " font-family: 'Cool Font';"
      " src: url(dummy);"
      " font-weight: normal;"
      " font-style: italic;"
      "}");
  GetDocument().body()->AppendChild(style_element);
  UpdateAllLifecyclePhases();

  // Now there are three fonts, but the newest one does not override the older,
  // better matching one.
  EXPECT_EQ(3u, GetStyleEngine()
                    .GetFontSelector()
                    ->GetFontFaceCache()
                    ->GetNumSegmentedFacesForTesting());
  font_face = GetStyleEngine().GetFontSelector()->GetFontFaceCache()->Get(
      t4->GetComputedStyle()->GetFontDescription(), AtomicString("Cool Font"));
  EXPECT_TRUE(font_face);
  capabilities = font_face->GetFontSelectionCapabilities();
  ASSERT_EQ(capabilities.weight,
            FontSelectionRange({kBoldWeightValue, kBoldWeightValue}));
  ASSERT_EQ(capabilities.slope,
            FontSelectionRange({kItalicSlopeValue, kItalicSlopeValue}));

  GetStyleEngine().RemoveInjectedSheet(font_face_key, WebCssOrigin::kUser);
  UpdateAllLifecyclePhases();

  // After removing the injected style sheet we're left with a bold-normal and
  // a normal-italic font, and the latter is selected by the matching algorithm
  // as font-style trumps font-weight.
  EXPECT_EQ(2u, GetStyleEngine()
                    .GetFontSelector()
                    ->GetFontFaceCache()
                    ->GetNumSegmentedFacesForTesting());
  font_face = GetStyleEngine().GetFontSelector()->GetFontFaceCache()->Get(
      t4->GetComputedStyle()->GetFontDescription(), AtomicString("Cool Font"));
  EXPECT_TRUE(font_face);
  capabilities = font_face->GetFontSelectionCapabilities();
  ASSERT_EQ(capabilities.weight,
            FontSelectionRange({kNormalWeightValue, kNormalWeightValue}));
  ASSERT_EQ(capabilities.slope,
            FontSelectionRange({kItalicSlopeValue, kItalicSlopeValue}));

  // @keyframes rules

  Element* t5 = GetElementById("t5");
  ASSERT_TRUE(t5);

  // There's no @keyframes rule named dummy-animation
  ASSERT_FALSE(
      GetStyleEngine()
          .GetStyleResolver()
          .FindKeyframesRule(t5, t5, AtomicString("dummy-animation"), nullptr)
          .rule);

  auto* keyframes_parsed_sheet = MakeGarbageCollected<StyleSheetContents>(
      MakeGarbageCollected<CSSParserContext>(GetDocument()));
  keyframes_parsed_sheet->ParseString("@keyframes dummy-animation { from {} }");
  StyleSheetKey keyframes_key("keyframes");
  GetStyleEngine().InjectSheet(keyframes_key, keyframes_parsed_sheet,
                               WebCssOrigin::kUser);
  UpdateAllLifecyclePhases();

  // After injecting the style sheet, a @keyframes rule named dummy-animation
  // is found with one keyframe.
  StyleRuleKeyframes* keyframes =
      GetStyleEngine()
          .GetStyleResolver()
          .FindKeyframesRule(t5, t5, AtomicString("dummy-animation"), nullptr)
          .rule;
  ASSERT_TRUE(keyframes);
  EXPECT_EQ(1u, keyframes->Keyframes().size());

  style_element = MakeGarbageCollected<HTMLStyleElement>(GetDocument());
  style_element->SetInnerHTMLWithoutTrustedTypes(
      "@keyframes dummy-animation { from {} to {} }");
  GetDocument().body()->AppendChild(style_element);
  UpdateAllLifecyclePhases();

  // Author @keyframes rules take precedence; now there are two keyframes (from
  // and to).
  keyframes =
      GetStyleEngine()
          .GetStyleResolver()
          .FindKeyframesRule(t5, t5, AtomicString("dummy-animation"), nullptr)
          .rule;
  ASSERT_TRUE(keyframes);
  EXPECT_EQ(2u, keyframes->Keyframes().size());

  GetDocument().body()->RemoveChild(style_element);
  UpdateAllLifecyclePhases();

  keyframes =
      GetStyleEngine()
          .GetStyleResolver()
          .FindKeyframesRule(t5, t5, AtomicString("dummy-animation"), nullptr)
          .rule;
  ASSERT_TRUE(keyframes);
  EXPECT_EQ(1u, keyframes->Keyframes().size());

  GetStyleEngine().RemoveInjectedSheet(keyframes_key, WebCssOrigin::kUser);
  UpdateAllLifecyclePhases();

  // Injected @keyframes rules are no longer available once removed.
  ASSERT_FALSE(
      GetStyleEngine()
          .GetStyleResolver()
          .FindKeyframesRule(t5, t5, AtomicString("dummy-animation"), nullptr)
          .rule);

  // Custom properties

  Element* t6 = GetElementById("t6");
  Element* t7 = GetElementById("t7");
  ASSERT_TRUE(t6);
  ASSERT_TRUE(t7);
  ASSERT_TRUE(t6->GetComputedStyle());
  ASSERT_TRUE(t7->GetComputedStyle());
  EXPECT_EQ(
      Color::FromRGB(0, 0, 0),
      t6->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
  EXPECT_EQ(
      Color::FromRGB(255, 255, 255),
      t7->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  auto* custom_properties_parsed_sheet =
      MakeGarbageCollected<StyleSheetContents>(
          MakeGarbageCollected<CSSParserContext>(GetDocument()));
  custom_properties_parsed_sheet->ParseString(
      ":root {"
      " --stop-color: red !important;"
      " --go-color: green;"
      "}");
  StyleSheetKey custom_properties_key("custom_properties");
  GetStyleEngine().InjectSheet(custom_properties_key,
                               custom_properties_parsed_sheet,
                               WebCssOrigin::kUser);
  UpdateAllLifecyclePhases();
  ASSERT_TRUE(t6->GetComputedStyle());
  ASSERT_TRUE(t7->GetComputedStyle());
  EXPECT_EQ(
      Color::FromRGB(255, 0, 0),
      t6->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
  EXPECT_EQ(
      Color::FromRGB(255, 255, 255),
      t7->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  GetStyleEngine().RemoveInjectedSheet(custom_properties_key,
                                       WebCssOrigin::kUser);
  UpdateAllLifecyclePhases();
  ASSERT_TRUE(t6->GetComputedStyle());
  ASSERT_TRUE(t7->GetComputedStyle());
  EXPECT_EQ(
      Color::FromRGB(0, 0, 0),
      t6->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
  EXPECT_EQ(
      Color::FromRGB(255, 255, 255),
      t7->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  // Media queries

  Element* t8 = GetElementById("t8");
  ASSERT_TRUE(t8);
  ASSERT_TRUE(t8->GetComputedStyle());
  EXPECT_EQ(
      Color::FromRGB(255, 255, 255),
      t8->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  auto* media_queries_parsed_sheet = MakeGarbageCollected<StyleSheetContents>(
      MakeGarbageCollected<CSSParserContext>(GetDocument()));
  media_queries_parsed_sheet->ParseString(
      "@media screen {"
      " #t8 {"
      "  color: red !important;"
      " }"
      "}"
      "@media print {"
      " #t8 {"
      "  color: black !important;"
      " }"
      "}");
  StyleSheetKey media_queries_sheet_key("media_queries_sheet");
  GetStyleEngine().InjectSheet(media_queries_sheet_key,
                               media_queries_parsed_sheet, WebCssOrigin::kUser);
  UpdateAllLifecyclePhases();
  ASSERT_TRUE(t8->GetComputedStyle());
  EXPECT_EQ(
      Color::FromRGB(255, 0, 0),
      t8->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  gfx::SizeF page_size(400, 400);
  GetDocument().GetFrame()->StartPrinting(WebPrintParams(page_size));
  ASSERT_TRUE(t8->GetComputedStyle());
  EXPECT_EQ(
      Color::FromRGB(0, 0, 0),
      t8->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  GetDocument().GetFrame()->EndPrinting();
  ASSERT_TRUE(t8->GetComputedStyle());
  EXPECT_EQ(
      Color::FromRGB(255, 0, 0),
      t8->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  GetStyleEngine().RemoveInjectedSheet(media_queries_sheet_key,
                                       WebCssOrigin::kUser);
  UpdateAllLifecyclePhases();
  ASSERT_TRUE(t8->GetComputedStyle());
  EXPECT_EQ(
      Color::FromRGB(255, 255, 255),
      t8->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  // Author style sheets

  Element* t9 = GetElementById("t9");
  Element* t10 = GetElementById("t10");
  ASSERT_TRUE(t9);
  ASSERT_TRUE(t10);
  ASSERT_TRUE(t9->GetComputedStyle());
  ASSERT_TRUE(t10->GetComputedStyle());
  EXPECT_EQ(
      Color::FromRGB(255, 0, 0),
      t9->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
  EXPECT_EQ(
      Color::FromRGB(0, 0, 0),
      t10->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  auto* parsed_author_sheet = MakeGarbageCollected<StyleSheetContents>(
      MakeGarbageCollected<CSSParserContext>(GetDocument()));
  parsed_author_sheet->ParseString(
      "#t9 {"
      " color: green;"
      "}"
      "#t10 {"
      " color: white !important;"
      "}");
  StyleSheetKey author_sheet_key("author_sheet");
  GetStyleEngine().InjectSheet(author_sheet_key, parsed_author_sheet,
                               WebCssOrigin::kAuthor);
  UpdateAllLifecyclePhases();
  ASSERT_TRUE(t9->GetComputedStyle());
  ASSERT_TRUE(t10->GetComputedStyle());

  // Specificity works within author origin.
  EXPECT_EQ(
      Color::FromRGB(0, 128, 0),
      t9->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
  // Important author rules do not override important inline author rules.
  EXPECT_EQ(
      Color::FromRGB(0, 0, 0),
      t10->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  GetStyleEngine().RemoveInjectedSheet(author_sheet_key, WebCssOrigin::kAuthor);
  UpdateAllLifecyclePhases();
  ASSERT_TRUE(t9->GetComputedStyle());
  ASSERT_TRUE(t10->GetComputedStyle());
  EXPECT_EQ(
      Color::FromRGB(255, 0, 0),
      t9->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
  EXPECT_EQ(
      Color::FromRGB(0, 0, 0),
      t10->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  // Style sheet removal

  Element* t11 = GetElementById("t11");
  ASSERT_TRUE(t11);
  ASSERT_TRUE(t11->GetComputedStyle());
  EXPECT_EQ(
      Color::FromRGB(255, 255, 255),
      t11->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  auto* parsed_removable_red_sheet = MakeGarbageCollected<StyleSheetContents>(
      MakeGarbageCollected<CSSParserContext>(GetDocument()));
  parsed_removable_red_sheet->ParseString("#t11 { color: red !important; }");
  StyleSheetKey removable_red_sheet_key("removable_red_sheet");
  GetStyleEngine().InjectSheet(removable_red_sheet_key,
                               parsed_removable_red_sheet, WebCssOrigin::kUser);
  UpdateAllLifecyclePhases();
  ASSERT_TRUE(t11->GetComputedStyle());

  EXPECT_EQ(
      Color::FromRGB(255, 0, 0),
      t11->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  auto* parsed_removable_green_sheet = MakeGarbageCollected<StyleSheetContents>(
      MakeGarbageCollected<CSSParserContext>(GetDocument()));
  parsed_removable_green_sheet->ParseString(
      "#t11 { color: green !important; }");
  StyleSheetKey removable_green_sheet_key("removable_green_sheet");
  GetStyleEngine().InjectSheet(removable_green_sheet_key,
                               parsed_removable_green_sheet,
                               WebCssOrigin::kUser);
  UpdateAllLifecyclePhases();
  ASSERT_TRUE(t11->GetComputedStyle());

  EXPECT_EQ(
      Color::FromRGB(0, 128, 0),
      t11->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  auto* parsed_removable_red_sheet2 = MakeGarbageCollected<StyleSheetContents>(
      MakeGarbageCollected<CSSParserContext>(GetDocument()));
  parsed_removable_red_sheet2->ParseString("#t11 { color: red !important; }");
  GetStyleEngine().InjectSheet(removable_red_sheet_key,
                               parsed_removable_red_sheet2,
                               WebCssOrigin::kUser);
  UpdateAllLifecyclePhases();
  ASSERT_TRUE(t11->GetComputedStyle());

  EXPECT_EQ(
      Color::FromRGB(255, 0, 0),
      t11->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  GetStyleEngine().RemoveInjectedSheet(removable_red_sheet_key,
                                       WebCssOrigin::kAuthor);
  UpdateAllLifecyclePhases();
  ASSERT_TRUE(t11->GetComputedStyle());

  // Removal works only within the same origin.
  EXPECT_EQ(
      Color::FromRGB(255, 0, 0),
      t11->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  GetStyleEngine().RemoveInjectedSheet(removable_red_sheet_key,
                                       WebCssOrigin::kUser);
  UpdateAllLifecyclePhases();
  ASSERT_TRUE(t11->GetComputedStyle());

  // The last sheet with the given key is removed.
  EXPECT_EQ(
      Color::FromRGB(0, 128, 0),
      t11->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  GetStyleEngine().RemoveInjectedSheet(removable_green_sheet_key,
                                       WebCssOrigin::kUser);
  UpdateAllLifecyclePhases();
  ASSERT_TRUE(t11->GetComputedStyle());

  // Only the last sheet with the given key is removed.
  EXPECT_EQ(
      Color::FromRGB(255, 0, 0),
      t11->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  GetStyleEngine().RemoveInjectedSheet(removable_red_sheet_key,
                                       WebCssOrigin::kUser);
  UpdateAllLifecyclePhases();
  ASSERT_TRUE(t11->GetComputedStyle());

  EXPECT_EQ(
      Color::FromRGB(255, 255, 255),
      t11->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, HoverActiveNotMatchedWhilePrinting) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #target { color: rgb(0, 0, 0); }
      #target:hover { color: rgb(255, 0, 0); }
      #target:active { color: rgb(0, 255, 0); }
    </style>
    <div id="target"></div>
  )HTML");

  Element* target = GetElementById("target");

  target->SetHovered(true);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(
      Color::FromRGB(255, 0, 0),
      target->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  gfx::SizeF page_size(400, 400);
  GetDocument().GetFrame()->StartPrinting(WebPrintParams(page_size));
  EXPECT_EQ(
      Color::FromRGB(0, 0, 0),
      target->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
  GetDocument().GetFrame()->EndPrinting();

  target->SetHovered(false);
  target->SetActive(true);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(
      Color::FromRGB(0, 255, 0),
      target->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  GetDocument().GetFrame()->StartPrinting(WebPrintParams(page_size));
  EXPECT_EQ(
      Color::FromRGB(0, 0, 0),
      target->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
  GetDocument().GetFrame()->EndPrinting();
}

TEST_F(StyleEngineTest, InjectedUserNoAuthorFontFace) {
  UpdateAllLifecyclePhases();

  FontDescription font_description;
  FontFaceCache* cache = GetStyleEngine().GetFontSelector()->GetFontFaceCache();
  EXPECT_FALSE(cache->Get(font_description, AtomicString("User")));

  auto* user_sheet = MakeGarbageCollected<StyleSheetContents>(
      MakeGarbageCollected<CSSParserContext>(GetDocument()));
  user_sheet->ParseString(
      "@font-face {"
      "  font-family: 'User';"
      "  src: url(font.ttf);"
      "}");

  StyleSheetKey user_key("user");
  GetStyleEngine().InjectSheet(user_key, user_sheet, WebCssOrigin::kUser);

  UpdateAllLifecyclePhases();

  EXPECT_TRUE(cache->Get(font_description, AtomicString("User")));
}

TEST_F(StyleEngineTest, InjectedFontFace) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
     @font-face {
      font-family: 'Author';
      src: url(user);
     }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();

  FontDescription font_description;
  FontFaceCache* cache = GetStyleEngine().GetFontSelector()->GetFontFaceCache();
  EXPECT_TRUE(cache->Get(font_description, AtomicString("Author")));
  EXPECT_FALSE(cache->Get(font_description, AtomicString("User")));

  auto* user_sheet = MakeGarbageCollected<StyleSheetContents>(
      MakeGarbageCollected<CSSParserContext>(GetDocument()));
  user_sheet->ParseString(
      "@font-face {"
      "  font-family: 'User';"
      "  src: url(author);"
      "}");

  StyleSheetKey user_key("user");
  GetStyleEngine().InjectSheet(user_key, user_sheet, WebCssOrigin::kUser);

  UpdateAllLifecyclePhases();

  EXPECT_TRUE(cache->Get(font_description, AtomicString("Author")));
  EXPECT_TRUE(cache->Get(font_description, AtomicString("User")));
}

TEST_F(StyleEngineTest, IgnoreInvalidPropertyValue) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<section><div id='t1'>Red</div></section>"
      "<style id='s1'>div { color: red; } section div#t1 { color:rgb(0");
  UpdateAllLifecyclePhases();

  Element* t1 = GetElementById("t1");
  ASSERT_TRUE(t1);
  ASSERT_TRUE(t1->GetComputedStyle());
  EXPECT_EQ(
      Color::FromRGB(255, 0, 0),
      t1->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, LazyParseInlineStyleSheetPreservesComputedStyle) {
  const char* kHtml =
      "<style>#t1 { color: rgb(0, 128, 0); font-weight: bold }</style>"
      "<div id='t1'></div>";

  auto computed_color = [&]() {
    GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(kHtml);
    UpdateAllLifecyclePhases();
    Element* t1 = GetElementById("t1");
    EXPECT_TRUE(t1);
    return t1->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor());
  };

  Color eager;
  {
    ScopedLazyParseInlineStyleSheetsForTest scoped_feature(false);
    eager = computed_color();
  }
  Color lazy;
  {
    ScopedLazyParseInlineStyleSheetsForTest scoped_feature(true);
    lazy = computed_color();
  }
  EXPECT_EQ(Color::FromRGB(0, 128, 0), eager);
  EXPECT_EQ(eager, lazy);
}

TEST_F(StyleEngineTest, TextToSheetCache) {
  auto* element = MakeGarbageCollected<HTMLStyleElement>(GetDocument());

  String sheet_text("div {}");
  TextPosition min_pos = TextPosition::MinimumPosition();

  CSSStyleSheet* sheet1 = GetStyleEngine().CreateSheet(
      *element, sheet_text, min_pos, PendingSheetType::kNonBlocking,
      RenderBlockingBehavior::kNonBlocking);

  // Check that the first sheet is not using a cached StyleSheetContents.
  EXPECT_FALSE(sheet1->Contents()->IsUsedFromTextCache());

  CSSStyleSheet* sheet2 = GetStyleEngine().CreateSheet(
      *element, sheet_text, min_pos, PendingSheetType::kNonBlocking,
      RenderBlockingBehavior::kNonBlocking);

  // Check that the second sheet uses the cached StyleSheetContents for the
  // first.
  EXPECT_EQ(sheet1->Contents(), sheet2->Contents());
  EXPECT_TRUE(sheet2->Contents()->IsUsedFromTextCache());

  sheet1 = nullptr;
  sheet2 = nullptr;
  element = nullptr;

  // Garbage collection should clear the weak reference in the
  // StyleSheetContents cache.
  ThreadState::Current()->CollectAllGarbageForTesting();

  element = MakeGarbageCollected<HTMLStyleElement>(GetDocument());
  sheet1 = GetStyleEngine().CreateSheet(*element, sheet_text, min_pos,
                                        PendingSheetType::kNonBlocking,
                                        RenderBlockingBehavior::kNonBlocking);

  // Check that we did not use a cached StyleSheetContents after the garbage
  // collection.
  EXPECT_FALSE(sheet1->Contents()->IsUsedFromTextCache());
}

TEST_F(StyleEngineTest, RuleSetInvalidationTypeSelectors) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div>
      <span></span>
      <div></div>
    </div>
    <b></b><b></b><b></b><b></b>
    <i id=i>
      <i>
        <b></b>
      </i>
    </i>
  )HTML");

  UpdateAllLifecyclePhases();

  unsigned before_count = GetStyleEngine().StyleForElementCount();
  ApplyRuleSetInvalidation(GetDocument(), "span { background: green}");
  UpdateAllLifecyclePhases();
  unsigned after_count = GetStyleEngine().StyleForElementCount();
  EXPECT_EQ(1u, after_count - before_count);

  before_count = after_count;
  ApplyRuleSetInvalidation(GetDocument(), "body div { background: green}");
  UpdateAllLifecyclePhases();
  after_count = GetStyleEngine().StyleForElementCount();
  EXPECT_EQ(2u, after_count - before_count);

  before_count = after_count;
  ApplyRuleSetInvalidation(GetDocument(), "div * { background: green}");
  UpdateAllLifecyclePhases();
  after_count = GetStyleEngine().StyleForElementCount();
  EXPECT_EQ(2u, after_count - before_count);

  before_count = GetStyleEngine().StyleForElementCount();
  ApplyRuleSetInvalidation(GetDocument(), "#i b { background: green}");
  UpdateAllLifecyclePhases();
  after_count = GetStyleEngine().StyleForElementCount();
  EXPECT_EQ(1u, after_count - before_count);
}

TEST_F(StyleEngineTest, RuleSetInvalidationCustomPseudo) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>progress { -webkit-appearance:none }</style>
    <progress></progress>
    <div></div><div></div><div></div><div></div><div></div><div></div>
  )HTML");

  UpdateAllLifecyclePhases();

  unsigned before_count = GetStyleEngine().StyleForElementCount();
  ApplyRuleSetInvalidation(GetDocument(),
                           "::-webkit-progress-bar { background: green }");
  UpdateAllLifecyclePhases();
  unsigned after_count = GetStyleEngine().StyleForElementCount();
  EXPECT_EQ(1u, after_count - before_count);
}

TEST_F(StyleEngineTest, RuleSetInvalidationHost) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<div id=nohost></div><div id=host></div>");
  Element* host = GetElementById("host");
  ASSERT_TRUE(host);

  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);

  shadow_root.SetInnerHTMLWithoutTrustedTypes(
      "<div></div><div></div><div></div>");
  UpdateAllLifecyclePhases();

  unsigned before_count = GetStyleEngine().StyleForElementCount();
  ApplyRuleSetInvalidation(shadow_root,
                           ":host(#nohost), #nohost { background: green}");
  UpdateAllLifecyclePhases();
  unsigned after_count = GetStyleEngine().StyleForElementCount();
  EXPECT_EQ(0u, after_count - before_count);

  before_count = after_count;
  ApplyRuleSetInvalidation(shadow_root, ":host(#host) { background: green}");
  UpdateAllLifecyclePhases();
  after_count = GetStyleEngine().StyleForElementCount();
  EXPECT_EQ(1u, after_count - before_count);

  before_count = after_count;
  ApplyRuleSetInvalidation(shadow_root, ":host(div) { background: green}");
  UpdateAllLifecyclePhases();
  after_count = GetStyleEngine().StyleForElementCount();
  EXPECT_EQ(1u, after_count - before_count);

  before_count = after_count;
  ApplyRuleSetInvalidation(shadow_root, ":host(*) { background: green}");
  UpdateAllLifecyclePhases();
  after_count = GetStyleEngine().StyleForElementCount();
  EXPECT_EQ(1u, after_count - before_count);

  before_count = after_count;
  ApplyRuleSetInvalidation(shadow_root, ":host(*) :hover { background: green}");
  UpdateAllLifecyclePhases();
  after_count = GetStyleEngine().StyleForElementCount();
  EXPECT_EQ(3u, after_count - before_count);
}

TEST_F(StyleEngineTest, RuleSetInvalidationSlotted) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id=host>
      <span slot=other class=s1></span>
      <span class=s2></span>
      <span class=s1></span>
      <span></span>
    </div>
  )HTML");

  Element* host = GetElementById("host");
  ASSERT_TRUE(host);

  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);

  shadow_root.SetInnerHTMLWithoutTrustedTypes(
      "<slot name=other></slot><slot></slot>");
  UpdateAllLifecyclePhases();

  unsigned before_count = GetStyleEngine().StyleForElementCount();
  ApplyRuleSetInvalidation(shadow_root, "::slotted(.s1) { background: green}");
  UpdateAllLifecyclePhases();
  unsigned after_count = GetStyleEngine().StyleForElementCount();
  EXPECT_EQ(4u, after_count - before_count);

  before_count = GetStyleEngine().StyleForElementCount();
  ApplyRuleSetInvalidation(shadow_root, "::slotted(*) { background: green}");
  UpdateAllLifecyclePhases();
  after_count = GetStyleEngine().StyleForElementCount();
  EXPECT_EQ(4u, after_count - before_count);
}

TEST_F(StyleEngineTest, RuleSetInvalidationHostContext) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<div class=match><div id=host></div></div>");
  Element* host = GetElementById("host");
  ASSERT_TRUE(host);

  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);

  shadow_root.SetInnerHTMLWithoutTrustedTypes(
      "<div></div><div class=a></div><div></div>");
  UpdateAllLifecyclePhases();

  unsigned before_count = GetStyleEngine().StyleForElementCount();
  ApplyRuleSetInvalidation(shadow_root,
                           ":host-context(.nomatch) .a { background: green}");
  UpdateAllLifecyclePhases();
  unsigned after_count = GetStyleEngine().StyleForElementCount();
  EXPECT_EQ(0u, after_count - before_count);

  before_count = after_count;
  ApplyRuleSetInvalidation(shadow_root,
                           ":host-context(.match) .a { background: green}");
  UpdateAllLifecyclePhases();
  after_count = GetStyleEngine().StyleForElementCount();
  EXPECT_EQ(1u, after_count - before_count);

  before_count = after_count;
  ApplyRuleSetInvalidation(shadow_root,
                           ":host-context(:hover) { background: green}");
  UpdateAllLifecyclePhases();
  after_count = GetStyleEngine().StyleForElementCount();
  EXPECT_EQ(1u, after_count - before_count);

  before_count = after_count;
  ApplyRuleSetInvalidation(shadow_root,
                           ":host-context(#host) { background: green}");
  UpdateAllLifecyclePhases();
  after_count = GetStyleEngine().StyleForElementCount();
  EXPECT_EQ(1u, after_count - before_count);
}

namespace {

void AppendStyleElement(ContainerNode& parent, const String& css_text) {
  auto* style = MakeGarbageCollected<HTMLStyleElement>(parent.GetDocument());
  style->SetInnerHTMLWithoutTrustedTypes(css_text);
  parent.AppendChild(style);
}

Color ComputedColor(const Element* element, const Longhand& property) {
  return element->GetComputedStyle()->VisitedDependentColor(property);
}

}  // namespace

TEST_F(StyleEngineTest, MultiRuleSetGroupInvalidation) {
  // 65 stylesheets exceed both `RuleSetGroup::kRulesetsRoom` (32) and the
  // inline capacity (2 groups = 64 RuleSets), guaranteeing matching rules
  // span 3 groups regardless of `HeapHashSet` iteration order and exercising
  // inline-to-heap `RuleSetGroup` moves.
  constexpr unsigned kRuleSetCount = 65;
  StringBuilder html;
  for (unsigned i = 0; i < kRuleSetCount; ++i) {
    html.Append("<div id='e");
    html.AppendNumber(i);
    html.Append("'></div>");
  }
  html.Append("<div id='untouched'></div>");
  SetBodyInnerHTML(html.ToString());
  UpdateAllLifecyclePhases();
  unsigned before_count = GetStyleEngine().StyleForElementCount();

  for (unsigned i = 0; i < kRuleSetCount; ++i) {
    AppendStyleElement(
        *GetDocument().body(),
        StrCat({"#e", String::Number(i), " { color: rgb(0, 128, 0); }"}));
  }
  UpdateAllLifecyclePhases();

  // 65 newly inserted <style> elements plus 65 matched #e* elements
  // (#untouched stays clean).
  EXPECT_EQ(2 * kRuleSetCount,
            GetStyleEngine().StyleForElementCount() - before_count);
  for (unsigned i = 0; i < kRuleSetCount; ++i) {
    EXPECT_EQ(Color::FromRGB(0, 128, 0),
              ComputedColor(GetDocument().getElementById(
                                AtomicString(StrCat({"e", String::Number(i)}))),
                            GetCSSPropertyColor()));
  }
  EXPECT_EQ(Color::kBlack,
            ComputedColor(GetElementById("untouched"), GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, ShadowTreeAndPseudoElementRuleSetInvalidation) {
  SetBodyInnerHTML(R"HTML(
    <div id="host"><span id="slotted" class="slotted"></span></div>
    <div id="pseudo"></div>
    <div id="untouched"></div>
  )HTML");
  Element* host = GetElementById("host");
  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes(
      "<slot></slot><div id='shadow_child' part='p'></div>"
      "<div id='shadow_untouched'></div>");
  UpdateAllLifecyclePhases();
  unsigned before_count = GetStyleEngine().StyleForElementCount();

  AppendStyleElement(*GetDocument().body(),
                     "#pseudo::before { content: 'x'; color: rgb(255, 0, 0); }"
                     "::part(p) { color: rgb(0, 128, 0); }");
  AppendStyleElement(shadow_root,
                     ":host { background-color: rgb(10, 20, 30); }"
                     "::slotted(.slotted) { color: rgb(0, 0, 255); }");
  UpdateAllLifecyclePhases();

  // 2 newly inserted <style> elements plus #host, #slotted, #shadow_child,
  // #pseudo, and #pseudo::before (#untouched, #shadow_untouched, and <slot>
  // stay clean).
  EXPECT_EQ(7u, GetStyleEngine().StyleForElementCount() - before_count);
  PseudoElement* before =
      GetElementById("pseudo")->GetPseudoElement(kPseudoIdBefore);
  ASSERT_TRUE(before);
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            ComputedColor(before, GetCSSPropertyColor()));
  EXPECT_EQ(
      Color::FromRGB(0, 128, 0),
      ComputedColor(shadow_root.getElementById(AtomicString("shadow_child")),
                    GetCSSPropertyColor()));
  EXPECT_EQ(Color::FromRGB(10, 20, 30),
            ComputedColor(host, GetCSSPropertyBackgroundColor()));
  EXPECT_EQ(Color::FromRGB(0, 0, 255),
            ComputedColor(GetElementById("slotted"), GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, MayHaveViewportDependentMediaQueries) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>div {}</style>
    <style id='sheet' media='(min-width: 200px)'>
      div {}
    </style>
  )HTML");
  UpdateAllLifecyclePhases();

  EXPECT_TRUE(GetStyleEngine().MayHaveViewportDependentMediaQueries());

  // The dependency is sticky for the lifetime of the StyleEngine: removing
  // the stylesheet that introduced it does not clear the flag.
  Element* style_element = GetElementById("sheet");
  GetDocument().body()->RemoveChild(style_element);
  UpdateAllLifecyclePhases();

  EXPECT_TRUE(GetStyleEngine().MayHaveViewportDependentMediaQueries());
}

TEST_F(StyleEngineTest,
       NonMatchingMediaMutationStaysStickyAfterUnrelatedRebuild) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style id="sheet" media="(min-width: 9000px)">div {}</style>
  )HTML");
  UpdateAllLifecyclePhases();

  EXPECT_TRUE(GetStyleEngine().MayHaveViewportDependentMediaQueries());

  // Mutating the non-matching stylesheet's media attribute to another
  // non-matching, but no longer viewport-dependent, query does not clear the
  // sticky dependency recorded on the StyleEngine.
  Element* style_element = GetElementById("sheet");
  style_element->setAttribute(html_names::kMediaAttr, AtomicString("print"));
  UpdateAllLifecyclePhases();

  EXPECT_TRUE(GetStyleEngine().MayHaveViewportDependentMediaQueries());

  // An unrelated change to the active style sheets forces a CSSGlobalRuleSet
  // rebuild. The sticky dependency must survive the rebuild rather than being
  // recomputed from the (now non-viewport-dependent) live style sheets.
  Element* unrelated_style =
      GetDocument().CreateElementForBinding(AtomicString("style"));
  unrelated_style->SetInnerHTMLWithoutTrustedTypes("span {}");
  GetDocument().body()->appendChild(unrelated_style);
  UpdateAllLifecyclePhases();

  EXPECT_TRUE(GetStyleEngine().MayHaveViewportDependentMediaQueries());
}

TEST_F(StyleEngineTest, NonMatchingMediaMutationAddsViewportDependency) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style id="sheet" media="print">div {}</style>
  )HTML");
  UpdateAllLifecyclePhases();

  EXPECT_FALSE(GetStyleEngine().MayHaveViewportDependentMediaQueries());

  Element* style_element = GetElementById("sheet");
  style_element->setAttribute(html_names::kMediaAttr,
                              AtomicString("(min-width: 9000px)"));
  UpdateAllLifecyclePhases();

  EXPECT_TRUE(GetStyleEngine().MayHaveViewportDependentMediaQueries());
}

TEST_F(StyleEngineTest, ShadowTreeNonMatchingMediaQuerySetsStickyDependency) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes("<div id=host></div>");
  Element* host = GetElementById("host");
  ASSERT_TRUE(host);

  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style id="sheet" media="print">div {}</style>
  )HTML");
  UpdateAllLifecyclePhases();

  EXPECT_FALSE(GetStyleEngine().MayHaveViewportDependentMediaQueries());

  // Mutating the shadow tree's stylesheet media attribute to a
  // viewport-dependent, still non-matching query sets the sticky flag on the
  // StyleEngine, even though the TreeScope's active RuleSets don't change
  // (the media query doesn't match either before or after).
  Element* style_element = shadow_root.getElementById(AtomicString("sheet"));
  ASSERT_TRUE(style_element);
  style_element->setAttribute(html_names::kMediaAttr,
                              AtomicString("(min-width: 9000px)"));
  UpdateAllLifecyclePhases();

  EXPECT_TRUE(GetStyleEngine().MayHaveViewportDependentMediaQueries());

  // The dependency stays sticky across an unrelated CSSGlobalRuleSet rebuild
  // and after the stylesheet that introduced it is removed.
  Element* unrelated_style =
      GetDocument().CreateElementForBinding(AtomicString("style"));
  unrelated_style->SetInnerHTMLWithoutTrustedTypes("span {}");
  GetDocument().body()->appendChild(unrelated_style);
  UpdateAllLifecyclePhases();

  EXPECT_TRUE(GetStyleEngine().MayHaveViewportDependentMediaQueries());

  style_element->remove();
  UpdateAllLifecyclePhases();

  EXPECT_TRUE(GetStyleEngine().MayHaveViewportDependentMediaQueries());
}

TEST_F(StyleEngineTest, StyleMediaAttributeStyleChange) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<style id='s1' media='(max-width: 1px)'>#t1 { color: green }</style>"
      "<div id='t1'>Green</div><div></div>");
  UpdateAllLifecyclePhases();

  Element* t1 = GetElementById("t1");
  ASSERT_TRUE(t1);
  ASSERT_TRUE(t1->GetComputedStyle());
  EXPECT_EQ(
      Color::FromRGB(0, 0, 0),
      t1->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  unsigned before_count = GetStyleEngine().StyleForElementCount();

  Element* s1 = GetElementById("s1");
  s1->setAttribute(blink::html_names::kMediaAttr,
                   AtomicString("(max-width: 2000px)"));
  UpdateAllLifecyclePhases();

  unsigned after_count = GetStyleEngine().StyleForElementCount();
  EXPECT_EQ(1u, after_count - before_count);

  ASSERT_TRUE(t1->GetComputedStyle());
  EXPECT_EQ(
      Color::FromRGB(0, 128, 0),
      t1->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, StyleMediaAttributeNoStyleChange) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<style id='s1' media='(max-width: 1000px)'>#t1 { color: green }</style>"
      "<div id='t1'>Green</div><div></div>");
  UpdateAllLifecyclePhases();

  Element* t1 = GetElementById("t1");
  ASSERT_TRUE(t1);
  ASSERT_TRUE(t1->GetComputedStyle());
  EXPECT_EQ(
      Color::FromRGB(0, 128, 0),
      t1->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  unsigned before_count = GetStyleEngine().StyleForElementCount();

  Element* s1 = GetElementById("s1");
  s1->setAttribute(blink::html_names::kMediaAttr,
                   AtomicString("(max-width: 2000px)"));
  UpdateAllLifecyclePhases();

  unsigned after_count = GetStyleEngine().StyleForElementCount();
  EXPECT_EQ(0u, after_count - before_count);

  ASSERT_TRUE(t1->GetComputedStyle());
  EXPECT_EQ(
      Color::FromRGB(0, 128, 0),
      t1->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, ModifyStyleRuleMatchedPropertiesCache) {
  // Test that the MatchedPropertiesCache is cleared when a StyleRule is
  // modified. The MatchedPropertiesCache caches results based on
  // CSSPropertyValueSet pointers. When a mutable CSSPropertyValueSet is
  // modified, the pointer doesn't change, yet the declarations do.

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<style id='s1'>#t1 { color: blue }</style>"
      "<div id='t1'>Green</div>");
  UpdateAllLifecyclePhases();

  Element* t1 = GetElementById("t1");
  ASSERT_TRUE(t1);
  ASSERT_TRUE(t1->GetComputedStyle());
  EXPECT_EQ(
      Color::FromRGB(0, 0, 255),
      t1->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  auto* sheet = To<CSSStyleSheet>(GetDocument().StyleSheets().item(0));
  ASSERT_TRUE(sheet);
  DummyExceptionStateForTesting exception_state;
  ASSERT_TRUE(sheet->cssRules(exception_state));
  CSSStyleRule* style_rule =
      To<CSSStyleRule>(sheet->cssRules(exception_state)->item(0));
  ASSERT_FALSE(exception_state.HadException());
  ASSERT_TRUE(style_rule);
  ASSERT_TRUE(style_rule->style());

  // Modify the CSSPropertyValueSet once to make it a mutable set. Subsequent
  // modifications will not change the CSSPropertyValueSet pointer and cache
  // hash value will be the same.
  style_rule->style()->setProperty(GetDocument().GetExecutionContext(), "color",
                                   "red", "", ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhases();

  ASSERT_TRUE(t1->GetComputedStyle());
  EXPECT_EQ(
      Color::FromRGB(255, 0, 0),
      t1->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  style_rule->style()->setProperty(GetDocument().GetExecutionContext(), "color",
                                   "green", "", ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhases();

  ASSERT_TRUE(t1->GetComputedStyle());
  EXPECT_EQ(
      Color::FromRGB(0, 128, 0),
      t1->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, VisitedExplicitInheritanceMatchedPropertiesCache) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      :visited { overflow: inherit }
    </style>
    <span id="span"><a href></a></span>
  )HTML");
  UpdateAllLifecyclePhases();

  Element* span = GetElementById("span");
  const ComputedStyle* style = span->GetComputedStyle();
  EXPECT_FALSE(style->ChildHasExplicitInheritance());

  style = span->firstElementChild()->GetComputedStyle();

  ComputedStyleBuilder builder(*style);
  EXPECT_TRUE(MatchedPropertiesCache::IsStyleCacheable(builder));

  span->SetInlineStyleProperty(CSSPropertyID::kColor, "blue");

  // Should not DCHECK on applying overflow:inherit on cached matched properties
  UpdateAllLifecyclePhases();
}

TEST_F(StyleEngineTest, ScheduleInvalidationAfterSubtreeRecalc) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style id='s1'>
      .t1 span { color: green }
      .t2 span { color: green }
    </style>
    <style id='s2'>div { background: lime }</style>
    <div id='t1'></div>
    <div id='t2'></div>
  )HTML");
  UpdateAllLifecyclePhases();

  Element* t1 = GetElementById("t1");
  Element* t2 = GetElementById("t2");
  ASSERT_TRUE(t1);
  ASSERT_TRUE(t2);

  UpdateAllLifecyclePhases();

  // PlatformColorsChanged() triggers SubtreeStyleChange on document(). If that
  // for some reason should change, this test will start failing and the
  // SubtreeStyleChange must be set another way.
  // Calling setNeedsStyleRecalc() explicitly with an arbitrary reason instead
  // requires us to CORE_EXPORT the reason strings.
  GetStyleEngine().PlatformColorsChanged();

  // Check that no invalidations sets are scheduled when the document node is
  // already SubtreeStyleChange.
  t2->setAttribute(blink::html_names::kClassAttr, AtomicString("t2"));
  EXPECT_FALSE(GetDocument().NeedsStyleRecalc());
  EXPECT_FALSE(GetDocument().ChildNeedsStyleRecalc());
  UpdateAllLifecyclePhases();  // Mark everything as clean.

  // Toggling the s2 style sheet should normally touch t1 and t2...
  auto* s2 = To<HTMLStyleElement>(GetElementById("s2"));
  ASSERT_TRUE(s2);
  s2->setDisabled(true);
  GetStyleEngine().UpdateActiveStyle();
  EXPECT_TRUE(GetDocument().documentElement()->ChildNeedsStyleRecalc());
  EXPECT_TRUE(t1->NeedsStyleRecalc());
  EXPECT_TRUE(t2->NeedsStyleRecalc());
  UpdateAllLifecyclePhases();  // Mark everything as clean.

  // ...but if the root is marked as kSubtreeRecalc, it should not visit them,
  // and thus not mark them for recalc.
  GetStyleEngine().PlatformColorsChanged();
  s2->setDisabled(false);
  GetStyleEngine().UpdateActiveStyle();
  EXPECT_FALSE(GetDocument().documentElement()->ChildNeedsStyleRecalc());
  EXPECT_FALSE(t1->NeedsStyleRecalc());
  EXPECT_FALSE(t2->NeedsStyleRecalc());
  UpdateAllLifecyclePhases();  // Mark everything as clean.

  // Toggling the s1 stylesheet shouldn't touch either, since it matches
  // nothing.
  auto* s1 = To<HTMLStyleElement>(GetElementById("s1"));
  ASSERT_TRUE(s1);
  s1->setDisabled(true);
  GetStyleEngine().UpdateActiveStyle();
  EXPECT_FALSE(GetDocument().documentElement()->ChildNeedsStyleRecalc());
  EXPECT_FALSE(t1->NeedsStyleRecalc());
  EXPECT_FALSE(t2->NeedsStyleRecalc());
  UpdateAllLifecyclePhases();  // Mark everything as clean.

  // And thus, kSubtreeRecalc on the root shouldn't make any difference.
  GetStyleEngine().PlatformColorsChanged();
  s1->setDisabled(false);
  GetStyleEngine().UpdateActiveStyle();
  EXPECT_FALSE(GetDocument().documentElement()->ChildNeedsStyleRecalc());
  EXPECT_FALSE(t1->NeedsStyleRecalc());
  EXPECT_FALSE(t2->NeedsStyleRecalc());
}

TEST_F(StyleEngineTest, FocusedInvalidationSetFeature) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .a :focus { color: green }
      .b :is(:focus, .other) { color: blue }
      .c :focus { color: red }
      .d ~ :focus { color: purple }
    </style>
    <div id=outer>
      <div><div><div><div></div></div></div></div>
      <div><div id=other class=other></div></div>
      <div id=parent>
        <div id=focusable tabindex=0></div>
        <div id=focusable2 tabindex=0></div>
      </div>
    </div>
    <div>
      <div id=sibling></div>
      <div id=sibling_focusable tabindex=0></div>
      <div></div>
    </div>
  )HTML");
  GetDocument().GetPage()->GetFocusController().SetActive(true);
  GetDocument().GetPage()->GetFocusController().SetFocused(true);
  UpdateAllLifecyclePhases();

  Element* outer = GetElementById("outer");
  Element* other = GetElementById("other");
  Element* focusable = GetElementById("focusable");
  Element* focusable2 = GetElementById("focusable2");
  Element* sibling = GetElementById("sibling");
  Element* sibling_focusable = GetElementById("sibling_focusable");
  ASSERT_TRUE(outer && other && focusable && focusable2 && sibling &&
              sibling_focusable);

  auto color_of = [](Element* element) {
    return element->ComputedStyleRef().VisitedDependentColor(
        GetCSSPropertyColor());
  };

  focusable->Focus();
  UpdateAllLifecyclePhases();
  ASSERT_TRUE(focusable->IsFocused());

  // Adding .a to #outer only needs to recalculate the focused descendant, not
  // the whole subtree.
  unsigned start_count = GetStyleEngine().StyleForElementCount();
  outer->classList().Add(AtomicString("a"));
  UpdateAllLifecyclePhases();
  EXPECT_EQ(1u, GetStyleEngine().StyleForElementCount() - start_count);
  EXPECT_EQ(Color::FromRGB(0, 128, 0), color_of(focusable));

  start_count = GetStyleEngine().StyleForElementCount();
  outer->classList().Remove(AtomicString("a"));
  UpdateAllLifecyclePhases();
  EXPECT_EQ(1u, GetStyleEngine().StyleForElementCount() - start_count);
  EXPECT_EQ(Color::FromRGB(0, 0, 0), color_of(focusable));

  // Moving focus to a descendant which was not recalculated when .a was added
  // still applies the rule, since focus changes always recalculate the
  // elements losing and gaining focus.
  outer->classList().Add(AtomicString("a"));
  UpdateAllLifecyclePhases();
  focusable2->Focus();
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 0, 0), color_of(focusable));
  EXPECT_EQ(Color::FromRGB(0, 128, 0), color_of(focusable2));

  // :is(:focus, .other) combines the feature with the class feature.
  start_count = GetStyleEngine().StyleForElementCount();
  outer->classList().Add(AtomicString("b"));
  UpdateAllLifecyclePhases();
  EXPECT_EQ(2u, GetStyleEngine().StyleForElementCount() - start_count);
  EXPECT_EQ(Color::FromRGB(0, 0, 255), color_of(focusable2));
  EXPECT_EQ(Color::FromRGB(0, 0, 255), color_of(other));

  // Sibling invalidation: adding .d to #sibling only recalculates the focused
  // following sibling.
  sibling_focusable->Focus();
  UpdateAllLifecyclePhases();
  start_count = GetStyleEngine().StyleForElementCount();
  sibling->classList().Add(AtomicString("d"));
  UpdateAllLifecyclePhases();
  EXPECT_EQ(1u, GetStyleEngine().StyleForElementCount() - start_count);
  EXPECT_EQ(Color::FromRGB(128, 0, 128), color_of(sibling_focusable));

  // Without a focused descendant, nothing needs to be recalculated.
  sibling_focusable->blur();
  UpdateAllLifecyclePhases();
  start_count = GetStyleEngine().StyleForElementCount();
  outer->classList().Add(AtomicString("c"));
  UpdateAllLifecyclePhases();
  EXPECT_EQ(0u, GetStyleEngine().StyleForElementCount() - start_count);
}

TEST_F(StyleEngineTest, FocusedInvalidationSetFeatureDisabled) {
  ScopedInvalidationSetFocusFeatureForTest disabled(false);
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .a :focus { color: green }
    </style>
    <div id=outer>
      <div><div><div><div></div></div></div></div>
      <div id=focusable tabindex=0></div>
    </div>
  )HTML");
  GetDocument().GetPage()->GetFocusController().SetActive(true);
  GetDocument().GetPage()->GetFocusController().SetFocused(true);
  UpdateAllLifecyclePhases();

  Element* outer = GetElementById("outer");
  Element* focusable = GetElementById("focusable");
  ASSERT_TRUE(outer && focusable);
  focusable->Focus();
  UpdateAllLifecyclePhases();

  // Without the feature, .a :focus makes the whole subtree of #outer invalid.
  unsigned start_count = GetStyleEngine().StyleForElementCount();
  outer->classList().Add(AtomicString("a"));
  UpdateAllLifecyclePhases();
  EXPECT_EQ(6u, GetStyleEngine().StyleForElementCount() - start_count);
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            focusable->ComputedStyleRef().VisitedDependentColor(
                GetCSSPropertyColor()));
}

// The "is focused" feature is matched outside of InvalidationSet::
// InvalidatesElement(), so this covers each path StyleInvalidator takes to an
// element: descendants, shadow trees for tree-boundary-crossing sets, slotted
// elements, shadow hosts which match :focus, and matched siblings and their
// descendants. Each rule sets a different non-inherited property, so the
// checks are independent of the cascade and of inheritance.
TEST_F(StyleEngineTest, FocusedInvalidationSetFeatureShadowDom) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .a :focus { background-color: green }
      .d ~ .e :focus { border-right-color: purple }
    </style>
    <div id=outer>
      <div><div><div></div></div></div>
      <div id=host>
        <div id=slotted tabindex=0></div>
      </div>
    </div>
    <div>
      <div id=sibling></div>
      <div class=e>
        <div><div></div></div>
        <div id=sibling_focusable tabindex=0></div>
      </div>
    </div>
  )HTML");
  Element* host = GetDocument().getElementById(AtomicString("host"));
  ASSERT_TRUE(host);
  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      :host(.b) :focus { border-top-color: red }
      .c :focus { border-bottom-color: blue }
      .s ::slotted(:focus) { border-left-color: yellow }
    </style>
    <div id=wrapper>
      <div><div><div></div></div></div>
      <slot></slot>
      <div id=inner tabindex=0></div>
    </div>
  )HTML");
  GetDocument().GetPage()->GetFocusController().SetActive(true);
  GetDocument().GetPage()->GetFocusController().SetFocused(true);
  UpdateAllLifecyclePhases();

  Element* outer = GetDocument().getElementById(AtomicString("outer"));
  Element* slotted = GetDocument().getElementById(AtomicString("slotted"));
  Element* sibling = GetDocument().getElementById(AtomicString("sibling"));
  Element* sibling_focusable =
      GetDocument().getElementById(AtomicString("sibling_focusable"));
  Element* wrapper = shadow_root.getElementById(AtomicString("wrapper"));
  Element* inner = shadow_root.getElementById(AtomicString("inner"));
  ASSERT_TRUE(outer && slotted && sibling && sibling_focusable && wrapper &&
              inner);

  auto color_of = [](Element* element, const Longhand& property) {
    return element->ComputedStyleRef().VisitedDependentColor(property);
  };
  const Color black = Color::FromRGB(0, 0, 0);

  inner->Focus();
  UpdateAllLifecyclePhases();
  ASSERT_TRUE(inner->IsFocused());
  // The author shadow host matches :focus along with the focused element.
  ASSERT_TRUE(host->IsFocused());

  // .a :focus can only match the host from the document scope, since #inner is
  // in the shadow tree.
  unsigned start_count = GetStyleEngine().StyleForElementCount();
  outer->classList().Add(AtomicString("a"));
  UpdateAllLifecyclePhases();
  EXPECT_EQ(1u, GetStyleEngine().StyleForElementCount() - start_count);
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            color_of(host, GetCSSPropertyBackgroundColor()));
  EXPECT_EQ(Color::kTransparent,
            color_of(inner, GetCSSPropertyBackgroundColor()));

  // :host(.b) :focus crosses the tree boundary and reaches #inner.
  start_count = GetStyleEngine().StyleForElementCount();
  host->classList().Add(AtomicString("b"));
  UpdateAllLifecyclePhases();
  EXPECT_EQ(1u, GetStyleEngine().StyleForElementCount() - start_count);
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            color_of(inner, GetCSSPropertyBorderTopColor()));

  // .c :focus in the shadow tree.
  start_count = GetStyleEngine().StyleForElementCount();
  wrapper->classList().Add(AtomicString("c"));
  UpdateAllLifecyclePhases();
  EXPECT_EQ(1u, GetStyleEngine().StyleForElementCount() - start_count);
  EXPECT_EQ(Color::FromRGB(0, 0, 255),
            color_of(inner, GetCSSPropertyBorderBottomColor()));

  // .s ::slotted(:focus) reaches the focused slotted element through the slot.
  slotted->Focus();
  UpdateAllLifecyclePhases();
  ASSERT_TRUE(slotted->IsFocused());
  EXPECT_EQ(black, color_of(slotted, GetCSSPropertyBorderLeftColor()));
  start_count = GetStyleEngine().StyleForElementCount();
  wrapper->classList().Add(AtomicString("s"));
  UpdateAllLifecyclePhases();
  EXPECT_EQ(1u, GetStyleEngine().StyleForElementCount() - start_count);
  EXPECT_EQ(Color::FromRGB(255, 255, 0),
            color_of(slotted, GetCSSPropertyBorderLeftColor()));

  // .d ~ .e :focus: the focused descendant of the matched sibling.
  sibling_focusable->Focus();
  UpdateAllLifecyclePhases();
  ASSERT_TRUE(sibling_focusable->IsFocused());
  EXPECT_EQ(black,
            color_of(sibling_focusable, GetCSSPropertyBorderRightColor()));
  start_count = GetStyleEngine().StyleForElementCount();
  sibling->classList().Add(AtomicString("d"));
  UpdateAllLifecyclePhases();
  EXPECT_EQ(1u, GetStyleEngine().StyleForElementCount() - start_count);
  EXPECT_EQ(Color::FromRGB(128, 0, 128),
            color_of(sibling_focusable, GetCSSPropertyBorderRightColor()));
}

TEST_F(StyleEngineTest, EmptyHttpEquivDefaultStyle) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<style>div { color:pink }</style><div id=container></div>");
  UpdateAllLifecyclePhases();

  EXPECT_FALSE(GetStyleEngine().NeedsActiveStyleUpdate());

  Element* container = GetElementById("container");
  ASSERT_TRUE(container);
  container->SetInnerHTMLWithoutTrustedTypes(
      "<meta http-equiv='default-style' content=''>");
  EXPECT_FALSE(GetStyleEngine().NeedsActiveStyleUpdate());

  container->SetInnerHTMLWithoutTrustedTypes(
      "<meta http-equiv='default-style' content='preferred'>");
  EXPECT_TRUE(GetStyleEngine().NeedsActiveStyleUpdate());
}

TEST_F(StyleEngineTest, StyleSheetsForStyleSheetList_Document) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<style>span { color: green }</style>");
  EXPECT_TRUE(GetStyleEngine().NeedsActiveStyleUpdate());

  const auto& sheet_list =
      GetStyleEngine().StyleSheetsForStyleSheetList(GetDocument());
  EXPECT_EQ(1u, sheet_list.size());
  EXPECT_TRUE(GetStyleEngine().NeedsActiveStyleUpdate());

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<style>span { color: green }</style><style>div { color: pink }</style>");
  EXPECT_TRUE(GetStyleEngine().NeedsActiveStyleUpdate());

  const auto& second_sheet_list =
      GetStyleEngine().StyleSheetsForStyleSheetList(GetDocument());
  EXPECT_EQ(2u, second_sheet_list.size());
  EXPECT_TRUE(GetStyleEngine().NeedsActiveStyleUpdate());
}

TEST_F(StyleEngineTest, StyleSheetsForStyleSheetList_ShadowRoot) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<div id='host'></div>");
  Element* host = GetElementById("host");
  ASSERT_TRUE(host);

  UpdateAllLifecyclePhases();
  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);

  shadow_root.SetInnerHTMLWithoutTrustedTypes(
      "<style>span { color: green }</style>");
  EXPECT_TRUE(GetStyleEngine().NeedsActiveStyleUpdate());

  const auto& sheet_list =
      GetStyleEngine().StyleSheetsForStyleSheetList(shadow_root);
  EXPECT_EQ(1u, sheet_list.size());
  EXPECT_TRUE(GetStyleEngine().NeedsActiveStyleUpdate());

  shadow_root.SetInnerHTMLWithoutTrustedTypes(
      "<style>span { color: green }</style><style>div { color: pink }</style>");
  EXPECT_TRUE(GetStyleEngine().NeedsActiveStyleUpdate());

  const auto& second_sheet_list =
      GetStyleEngine().StyleSheetsForStyleSheetList(shadow_root);
  EXPECT_EQ(2u, second_sheet_list.size());
  EXPECT_TRUE(GetStyleEngine().NeedsActiveStyleUpdate());
}

TEST_F(StyleEngineTest, MediaQueryAffectingValueChanged_StyleElementNoMedia) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<style>div{color:pink}</style>");
  UpdateAllLifecyclePhases();
  GetStyleEngine().MediaQueryAffectingValueChanged(MediaValueChange::kOther);
  EXPECT_FALSE(GetStyleEngine().NeedsActiveStyleUpdate());
}

TEST_F(StyleEngineTest,
       MediaQueryAffectingValueChanged_StyleElementMediaNoValue) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<style media>div{color:pink}</style>");
  UpdateAllLifecyclePhases();
  GetStyleEngine().MediaQueryAffectingValueChanged(MediaValueChange::kOther);
  EXPECT_FALSE(GetStyleEngine().NeedsActiveStyleUpdate());
}

TEST_F(StyleEngineTest,
       MediaQueryAffectingValueChanged_StyleElementMediaEmpty) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<style media=''>div{color:pink}</style>");
  UpdateAllLifecyclePhases();
  GetStyleEngine().MediaQueryAffectingValueChanged(MediaValueChange::kOther);
  EXPECT_FALSE(GetStyleEngine().NeedsActiveStyleUpdate());
}

// TODO(futhark@chromium.org): The test cases below where all queries are either
// "all" or "not all", we could have detected those and not trigger an active
// stylesheet update for those cases.

TEST_F(StyleEngineTest,
       MediaQueryAffectingValueChanged_StyleElementMediaNoValid) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<style media=',,'>div{color:pink}</style>");
  UpdateAllLifecyclePhases();
  GetStyleEngine().MediaQueryAffectingValueChanged(MediaValueChange::kOther);
  EXPECT_TRUE(GetStyleEngine().NeedsActiveStyleUpdate());
}

TEST_F(StyleEngineTest, MediaQueryAffectingValueChanged_StyleElementMediaAll) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<style media='all'>div{color:pink}</style>");
  UpdateAllLifecyclePhases();
  GetStyleEngine().MediaQueryAffectingValueChanged(MediaValueChange::kOther);
  EXPECT_TRUE(GetStyleEngine().NeedsActiveStyleUpdate());
}

TEST_F(StyleEngineTest,
       MediaQueryAffectingValueChanged_StyleElementMediaNotAll) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<style media='not all'>div{color:pink}</style>");
  UpdateAllLifecyclePhases();
  GetStyleEngine().MediaQueryAffectingValueChanged(MediaValueChange::kOther);
  EXPECT_TRUE(GetStyleEngine().NeedsActiveStyleUpdate());
}

TEST_F(StyleEngineTest, MediaQueryAffectingValueChanged_StyleElementMediaType) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<style media='print'>div{color:pink}</style>");
  UpdateAllLifecyclePhases();
  GetStyleEngine().MediaQueryAffectingValueChanged(MediaValueChange::kOther);
  EXPECT_TRUE(GetStyleEngine().NeedsActiveStyleUpdate());
}

TEST_F(StyleEngineTest, EmptyPseudo_RemoveLast) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .empty:empty + span { color: purple }
    </style>
    <div id=t1 class=empty>Text</div>
    <span></span>
    <div id=t2 class=empty><span></span></div>
    <span></span>
  )HTML");

  UpdateAllLifecyclePhases();

  Element* t1 = GetElementById("t1");
  t1->firstChild()->remove();
  EXPECT_TRUE(t1->NeedsStyleInvalidation());

  Element* t2 = GetElementById("t2");
  t2->firstChild()->remove();
  EXPECT_TRUE(t2->NeedsStyleInvalidation());
}

TEST_F(StyleEngineTest, EmptyPseudo_RemoveNotLast) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .empty:empty + span { color: purple }
    </style>
    <div id=t1 class=empty>Text<span></span></div>
    <span></span>
    <div id=t2 class=empty><span></span><span></span></div>
    <span></span>
  )HTML");

  UpdateAllLifecyclePhases();

  Element* t1 = GetElementById("t1");
  t1->firstChild()->remove();
  EXPECT_FALSE(t1->NeedsStyleInvalidation());

  Element* t2 = GetElementById("t2");
  t2->firstChild()->remove();
  EXPECT_FALSE(t2->NeedsStyleInvalidation());
}

TEST_F(StyleEngineTest, EmptyPseudo_InsertFirst) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .empty:empty + span { color: purple }
    </style>
    <div id=t1 class=empty></div>
    <span></span>
    <div id=t2 class=empty></div>
    <span></span>
  )HTML");

  UpdateAllLifecyclePhases();

  Element* t1 = GetElementById("t1");
  t1->appendChild(Text::Create(GetDocument(), "Text"));
  EXPECT_TRUE(t1->NeedsStyleInvalidation());

  Element* t2 = GetElementById("t2");
  t2->appendChild(MakeGarbageCollected<HTMLSpanElement>(GetDocument()));
  EXPECT_TRUE(t2->NeedsStyleInvalidation());
}

TEST_F(StyleEngineTest, EmptyPseudo_InsertNotFirst) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .empty:empty + span { color: purple }
    </style>
    <div id=t1 class=empty>Text</div>
    <span></span>
    <div id=t2 class=empty><span></span></div>
    <span></span>
  )HTML");

  UpdateAllLifecyclePhases();

  Element* t1 = GetElementById("t1");
  t1->appendChild(Text::Create(GetDocument(), "Text"));
  EXPECT_FALSE(t1->NeedsStyleInvalidation());

  Element* t2 = GetElementById("t2");
  t2->appendChild(MakeGarbageCollected<HTMLSpanElement>(GetDocument()));
  EXPECT_FALSE(t2->NeedsStyleInvalidation());
}

TEST_F(StyleEngineTest, EmptyPseudo_ModifyTextData_SingleNode) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .empty:empty + span { color: purple }
    </style>
    <div id=t1 class=empty>Text</div>
    <span></span>
    <div id=t2 class=empty></div>
    <span></span>
    <div id=t3 class=empty>Text</div>
    <span></span>
  )HTML");

  Element* t1 = GetElementById("t1");
  Element* t2 = GetElementById("t2");
  Element* t3 = GetElementById("t3");

  t2->appendChild(Text::Create(GetDocument(), ""));

  UpdateAllLifecyclePhases();

  To<Text>(t1->firstChild())->setData("");
  EXPECT_TRUE(t1->NeedsStyleInvalidation());

  To<Text>(t2->firstChild())->setData("Text");
  EXPECT_TRUE(t2->NeedsStyleInvalidation());

  // This is not optimal. We do not detect that we change text to/from
  // non-empty string.
  To<Text>(t3->firstChild())->setData("NewText");
  EXPECT_TRUE(t3->NeedsStyleInvalidation());
}

TEST_F(StyleEngineTest, EmptyPseudo_ModifyTextData_HasSiblings) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .empty:empty + span { color: purple }
    </style>
    <div id=t1 class=empty>Text<span></span></div>
    <span></span>
    <div id=t2 class=empty><span></span></div>
    <span></span>
    <div id=t3 class=empty>Text<span></span></div>
    <span></span>
  )HTML");

  Element* t1 = GetElementById("t1");
  Element* t2 = GetElementById("t2");
  Element* t3 = GetElementById("t3");

  t2->appendChild(Text::Create(GetDocument(), ""));

  UpdateAllLifecyclePhases();

  To<Text>(t1->firstChild())->setData("");
  EXPECT_FALSE(t1->NeedsStyleInvalidation());

  To<Text>(t2->lastChild())->setData("Text");
  EXPECT_FALSE(t2->NeedsStyleInvalidation());

  To<Text>(t3->firstChild())->setData("NewText");
  EXPECT_FALSE(t3->NeedsStyleInvalidation());
}

TEST_F(StyleEngineTest, MediaQueriesChangeDefaultFontSize) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body { color: red }
      @media (max-width: 40em) {
        body { color: green }
      }
    </style>
    <body></body>
  )HTML");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetSettings()->SetDefaultFontSize(40);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, MediaQueriesChangeColorScheme) {
  ColorSchemeHelper color_scheme_helper(GetDocument());
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kLight);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body { color: red }
      @media (prefers-color-scheme: dark) {
        body { color: green }
      }
    </style>
    <body></body>
  )HTML");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kDark);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, MediaQueriesChangeColorSchemeForcedDarkMode) {
  GetDocument().GetSettings()->SetForceDarkModeEnabled(true);
  ColorSchemeHelper color_scheme_helper(GetDocument());
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kDark);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @media (prefers-color-scheme: dark) {
        body { color: green }
      }
      @media (prefers-color-scheme: light) {
        body { color: red }
      }
    </style>
    <body></body>
  )HTML");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, MediaQueriesChangePrefersContrast) {
  ScopedForcedColorsForTest forced_scoped_feature(true);

  ColorSchemeHelper color_scheme_helper(GetDocument());
  color_scheme_helper.SetPreferredContrast(
      mojom::blink::PreferredContrast::kNoPreference);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body { color: red; forced-color-adjust: none; }
      @media (prefers-contrast: no-preference) {
        body { color: green }
      }
      @media (prefers-contrast) {
        body { color: blue }
      }
    </style>
    <body></body>
  )HTML");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  color_scheme_helper.SetPreferredContrast(
      mojom::blink::PreferredContrast::kMore);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 0, 255),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  color_scheme_helper.SetPreferredContrast(
      mojom::blink::PreferredContrast::kLess);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 0, 255),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  color_scheme_helper.SetPreferredContrast(
      mojom::blink::PreferredContrast::kCustom);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 0, 255),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, MediaQueriesChangeSpecificPrefersContrast) {
  ScopedForcedColorsForTest forced_scoped_feature(true);

  ColorSchemeHelper color_scheme_helper(GetDocument());
  color_scheme_helper.SetPreferredContrast(
      mojom::blink::PreferredContrast::kNoPreference);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body { color: red; forced-color-adjust: none; }
      @media (prefers-contrast: more) {
        body { color: blue }
      }
      @media (prefers-contrast: less) {
        body { color: orange }
      }
      @media (prefers-contrast: custom) {
        body { color: yellow }
      }
    </style>
    <body></body>
  )HTML");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  color_scheme_helper.SetPreferredContrast(
      mojom::blink::PreferredContrast::kMore);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 0, 255),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  color_scheme_helper.SetPreferredContrast(
      mojom::blink::PreferredContrast::kLess);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 165, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  color_scheme_helper.SetPreferredContrast(
      mojom::blink::PreferredContrast::kCustom);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 255, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, MediaQueriesChangePrefersContrastOverride) {
  ScopedForcedColorsForTest forced_scoped_feature(true);

  ColorSchemeHelper color_scheme_helper(GetDocument());
  color_scheme_helper.SetPreferredContrast(
      mojom::blink::PreferredContrast::kNoPreference);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body { color: red; forced-color-adjust: none; }
      @media (prefers-contrast: more) {
        body { color: blue }
      }
      @media (prefers-contrast: less) {
        body { color: orange }
      }
      @media (prefers-contrast: custom) {
        body { color: yellow }
      }
    </style>
    <body></body>
  )HTML");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetMediaFeatureOverride(
      media_feature_names::kPrefersContrastMediaFeature, "more");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 0, 255),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetMediaFeatureOverride(
      media_feature_names::kPrefersContrastMediaFeature, "no-preference");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetMediaFeatureOverride(
      media_feature_names::kPrefersContrastMediaFeature, "less");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 165, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetMediaFeatureOverride(
      media_feature_names::kPrefersContrastMediaFeature, "custom");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 255, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->ClearMediaFeatureOverrides();

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersContrastMediaFeature, "more");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 0, 255),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersContrastMediaFeature, "no-preference");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersContrastMediaFeature, "less");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 165, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->ClearPreferenceOverrides();

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersContrastMediaFeature, "less");

  UpdateAllLifecyclePhases();

  // Invalid value resets override
  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersContrastMediaFeature, "invalid");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersContrastMediaFeature, "less");

  UpdateAllLifecyclePhases();

  // Empty value resets override
  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersContrastMediaFeature, "");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, MediaQueriesChangePrefersReducedMotion) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body { color: red }
      @media (prefers-reduced-motion: reduce) {
        body { color: green }
      }
    </style>
    <body></body>
  )HTML");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetSettings()->SetPrefersReducedMotion(true);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, MediaQueriesChangePrefersReducedTransparency) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body { color: red }
      @media (prefers-reduced-transparency: reduce) {
        body { color: green }
      }
    </style>
    <body></body>
  )HTML");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetSettings()->SetPrefersReducedTransparency(true);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, MediaQueriesChangePrefersBoldText) {
  ScopedPrefersBoldTextForTest scoped_feature(true);

  EXPECT_FALSE(IsUseCounted(WebFeature::kPrefersBoldTextMediaFeature));

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body { color: red }
      @media (prefers-bold-text: bold) {
        body { color: green }
      }
    </style>
    <body></body>
  )HTML");

  UpdateAllLifecyclePhases();
  EXPECT_TRUE(IsUseCounted(WebFeature::kPrefersBoldTextMediaFeature));
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetSettings()->SetPrefersBoldText(true);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetSettings()->SetPrefersBoldText(false);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, MediaQueriesPrefersBoldTextDisabled) {
  ScopedPrefersBoldTextForTest scoped_feature(false);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body { color: red }
      @media (prefers-bold-text) {
        body { border-top-color: yellow }
      }
      @media (prefers-bold-text: bold) {
        body { color: green }
      }
      @media (prefers-bold-text: no-preference) {
        body { background-color: blue }
      }
    </style>
    <body></body>
  )HTML");

  UpdateAllLifecyclePhases();
  EXPECT_FALSE(IsUseCounted(WebFeature::kPrefersBoldTextMediaFeature));
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));
  EXPECT_EQ(Color::kTransparent,
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyBackgroundColor()));
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyBorderTopColor()));

  GetDocument().GetSettings()->SetPrefersBoldText(true);
  GetDocument().GetPage()->SetMediaFeatureOverride(
      media_feature_names::kPrefersBoldTextMediaFeature, "bold");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(IsUseCounted(WebFeature::kPrefersBoldTextMediaFeature));
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));
  EXPECT_EQ(Color::kTransparent,
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyBackgroundColor()));
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyBorderTopColor()));
}

TEST_F(StyleEngineTest, MediaFeatureOverridePrefersBoldText) {
  ScopedPrefersBoldTextForTest scoped_feature(true);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body { color: red }
      @media (prefers-bold-text: bold) {
        body { color: green }
      }
    </style>
    <body></body>
  )HTML");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  // DevTools override takes precedence over setting=false.
  GetDocument().GetPage()->SetMediaFeatureOverride(
      media_feature_names::kPrefersBoldTextMediaFeature, "bold");
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  // DevTools override takes precedence over setting=true.
  GetDocument().GetSettings()->SetPrefersBoldText(true);
  GetDocument().GetPage()->SetMediaFeatureOverride(
      media_feature_names::kPrefersBoldTextMediaFeature, "no-preference");
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  // Clearing DevTools override restores setting=true.
  GetDocument().GetPage()->ClearMediaFeatureOverrides();
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  // Empty override clears override and restores setting.
  GetDocument().GetPage()->SetMediaFeatureOverride(
      media_feature_names::kPrefersBoldTextMediaFeature, "no-preference");
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetMediaFeatureOverride(
      media_feature_names::kPrefersBoldTextMediaFeature, "");
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  // Invalid override clears override and restores setting.
  GetDocument().GetPage()->SetMediaFeatureOverride(
      media_feature_names::kPrefersBoldTextMediaFeature, "no-preference");
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetMediaFeatureOverride(
      media_feature_names::kPrefersBoldTextMediaFeature, "invalid");
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, MediaQueriesChangePrefersReducedDataOn) {
  GetNetworkStateNotifier().SetSaveDataEnabled(true);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body { color: red }
      @media (prefers-reduced-data: reduce) {
        body { color: green }
      }
    </style>
    <body></body>
  )HTML");

  UpdateAllLifecyclePhases();

  EXPECT_TRUE(GetNetworkStateNotifier().SaveDataEnabled());
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, MediaQueriesChangePrefersReducedDataOff) {
  GetNetworkStateNotifier().SetSaveDataEnabled(false);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body { color: red }
      @media (prefers-reduced-data: reduce) {
        body { color: green }
      }
    </style>
    <body></body>
  )HTML");

  UpdateAllLifecyclePhases();

  EXPECT_FALSE(GetNetworkStateNotifier().SaveDataEnabled());
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, MediaQueriesChangeForcedColors) {
  ScopedForcedColorsForTest scoped_feature(true);
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body {
        forced-color-adjust: none;
      }
      @media (forced-colors: none) {
        body { color: red }
      }
      @media (forced-colors: active) {
        body { color: green }
      }
    </style>
    <body></body>
  )HTML");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  ColorSchemeHelper color_scheme_helper(GetDocument());
  color_scheme_helper.SetInForcedColors(GetDocument(),
                                        /*in_forced_colors=*/true);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, MediaQueriesChangeForcedColorsAndPreferredColorScheme) {
  ScopedForcedColorsForTest scoped_feature(true);
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body {
        forced-color-adjust: none;
      }
      @media (forced-colors: none) and (prefers-color-scheme: light) {
        body { color: red }
      }
      @media (forced-colors: none) and (prefers-color-scheme: dark) {
        body { color: green }
      }
      @media (forced-colors: active) and (prefers-color-scheme: dark) {
        body { color: orange }
      }
      @media (forced-colors: active) and (prefers-color-scheme: light) {
        body { color: blue }
      }
    </style>
    <body></body>
  )HTML");

  // InForcedColors = false, PreferredColorScheme = kLight
  ColorSchemeHelper color_scheme_helper(GetDocument());
  color_scheme_helper.SetInForcedColors(GetDocument(),
                                        /*in_forced_colors=*/false);
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kLight);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  // ForcedColors = kNone, PreferredColorScheme = kDark
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kDark);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  // InForcedColors = true, PreferredColorScheme = kDark
  color_scheme_helper.SetInForcedColors(GetDocument(),
                                        /*in_forced_colors=*/true);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 165, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  // InForcedColors = true, PreferredColorScheme = kLight
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kLight);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 0, 255),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, MediaQueriesForcedColorsOverride) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body {
        forced-color-adjust: none;
      }
      @media (forced-colors: none) {
        body { color: red }
      }
      @media (forced-colors: active) {
        body { color: green }
      }
    </style>
    <body></body>
  )HTML");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  ColorSchemeHelper color_scheme_helper(GetDocument());
  GetDocument().GetPage()->SetMediaFeatureOverride(
      media_feature_names::kForcedColorsMediaFeature, "active");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetMediaFeatureOverride(
      media_feature_names::kForcedColorsMediaFeature, "none");
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->ClearMediaFeatureOverrides();
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, MediaQueriesColorSchemeOverride) {
  ColorSchemeHelper color_scheme_helper(GetDocument());
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kLight);
  EXPECT_EQ(mojom::blink::PreferredColorScheme::kLight,
            GetDocument().GetSettings()->GetPreferredColorScheme());

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body { color: red }
      @media (prefers-color-scheme: dark) {
        body { color: green }
      }
    </style>
    <body></body>
  )HTML");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetMediaFeatureOverride(
      media_feature_names::kPrefersColorSchemeMediaFeature, "dark");
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->ClearMediaFeatureOverrides();
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersColorSchemeMediaFeature, "dark");
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->ClearPreferenceOverrides();
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersColorSchemeMediaFeature, "dark");
  UpdateAllLifecyclePhases();

  // Invalid value resets override
  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersColorSchemeMediaFeature, "invalid");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersColorSchemeMediaFeature, "dark");

  UpdateAllLifecyclePhases();

  // Empty value resets override
  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersColorSchemeMediaFeature, "");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, MediaQueriesReducedTransparencyOverride) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body { color: red }
      @media (prefers-reduced-transparency: reduce) {
        body { color: green }
      }
    </style>
    <body></body>
  )HTML");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetMediaFeatureOverride(
      media_feature_names::kPrefersReducedTransparencyMediaFeature, "reduce");
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->ClearMediaFeatureOverrides();
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersReducedTransparencyMediaFeature, "reduce");
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->ClearPreferenceOverrides();
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetMediaFeatureOverride(
      media_feature_names::kPrefersReducedTransparencyMediaFeature, "reduce");

  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersReducedTransparencyMediaFeature,
      "no-preference");
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->ClearMediaFeatureOverrides();
  GetDocument().GetPage()->ClearPreferenceOverrides();
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersReducedTransparencyMediaFeature, "reduce");
  UpdateAllLifecyclePhases();

  // Invalid value resets override
  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersReducedTransparencyMediaFeature, "invalid");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersReducedTransparencyMediaFeature, "reduce");

  UpdateAllLifecyclePhases();

  // Empty value resets override
  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersReducedTransparencyMediaFeature, "");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, MediaQueriesReducedDataOverride) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body { color: red }
      @media (prefers-reduced-data: reduce) {
        body { color: green }
      }
    </style>
    <body></body>
  )HTML");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetMediaFeatureOverride(
      media_feature_names::kPrefersReducedDataMediaFeature, "reduce");
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->ClearMediaFeatureOverrides();
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersReducedDataMediaFeature, "reduce");
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->ClearPreferenceOverrides();
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetMediaFeatureOverride(
      media_feature_names::kPrefersReducedDataMediaFeature, "reduce");

  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersReducedDataMediaFeature, "no-preference");
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->ClearMediaFeatureOverrides();
  GetDocument().GetPage()->ClearPreferenceOverrides();
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersReducedDataMediaFeature, "reduce");
  UpdateAllLifecyclePhases();

  // Invalid value resets override
  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersReducedDataMediaFeature, "invalid");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersReducedDataMediaFeature, "reduce");

  UpdateAllLifecyclePhases();

  // Empty value resets override
  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersReducedDataMediaFeature, "");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, PreferredColorSchemeMetric) {
  ColorSchemeHelper color_scheme_helper(GetDocument());
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kLight);
  EXPECT_FALSE(IsUseCounted(WebFeature::kPreferredColorSchemeDark));
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kDark);
  EXPECT_TRUE(IsUseCounted(WebFeature::kPreferredColorSchemeDark));
}

// The preferred color scheme setting used to differ from the preferred color
// scheme when forced dark mode was enabled. Test that it is no longer the case.
TEST_F(StyleEngineTest, PreferredColorSchemeSettingMetric) {
  ColorSchemeHelper color_scheme_helper(GetDocument());
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kLight);
  GetDocument().GetSettings()->SetForceDarkModeEnabled(false);
  EXPECT_FALSE(IsUseCounted(WebFeature::kPreferredColorSchemeDark));
  EXPECT_FALSE(IsUseCounted(WebFeature::kPreferredColorSchemeDarkSetting));

  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kDark);
  // Clear the UseCounters before they are updated by the
  // |SetForceDarkModeEnabled| call, below.
  ClearUseCounter(WebFeature::kPreferredColorSchemeDark);
  ClearUseCounter(WebFeature::kPreferredColorSchemeDarkSetting);
  GetDocument().GetSettings()->SetForceDarkModeEnabled(true);

  EXPECT_TRUE(IsUseCounted(WebFeature::kPreferredColorSchemeDark));
  EXPECT_TRUE(IsUseCounted(WebFeature::kPreferredColorSchemeDarkSetting));
}

TEST_F(StyleEngineTest, ForcedDarkModeMetric) {
  GetDocument().GetSettings()->SetForceDarkModeEnabled(false);
  EXPECT_FALSE(IsUseCounted(WebFeature::kForcedDarkMode));
  GetDocument().GetSettings()->SetForceDarkModeEnabled(true);
  EXPECT_TRUE(IsUseCounted(WebFeature::kForcedDarkMode));
}

TEST_F(StyleEngineTest, ColorSchemeDarkSupportedOnRootMetricFromMetaDark) {
  EXPECT_FALSE(IsUseCounted(WebFeature::kColorSchemeDarkSupportedOnRoot));
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <meta name="color-scheme" content="dark">
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(IsUseCounted(WebFeature::kColorSchemeDarkSupportedOnRoot));
}

TEST_F(StyleEngineTest, ColorSchemeDarkSupportedOnRootMetricFromMetaLightDark) {
  EXPECT_FALSE(IsUseCounted(WebFeature::kColorSchemeDarkSupportedOnRoot));
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <meta name="color-scheme" content="light dark">
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(IsUseCounted(WebFeature::kColorSchemeDarkSupportedOnRoot));
}

TEST_F(StyleEngineTest, ColorSchemeDarkSupportedOnRootMetricFromCSSDark) {
  EXPECT_FALSE(IsUseCounted(WebFeature::kColorSchemeDarkSupportedOnRoot));
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style> :root { color-scheme: dark; } </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(IsUseCounted(WebFeature::kColorSchemeDarkSupportedOnRoot));
}

TEST_F(StyleEngineTest, ColorSchemeDarkSupportedOnRootMetricFromCSSLightDark) {
  EXPECT_FALSE(IsUseCounted(WebFeature::kColorSchemeDarkSupportedOnRoot));
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style> :root { color-scheme: light dark; } </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(IsUseCounted(WebFeature::kColorSchemeDarkSupportedOnRoot));
}

TEST_F(StyleEngineTest, ColorSchemeDarkSupportedOnRootMetricFromChildCSSDark) {
  EXPECT_FALSE(IsUseCounted(WebFeature::kColorSchemeDarkSupportedOnRoot));
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style> div { color-scheme: dark; } </style>
    <div></div>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(IsUseCounted(WebFeature::kColorSchemeDarkSupportedOnRoot));
}

TEST_F(StyleEngineTest, ColorSchemeDarkSupportedOnRootMetricFromLight) {
  EXPECT_FALSE(IsUseCounted(WebFeature::kColorSchemeDarkSupportedOnRoot));
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <meta name="color-scheme" content="light">
    <style> :root { color-scheme: light; } </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(IsUseCounted(WebFeature::kColorSchemeDarkSupportedOnRoot));
}

TEST_F(StyleEngineTest, MediaQueriesReducedMotionOverride) {
  EXPECT_FALSE(GetDocument().GetSettings()->GetPrefersReducedMotion());

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body { color: red }
      @media (prefers-reduced-motion: reduce) {
        body { color: green }
      }
    </style>
    <body></body>
  )HTML");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetMediaFeatureOverride(
      media_feature_names::kPrefersReducedMotionMediaFeature, "reduce");
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->ClearMediaFeatureOverrides();
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersReducedMotionMediaFeature, "reduce");
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->ClearPreferenceOverrides();
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));
  GetDocument().GetPage()->ClearPreferenceOverrides();

  GetDocument().GetPage()->SetMediaFeatureOverride(
      media_feature_names::kPrefersReducedMotionMediaFeature, "reduce");

  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersReducedMotionMediaFeature, "no-preference");
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->ClearMediaFeatureOverrides();
  GetDocument().GetPage()->ClearPreferenceOverrides();
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersReducedMotionMediaFeature, "reduce");
  UpdateAllLifecyclePhases();

  // Invalid value resets override
  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersReducedMotionMediaFeature, "invalid");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersReducedMotionMediaFeature, "reduce");

  UpdateAllLifecyclePhases();

  // Empty value resets override
  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersReducedMotionMediaFeature, "");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, MediaQueriesChangeNavigationControls) {
  ScopedMediaQueryNavigationControlsForTest scoped_feature(true);
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @media (navigation-controls: none) {
        body { color: red }
      }
      @media (navigation-controls: back-button) {
        body { color: green }
      }
    </style>
    <body></body>
  )HTML");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetSettings()->SetNavigationControls(
      NavigationControls::kBackButton);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, MediaQueriesChangeInvertedColors) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body { color: red }
      @media (inverted-colors: inverted) {
        body { color: green }
      }
    </style>
    <body></body>
  )HTML");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  GetDocument().GetSettings()->SetInvertedColors(true);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 128, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, ShadowRootStyleRecalcCrash) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes("<div id=host></div>");
  auto* host = To<HTMLElement>(GetElementById("host"));
  ASSERT_TRUE(host);

  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);

  shadow_root.SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <span id=span></span>
    <style>
      :nth-child(odd) { color: green }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();

  // This should not cause DCHECK errors on style recalc flags.
  shadow_root.getElementById(AtomicString("span"))->remove();
  host->SetInlineStyleProperty(CSSPropertyID::kDisplay, "inline");
  UpdateAllLifecyclePhases();
}

TEST_F(StyleEngineTest, GetComputedStyleOutsideFlatTreeCrash) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body, div { display: contents }
      div::before { display: contents; content: "" }
    </style>
    <div id=host>
      <!-- no slots here -->
    </host>
    <div id=non-slotted></div>
  )HTML");

  GetElementById("host")->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  UpdateAllLifecyclePhases();
  GetDocument().body()->EnsureComputedStyle();
  GetElementById("non-slotted")
      ->SetInlineStyleProperty(CSSPropertyID::kColor, "blue");
  UpdateAllLifecyclePhases();
}

TEST_F(StyleEngineTest, RejectSelectorForPseudoElement) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      div::before { content: "" }
      .not-in-filter div::before { color: red }
    </style>
    <div class='not-in-filter'></div>
  )HTML");
  UpdateAllLifecyclePhases();

  StyleEngine& engine = GetStyleEngine();
  // Even if the Stats() were already enabled, the following resets it to 0.
  engine.SetStatsEnabled(true);

  StyleResolverStats* stats = engine.Stats();
  ASSERT_TRUE(stats);
  EXPECT_EQ(0u, stats->rules_fast_rejected);

  Element* div = GetDocument().QuerySelector(AtomicString("div"));
  ASSERT_TRUE(div);
  div->SetInlineStyleProperty(CSSPropertyID::kColor, "green");

  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
  GetStyleEngine().RecalcStyle();

  // Should fast reject ".not-in-filter div::before {}" for both the div and its
  // ::before pseudo-element.
  EXPECT_EQ(2u, stats->rules_fast_rejected);
}

TEST_F(StyleEngineTest, FirstLetterRemoved) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>.fl::first-letter { color: pink }</style>
    <div class=fl id=d1><div><span id=f1>A</span></div></div>
    <div class=fl id=d2><div><span id=f2>BB</span></div></div>
    <div class=fl id=d3><div><span id=f3>C<!---->C</span></div></div>
  )HTML");
  UpdateAllLifecyclePhases();

  Element* d1 = GetElementById("d1");
  Element* d2 = GetElementById("d2");
  Element* d3 = GetElementById("d3");

  FirstLetterPseudoElement* fl1 =
      To<FirstLetterPseudoElement>(d1->GetPseudoElement(kPseudoIdFirstLetter));
  EXPECT_TRUE(fl1);

  GetElementById("f1")->firstChild()->remove();

  EXPECT_FALSE(d1->firstChild()->ChildNeedsStyleRecalc());
  EXPECT_FALSE(d1->firstChild()->ChildNeedsReattachLayoutTree());
  EXPECT_FALSE(d1->firstChild()->NeedsReattachLayoutTree());
  EXPECT_TRUE(d1->ChildNeedsStyleRecalc());
  EXPECT_TRUE(fl1->NeedsStyleRecalc());

  UpdateAllLifecyclePhases();
  EXPECT_FALSE(
      To<FirstLetterPseudoElement>(d1->GetPseudoElement(kPseudoIdFirstLetter)));

  FirstLetterPseudoElement* fl2 =
      To<FirstLetterPseudoElement>(d2->GetPseudoElement(kPseudoIdFirstLetter));
  EXPECT_TRUE(fl2);

  GetElementById("f2")->firstChild()->remove();

  EXPECT_FALSE(d2->firstChild()->ChildNeedsStyleRecalc());
  EXPECT_FALSE(d2->firstChild()->ChildNeedsReattachLayoutTree());
  EXPECT_FALSE(d2->firstChild()->NeedsReattachLayoutTree());
  EXPECT_TRUE(d2->ChildNeedsStyleRecalc());
  EXPECT_TRUE(fl2->NeedsStyleRecalc());

  UpdateAllLifecyclePhases();
  EXPECT_FALSE(
      To<FirstLetterPseudoElement>(d2->GetPseudoElement(kPseudoIdFirstLetter)));

  FirstLetterPseudoElement* fl3 =
      To<FirstLetterPseudoElement>(d3->GetPseudoElement(kPseudoIdFirstLetter));
  EXPECT_TRUE(fl3);

  Element* f3 = GetElementById("f3");
  f3->firstChild()->remove();

  EXPECT_TRUE(d3->firstChild()->ChildNeedsStyleRecalc());
  EXPECT_FALSE(d3->firstChild()->ChildNeedsReattachLayoutTree());
  EXPECT_FALSE(d3->firstChild()->NeedsReattachLayoutTree());
  EXPECT_TRUE(d3->ChildNeedsStyleRecalc());
  EXPECT_TRUE(fl3->NeedsStyleRecalc());

  UpdateAllLifecyclePhases();
  fl3 =
      To<FirstLetterPseudoElement>(d3->GetPseudoElement(kPseudoIdFirstLetter));
  EXPECT_TRUE(fl3);
  EXPECT_EQ(f3->lastChild()->GetLayoutObject(),
            fl3->RemainingTextLayoutObject());
}

TEST_F(StyleEngineTest, InitialDataCreation) {
  UpdateAllLifecyclePhases();

  // There should be no initial data if nothing is registered.
  EXPECT_FALSE(GetStyleEngine().MaybeCreateAndGetInitialData());

  // After registering, there should be initial data.
  css_test_helpers::RegisterProperty(GetDocument(), "--x", "<length>", "10px",
                                     false);
  auto* data1 = GetStyleEngine().MaybeCreateAndGetInitialData();
  EXPECT_TRUE(data1);

  // After a full recalc, we should have the same initial data.
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<style>* { font-size: 1px; } </style>");
  EXPECT_TRUE(GetDocument().documentElement()->NeedsStyleRecalc());
  EXPECT_TRUE(GetDocument().documentElement()->ChildNeedsStyleRecalc());
  UpdateAllLifecyclePhases();
  auto* data2 = GetStyleEngine().MaybeCreateAndGetInitialData();
  EXPECT_TRUE(data2);
  EXPECT_EQ(data1, data2);

  // After registering a new property, initial data should be invalidated,
  // such that the new initial data is different.
  css_test_helpers::RegisterProperty(GetDocument(), "--y", "<color>", "black",
                                     false);
  EXPECT_NE(data1, GetStyleEngine().MaybeCreateAndGetInitialData());
}

TEST_F(StyleEngineTest, CSSSelectorEmptyWhitespaceOnlyFail) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>.match:empty { background-color: red }</style>
    <div></div>
    <div> <span></span></div>
    <div> <!-- -->X</div>
    <div></div>
    <div> <!-- --></div>
  )HTML");
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(GetDocument().IsUseCounted(
      WebFeature::kCSSSelectorEmptyWhitespaceOnlyFail));

  auto* div_elements = GetDocument().getElementsByTagName(AtomicString("div"));
  ASSERT_TRUE(div_elements);
  ASSERT_EQ(5u, div_elements->length());

  auto is_counted = [](Element* element) {
    element->setAttribute(blink::html_names::kClassAttr, AtomicString("match"));
    element->GetDocument().View()->UpdateAllLifecyclePhasesForTest();
    return element->GetDocument().IsUseCounted(
        WebFeature::kCSSSelectorEmptyWhitespaceOnlyFail);
  };

  EXPECT_FALSE(is_counted(div_elements->item(0)));
  EXPECT_FALSE(is_counted(div_elements->item(1)));
  EXPECT_FALSE(is_counted(div_elements->item(2)));
  EXPECT_FALSE(is_counted(div_elements->item(3)));
  EXPECT_TRUE(is_counted(div_elements->item(4)));
}

TEST_F(StyleEngineTest, EnsuredComputedStyleRecalc) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div style="display:none">
      <div>
        <div id="computed">
          <span id="span"><span>XXX</span></span>
        </div>
      </div>
    </div>
  )HTML");
  UpdateAllLifecyclePhases();

  Element* computed = GetElementById("computed");
  Element* span_outer = GetElementById("span");
  Element* span_inner = span_outer->firstElementChild();

  // Initially all null in display:none subtree.
  EXPECT_FALSE(computed->GetComputedStyle());
  EXPECT_FALSE(span_outer->GetComputedStyle());
  EXPECT_FALSE(span_inner->GetComputedStyle());

  // Force computed style down to #computed.
  computed->EnsureComputedStyle();
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(computed->GetComputedStyle());
  EXPECT_FALSE(span_outer->GetComputedStyle());
  EXPECT_FALSE(span_inner->GetComputedStyle());

  // Setting span color should not create ComputedStyles during style recalc.
  span_outer->SetInlineStyleProperty(CSSPropertyID::kColor, "blue");
  EXPECT_TRUE(span_outer->NeedsStyleRecalc());
  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
  GetStyleEngine().RecalcStyle();
  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kStyleClean);

  EXPECT_FALSE(span_outer->NeedsStyleRecalc());
  EXPECT_FALSE(span_outer->GetComputedStyle());
  EXPECT_FALSE(span_inner->GetComputedStyle());
  // #computed still non-null because #span_outer is the recalc root.
  EXPECT_TRUE(computed->GetComputedStyle());

  // Triggering style recalc which propagates the color down the tree should
  // clear ComputedStyle objects in the display:none subtree.
  GetDocument().body()->SetInlineStyleProperty(CSSPropertyID::kColor, "pink");
  UpdateAllLifecyclePhases();

  EXPECT_FALSE(computed->GetComputedStyle());
  EXPECT_FALSE(span_outer->GetComputedStyle());
  EXPECT_FALSE(span_inner->GetComputedStyle());
}

TEST_F(StyleEngineTest, EnsureCustomComputedStyle) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes("");
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id=div>
      <progress id=progress>
    </div>
  )HTML");
  UpdateAllLifecyclePhases();

  // Note: <progress> is chosen because it creates ProgressShadowElement
  // instances, which override CustomStyleForLayoutObject with
  // display:none.
  Element* div = GetElementById("div");
  Element* progress = GetElementById("progress");
  ASSERT_TRUE(div);
  ASSERT_TRUE(progress);

  // This causes ProgressShadowElements to get ComputedStyles with
  // IsEnsuredInDisplayNone==true.
  for (Node* node = progress; node;
       node = FlatTreeTraversal::Next(*node, progress)) {
    if (Element* element = DynamicTo<Element>(node)) {
      element->EnsureComputedStyle();
    }
  }

  // This triggers layout tree building.
  div->SetInlineStyleProperty(CSSPropertyID::kDisplay, "inline");
  UpdateAllLifecyclePhases();

  // We must not create LayoutObjects for Nodes with
  // IsEnsuredInDisplayNone==true
  for (Node* node = progress; node;
       node = FlatTreeTraversal::Next(*node, progress)) {
    if (auto* element = DynamicTo<Element>(node)) {
      ASSERT_TRUE(!element->GetComputedStyle() ||
                  !element->ComputedStyleRef().IsEnsuredInDisplayNone() ||
                  !element->GetLayoutObject());
    }
  }
}

// Via HTMLFormControlElement, it's possible to enter
// Node::MarkAncestorsWithChildNeedsStyleRecalc for nodes which have
// isConnected==true, but an ancestor with isConnected==false. This is because
// we mark the ancestor chain for style recalc via HTMLFormElement::
// InvalidateDefaultButtonStyle while the subtree disconnection
// is taking place.
TEST_F(StyleEngineTest, NoCrashWhenMarkingPartiallyRemovedSubtree) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #foo:default {} /* Needed to enter Element::PseudoStateChanged */
    </style>
    <form id="form">
      <div id="outer">
        <button>
        <div id="inner"></div>
      </div>
    </form>
  )HTML");
  UpdateAllLifecyclePhases();

  Element* form = GetElementById("form");
  Element* outer = GetElementById("outer");
  Element* inner = GetElementById("inner");
  ASSERT_TRUE(form);
  ASSERT_TRUE(outer);
  ASSERT_TRUE(inner);

  // Add some more buttons, to give InvalidateDefaultButtonStyle
  // something to do when the original <button> is removed.
  inner->SetInnerHTMLWithoutTrustedTypes("<button><button>");
  UpdateAllLifecyclePhases();

  form->removeChild(outer);
}

TEST_F(StyleEngineTest, ColorSchemeBaseBackgroundChange) {
  ColorSchemeHelper color_scheme_helper(GetDocument());
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kDark);
  UpdateAllLifecyclePhases();

  EXPECT_EQ(Color::kWhite, GetDocument().View()->BaseBackgroundColor());

  GetDocument().documentElement()->SetInlineStyleProperty(
      CSSPropertyID::kColorScheme, "dark");
  UpdateAllLifecyclePhases();

  EXPECT_EQ(Color(0x12, 0x12, 0x12),
            GetDocument().View()->BaseBackgroundColor());

  color_scheme_helper.SetInForcedColors(GetDocument(),
                                        /*in_forced_colors=*/true);
  UpdateAllLifecyclePhases();
  mojom::blink::ColorScheme color_scheme = mojom::blink::ColorScheme::kLight;
  Color system_background_color = LayoutTheme::GetTheme().SystemColor(
      CSSValueID::kCanvas,
      /*theme_info=*/
      {.color_provider =
           GetDocument().GetColorProviderForPainting(color_scheme),
       .color_scheme = color_scheme,
       .in_forced_colors = GetDocument().InForcedColorsMode()});

  EXPECT_EQ(system_background_color,
            GetDocument().View()->BaseBackgroundColor());
}

TEST_F(StyleEngineTest, ColorSchemeOverride) {
  ColorSchemeHelper color_scheme_helper(GetDocument());
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kLight);

  GetDocument().documentElement()->SetInlineStyleProperty(
      CSSPropertyID::kColorScheme, "light dark");
  UpdateAllLifecyclePhases();

  EXPECT_EQ(
      mojom::blink::ColorScheme::kLight,
      GetDocument().documentElement()->GetComputedStyle()->UsedColorScheme());

  GetDocument().GetPage()->SetMediaFeatureOverride(
      media_feature_names::kPrefersColorSchemeMediaFeature, "dark");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(
      mojom::blink::ColorScheme::kDark,
      GetDocument().documentElement()->GetComputedStyle()->UsedColorScheme());

  GetDocument().GetPage()->ClearMediaFeatureOverrides();
  UpdateAllLifecyclePhases();

  EXPECT_EQ(
      mojom::blink::ColorScheme::kLight,
      GetDocument().documentElement()->GetComputedStyle()->UsedColorScheme());

  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersColorSchemeMediaFeature, "dark");

  UpdateAllLifecyclePhases();
  EXPECT_EQ(
      mojom::blink::ColorScheme::kDark,
      GetDocument().documentElement()->GetComputedStyle()->UsedColorScheme());

  GetDocument().GetPage()->ClearPreferenceOverrides();
  UpdateAllLifecyclePhases();

  EXPECT_EQ(
      mojom::blink::ColorScheme::kLight,
      GetDocument().documentElement()->GetComputedStyle()->UsedColorScheme());

  GetDocument().GetPage()->SetMediaFeatureOverride(
      media_feature_names::kPrefersColorSchemeMediaFeature, "dark");

  GetDocument().GetPage()->SetPreferenceOverride(
      media_feature_names::kPrefersColorSchemeMediaFeature, "light");
  UpdateAllLifecyclePhases();
  EXPECT_EQ(
      mojom::blink::ColorScheme::kDark,
      GetDocument().documentElement()->GetComputedStyle()->UsedColorScheme());
}

TEST_F(StyleEngineTest, PseudoElementBaseComputedStyle) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @keyframes anim {
        from { background-color: white }
        to { background-color: blue }
      }
      #anim::before {
        content:"";
        animation: anim 1s;
      }
    </style>
    <div id="anim"></div>
  )HTML");

  UpdateAllLifecyclePhases();

  auto* anim_element = GetElementById("anim");
  auto* before = anim_element->GetPseudoElement(kPseudoIdBefore);
  auto* animations = before->GetElementAnimations();

  ASSERT_TRUE(animations);

  before->SetNeedsAnimationStyleRecalc();
  UpdateAllLifecyclePhases();

  ASSERT_TRUE(before->GetComputedStyle());
  const ComputedStyle* base_computed_style =
      before->GetComputedStyle()->GetBaseComputedStyle();
  EXPECT_TRUE(base_computed_style);

  before->SetNeedsAnimationStyleRecalc();
  UpdateAllLifecyclePhases();

  ASSERT_TRUE(before->GetComputedStyle());
  EXPECT_TRUE(before->GetComputedStyle()->GetBaseComputedStyle());
#if !DCHECK_IS_ON()
  // When DCHECK is enabled, ShouldComputeBaseComputedStyle always returns true
  // and we repeatedly create new instances which means the pointers will be
  // different here.
  EXPECT_EQ(base_computed_style,
            before->GetComputedStyle()->GetBaseComputedStyle());
#endif
}

TEST_F(StyleEngineTest, NeedsLayoutTreeRebuild) {
  UpdateAllLifecyclePhases();

  EXPECT_FALSE(GetDocument().NeedsLayoutTreeUpdate());
  EXPECT_FALSE(GetStyleEngine().NeedsLayoutTreeRebuild());

  GetDocument().documentElement()->SetInlineStyleProperty(
      CSSPropertyID::kDisplay, "none");

  EXPECT_TRUE(GetDocument().NeedsLayoutTreeUpdate());

  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
  GetDocument().GetStyleEngine().RecalcStyle();

  EXPECT_TRUE(GetStyleEngine().NeedsLayoutTreeRebuild());
}

TEST_F(StyleEngineTest, ForceReattachLayoutTreeStyleRecalcRoot) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id="outer">
      <div id="inner"></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhases();

  Element* outer = GetElementById("outer");
  Element* inner = GetElementById("inner");

  outer->SetForceReattachLayoutTree();
  inner->SetInlineStyleProperty(CSSPropertyID::kColor, "blue");

  EXPECT_EQ(outer, GetStyleRecalcRoot());
}

TEST_F(StyleEngineTest, ForceReattachNoStyleForElement) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      R"HTML(<div id="reattach"></div>)HTML");

  auto* reattach = GetElementById("reattach");

  UpdateAllLifecyclePhases();

  unsigned initial_count = GetStyleEngine().StyleForElementCount();

  reattach->SetForceReattachLayoutTree();
  EXPECT_EQ(reattach, GetStyleRecalcRoot());

  UpdateAllLifecyclePhases();
  EXPECT_EQ(GetStyleEngine().StyleForElementCount(), initial_count);
}

TEST_F(StyleEngineTest, RecalcPropagatedWritingMode) {
  GetDocument().body()->SetInlineStyleProperty(CSSPropertyID::kWritingMode,
                                               "vertical-lr");

  UpdateAllLifecyclePhases();

  // Make sure that recalculating style for the root element does not trigger a
  // visual diff that requires layout. That is, we take the body -> root
  // propagation of writing-mode into account before setting ComputedStyle on
  // the root LayoutObject.
  GetDocument().documentElement()->SetInlineStyleProperty(
      CSSPropertyID::kWritingMode, "horizontal-tb");

  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
  GetDocument().GetStyleEngine().RecalcStyle();

  EXPECT_FALSE(GetStyleEngine().NeedsLayoutTreeRebuild());
  EXPECT_FALSE(GetDocument().View()->NeedsLayout());
}

TEST_F(StyleEngineTest, MoveSlottedOutsideFlatTree) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id="parent">
      <div id="host1"><span style="display:contents"></span></div>
      <div id="host2"></div>
    </div>
  )HTML");

  auto* host1 = GetElementById("host1");
  auto* host2 = GetElementById("host2");
  auto* span = host1->firstChild();

  ShadowRoot& shadow_root =
      host1->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes("<slot></slot>");
  host2->AttachShadowRootForTesting(ShadowRootMode::kOpen);

  UpdateAllLifecyclePhases();

  host2->appendChild(span);
  EXPECT_FALSE(GetStyleRecalcRoot());

  span->remove();
  EXPECT_FALSE(GetStyleRecalcRoot());
}

TEST_F(StyleEngineTest, StyleRecalcRootInShadowTree) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id="host"></div>
  )HTML");
  Element* host = GetElementById("host");
  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes("<div><span></span></div>");
  UpdateAllLifecyclePhases();

  Element* span = To<Element>(shadow_root.firstChild()->firstChild());
  // Mark style dirty.
  span->SetInlineStyleProperty(CSSPropertyID::kColor, "blue");

  EXPECT_EQ(span, GetStyleRecalcRoot());
}

TEST_F(StyleEngineTest, StyleRecalcRootOutsideFlatTree) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id="host"><div id="ensured"><span></span></div></div>
    <div id="dirty"></div>
  )HTML");

  auto* host = GetElementById("host");
  auto* dirty = GetElementById("dirty");
  auto* ensured = GetElementById("ensured");
  auto* span = To<Element>(ensured->firstChild());

  host->AttachShadowRootForTesting(ShadowRootMode::kOpen);

  UpdateAllLifecyclePhases();

  dirty->SetInlineStyleProperty(CSSPropertyID::kColor, "blue");
  EXPECT_EQ(dirty, GetStyleRecalcRoot());

  // Ensure a computed style for the span parent to try to trick us into
  // incorrectly using the span as a recalc root.
  ensured->EnsureComputedStyle();
  span->SetInlineStyleProperty(CSSPropertyID::kColor, "pink");

  // <span> is outside the flat tree, so it should not affect the style recalc
  // root.
  EXPECT_EQ(dirty, GetStyleRecalcRoot());

  // Should not trigger any DCHECK failures.
  UpdateAllLifecyclePhases();
}

TEST_F(StyleEngineTest, RemoveStyleRecalcRootFromFlatTree) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id=host><span style="display:contents"></span></div>
  )HTML");

  auto* host = GetElementById("host");
  auto* span = To<Element>(host->firstChild());

  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes("<div><slot></slot></div>");

  UpdateAllLifecyclePhases();

  // Make the span style dirty.
  span->setAttribute(html_names::kStyleAttr, AtomicString("color:green"));

  EXPECT_TRUE(GetDocument().NeedsLayoutTreeUpdate());
  EXPECT_EQ(span, GetStyleRecalcRoot());

  auto* div = shadow_root.firstChild();
  auto* slot = To<Element>(div->firstChild());

  slot->setAttribute(html_names::kNameAttr, AtomicString("x"));
  GetDocument().GetSlotAssignmentEngine().RecalcSlotAssignments();

  // Make sure shadow tree div and slot have their ChildNeedsStyleRecalc()
  // cleared.
  EXPECT_FALSE(div->ChildNeedsStyleRecalc());
  EXPECT_FALSE(slot->ChildNeedsStyleRecalc());
  EXPECT_FALSE(span->NeedsStyleRecalc());
  EXPECT_FALSE(GetStyleRecalcRoot());
}

TEST_F(StyleEngineTest, ForceReattachRecalcRootAttachShadow) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id="reattach"></div>
    <div id="host"><span style="display:contents"></span></div>
  )HTML");

  auto* reattach = GetElementById("reattach");
  auto* host = GetElementById("host");

  UpdateAllLifecyclePhases();

  reattach->SetForceReattachLayoutTree();
  EXPECT_FALSE(reattach->NeedsStyleRecalc());
  EXPECT_EQ(reattach, GetStyleRecalcRoot());

  // Attaching the shadow root will call FlatTreePositionChanged() on the span
  // child of the host. The style recalc root should still be #reattach.
  host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  EXPECT_EQ(reattach, GetStyleRecalcRoot());
}

TEST_F(StyleEngineTest, InitialColorChange) {
  // Set color scheme to light.
  ColorSchemeHelper color_scheme_helper(GetDocument());
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kLight);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      :root { color-scheme: light dark }
      #initial { color: initial }
    </style>
    <div id="initial"></div>
  )HTML");
  UpdateAllLifecyclePhases();

  Element* initial = GetElementById("initial");
  ASSERT_TRUE(initial);
  ASSERT_TRUE(GetDocument().documentElement());
  const ComputedStyle* document_element_style =
      GetDocument().documentElement()->GetComputedStyle();
  ASSERT_TRUE(document_element_style);
  EXPECT_EQ(Color::kBlack, document_element_style->VisitedDependentColor(
                               GetCSSPropertyColor()));

  const ComputedStyle* initial_style = initial->GetComputedStyle();
  ASSERT_TRUE(initial_style);
  EXPECT_EQ(Color::kBlack,
            initial_style->VisitedDependentColor(GetCSSPropertyColor()));

  // Change color scheme to dark.
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kDark);
  UpdateAllLifecyclePhases();

  document_element_style = GetDocument().documentElement()->GetComputedStyle();
  ASSERT_TRUE(document_element_style);
  EXPECT_EQ(Color::kWhite, document_element_style->VisitedDependentColor(
                               GetCSSPropertyColor()));

  initial_style = initial->GetComputedStyle();
  ASSERT_TRUE(initial_style);
  EXPECT_EQ(Color::kWhite,
            initial_style->VisitedDependentColor(GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest,
       MediaQueryAffectingValueChanged_InvalidateForChangedSizeQueries) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @media (min-width: 1000px) {
        div { color: green }
      }
    </style>
    <style>
      @media (min-width: 1200px) {
        * { color: red }
      }
    </style>
    <style>
      @media print {
        * { color: blue }
      }
    </style>
    <div id="green"></div>
    <span></span>
  )HTML");
  UpdateAllLifecyclePhases();

  Element* div = GetElementById("green");
  EXPECT_EQ(Color::kBlack, div->GetComputedStyle()->VisitedDependentColor(
                               GetCSSPropertyColor()));

  unsigned initial_count = GetStyleEngine().StyleForElementCount();

  GetDocument().View()->SetLayoutSizeFixedToFrameSize(false);
  GetDocument().View()->SetLayoutSize(gfx::Size(1100, 800));
  UpdateAllLifecyclePhases();

  // Only the single div element should have its style recomputed.
  EXPECT_EQ(1u, GetStyleEngine().StyleForElementCount() - initial_count);
  EXPECT_EQ(
      Color::FromRGB(0, 128, 0),
      div->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest,
       MediaQueryAffectingValueChanged_InvalidateForChangedTypeQuery) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @media speech {
        div { color: green }
      }
    </style>
    <style>
      @media (max-width: 100px) {
        * { color: red }
      }
    </style>
    <style>
      @media print {
        * { color: blue }
      }
    </style>
    <div id="green"></div>
    <span></span>
  )HTML");
  UpdateAllLifecyclePhases();

  Element* div = GetElementById("green");
  EXPECT_EQ(Color::kBlack, div->GetComputedStyle()->VisitedDependentColor(
                               GetCSSPropertyColor()));

  unsigned initial_count = GetStyleEngine().StyleForElementCount();

  GetDocument().GetSettings()->SetMediaTypeOverride("speech");
  UpdateAllLifecyclePhases();

  // Only the single div element should have its style recomputed.
  EXPECT_EQ(1u, GetStyleEngine().StyleForElementCount() - initial_count);
  EXPECT_EQ(
      Color::FromRGB(0, 128, 0),
      div->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest,
       MediaQueryAffectingValueChanged_InvalidateForChangedReducedMotionQuery) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @media (prefers-reduced-motion: reduce) {
        div { color: green }
      }
    </style>
    <style>
      @media (max-width: 100px) {
        * { color: red }
      }
    </style>
    <style>
      @media print {
        * { color: blue }
      }
    </style>
    <div id="green"></div>
    <span></span>
  )HTML");
  UpdateAllLifecyclePhases();

  Element* div = GetElementById("green");
  EXPECT_EQ(Color::kBlack, div->GetComputedStyle()->VisitedDependentColor(
                               GetCSSPropertyColor()));

  unsigned initial_count = GetStyleEngine().StyleForElementCount();

  GetDocument().GetSettings()->SetPrefersReducedMotion(true);
  UpdateAllLifecyclePhases();

  // Only the single div element should have its style recomputed.
  EXPECT_EQ(1u, GetStyleEngine().StyleForElementCount() - initial_count);
  EXPECT_EQ(
      Color::FromRGB(0, 128, 0),
      div->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, FunctionalMediaTargetedRecalcNoChange) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @function --a() {
        result: 1;
      }
      @function --b() {
        result: 2;
        @media (width > 1000px) {
          result: 3;
        }
      }
      #a { z-index: --a(); }
      #b { z-index: --b(); }
    </style>
    <div id=a></div>
    <div id=b></div>
    <div id=c></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* a = GetElementById("a");
  Element* b = GetElementById("b");
  ASSERT_TRUE(a);
  ASSERT_TRUE(b);

  EXPECT_EQ(1u, a->ComputedStyleRef().ZIndex());
  EXPECT_EQ(2u, b->ComputedStyleRef().ZIndex());

  wtf_size_t initial_count = GetStyleEngine().StyleForElementCount();
  GetDocument().View()->SetLayoutSizeFixedToFrameSize(false);
  GetDocument().View()->SetLayoutSize(gfx::Size(900, 600));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(0u, GetStyleEngine().StyleForElementCount() - initial_count);
}

TEST_F(StyleEngineTest, FunctionalMediaTargetedRecalcChange) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @function --a() {
        result: 1;
      }
      @function --b() {
        result: 2;
        @media (width > 1000px) {
          result: 3;
        }
      }
      #a { z-index: --a(); }
      #b { z-index: --b(); }
    </style>
    <div id=a></div>
    <div id=b></div>
    <div></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* a = GetElementById("a");
  Element* b = GetElementById("b");
  ASSERT_TRUE(a);
  ASSERT_TRUE(b);

  EXPECT_EQ(1u, a->ComputedStyleRef().ZIndex());
  EXPECT_EQ(2u, b->ComputedStyleRef().ZIndex());

  wtf_size_t initial_count = GetStyleEngine().StyleForElementCount();
  GetDocument().View()->SetLayoutSizeFixedToFrameSize(false);
  GetDocument().View()->SetLayoutSize(gfx::Size(1200, 600));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(1u, GetStyleEngine().StyleForElementCount() - initial_count);
  EXPECT_EQ(1u, a->ComputedStyleRef().ZIndex());
  EXPECT_EQ(3u, b->ComputedStyleRef().ZIndex());
}

TEST_F(StyleEngineTest, FunctionalMediaSharedInvalidationData) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @function --z-index() {
        result: 1;
        @media (width > 1000px) {
          result: 2;
        }
      }
      div { z-index: --z-index(); }
    </style>
    <div id=a></div>
    <div id=b></div>
    <div id=c></div>
    <div id=d></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* a = GetElementById("a");
  Element* b = GetElementById("b");
  Element* c = GetElementById("c");
  Element* d = GetElementById("d");
  ASSERT_TRUE(a);
  ASSERT_TRUE(b);
  ASSERT_TRUE(c);
  ASSERT_TRUE(d);

  EXPECT_EQ(1u, a->ComputedStyleRef().ZIndex());
  EXPECT_EQ(1u, b->ComputedStyleRef().ZIndex());
  EXPECT_EQ(1u, c->ComputedStyleRef().ZIndex());
  EXPECT_EQ(1u, d->ComputedStyleRef().ZIndex());

  // Even though multiple elements perform the same evaluation,
  // there is only one entry in `StyleEngine::functional_media_query_results_`.
  EXPECT_EQ(1u, FunctionalMediaQueryResultsSize());

  GetDocument().View()->SetLayoutSizeFixedToFrameSize(false);
  GetDocument().View()->SetLayoutSize(gfx::Size(1200, 600));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(2u, a->ComputedStyleRef().ZIndex());
  EXPECT_EQ(2u, b->ComputedStyleRef().ZIndex());
  EXPECT_EQ(2u, c->ComputedStyleRef().ZIndex());
  EXPECT_EQ(2u, d->ComputedStyleRef().ZIndex());
}

TEST_F(StyleEngineTest, FunctionalMediaSharedInvalidationData_Prelude) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @function --z-index-1() {
        result: 1;
        @media (width > 1000px) {
          result: 2;
        }
      }
      @function --z-index-2() {
        result: 3;
        @media (width > 1000px) { /* Identical to the other prelude */
          result: 4;
        }
      }
      #a, #b { z-index: --z-index-1(); }
      #c, #d { z-index: --z-index-2(); }
    </style>
    <div id=a></div>
    <div id=b></div>
    <div id=c></div>
    <div id=d></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* a = GetElementById("a");
  Element* b = GetElementById("b");
  Element* c = GetElementById("c");
  Element* d = GetElementById("d");
  ASSERT_TRUE(a);
  ASSERT_TRUE(b);
  ASSERT_TRUE(c);
  ASSERT_TRUE(d);

  EXPECT_EQ(1u, a->ComputedStyleRef().ZIndex());
  EXPECT_EQ(1u, b->ComputedStyleRef().ZIndex());
  EXPECT_EQ(3u, c->ComputedStyleRef().ZIndex());
  EXPECT_EQ(3u, d->ComputedStyleRef().ZIndex());

  // @media preludes that are identical should collapse into one.
  EXPECT_EQ(1u, FunctionalMediaQueryResultsSize());

  GetDocument().View()->SetLayoutSizeFixedToFrameSize(false);
  GetDocument().View()->SetLayoutSize(gfx::Size(1200, 600));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(2u, a->ComputedStyleRef().ZIndex());
  EXPECT_EQ(2u, b->ComputedStyleRef().ZIndex());
  EXPECT_EQ(4u, c->ComputedStyleRef().ZIndex());
  EXPECT_EQ(4u, d->ComputedStyleRef().ZIndex());
}

TEST_F(StyleEngineTest, FunctionalMediaInvalidationDataClearedOnFullRecalc) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @function --z-index() {
        result: 0;
        @media (width > 100px) { result: 1; }
        @media (width > 200px) { result: 2; }
        @media (width > 300px) { result: 3; }
        @media (width > 400px) { result: 4; }
        @media (width > 500px) { result: 5; }
        @media (width > 600px) { result: 6; }
        @media (width > 700px) { result: 7; }
        @media (width > 800px) { result: 8; }
        @media (width > 900px) { result: 9; }
      }
      div { z-index: --z-index(); }
    </style>
    <div id=a></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* a = GetElementById("a");
  ASSERT_TRUE(a);
  EXPECT_EQ(9u, FunctionalMediaQueryResultsSize());

  GetStyleEngine().MarkAllElementsForStyleRecalc(
      StyleChangeReasonForTracing::Create("test"));
  EXPECT_EQ(0u, FunctionalMediaQueryResultsSize());
}

TEST_F(StyleEngineTest, CustomFunctionInUserOrigin) {
  // @function in the user origin:
  InjectSheet("user1", WebCssOrigin::kUser, R"CSS(
    @function --f() {
      result: 10px;
    }
    body {
      width: --f();
    }
  )CSS");
  UpdateAllLifecyclePhases();
  ASSERT_TRUE(ComputedValue(GetDocument().body(), "width"));
  EXPECT_EQ("10px", ComputedValue(GetDocument().body(), "width")->CssText());

  // @function in the author origin (should win over user origin):
  InjectSheet("author1", WebCssOrigin::kAuthor, R"CSS(
    @function --f() {
      result: 20px;
    }
    body {
      width: --f();
    }
  )CSS");
  UpdateAllLifecyclePhases();
  ASSERT_TRUE(ComputedValue(GetDocument().body(), "width"));
  EXPECT_EQ("20px", ComputedValue(GetDocument().body(), "width")->CssText());

  // Add a second user origin sheet:
  InjectSheet("user2", WebCssOrigin::kUser, R"CSS(
    @function --f() {
      result: 30px;
    }
    body {
      width: --f();
    }
  )CSS");
  UpdateAllLifecyclePhases();
  ASSERT_TRUE(ComputedValue(GetDocument().body(), "width"));
  // Author sheet still wins:
  EXPECT_EQ("20px", ComputedValue(GetDocument().body(), "width")->CssText());

  GetStyleEngine().RemoveInjectedSheet(AtomicString("author1"),
                                       WebCssOrigin::kAuthor);
  UpdateAllLifecyclePhases();
  ASSERT_TRUE(ComputedValue(GetDocument().body(), "width"));
  EXPECT_EQ("30px", ComputedValue(GetDocument().body(), "width")->CssText());

  GetStyleEngine().RemoveInjectedSheet(AtomicString("user2"),
                                       WebCssOrigin::kUser);
  UpdateAllLifecyclePhases();
  ASSERT_TRUE(ComputedValue(GetDocument().body(), "width"));
  EXPECT_EQ("10px", ComputedValue(GetDocument().body(), "width")->CssText());
}

TEST_F(StyleEngineTest, UserFunctionInvalidationAcrossShadowRoots) {
  // Function-only sheets isolate invalidation from selector matching.
  InjectSheet("user1", WebCssOrigin::kUser, R"CSS(
    @function --f() { result: 10px; }
  )CSS");
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>#target { width: --f(); }</style>
    <div id="target"></div>
    <div id="unrelated"></div>
    <div id="host">
      <template shadowrootmode="open">
        <style>#target { width: --f(); }</style>
        <div id="target"></div>
        <div id="unrelated"></div>
        <div id="nested-host">
          <template shadowrootmode="open">
            <style>#target { width: --f(); }</style>
            <div id="target"></div>
            <div id="unrelated"></div>
          </template>
        </div>
      </template>
    </div>
    <div id="override-host">
      <template shadowrootmode="open">
        <style>
          @function --f() { result: 20px; }
          #target { width: --f(); }
        </style>
        <div id="target"></div>
      </template>
    </div>
  )HTML");

  ShadowRoot* shadow = GetElementById("host")->GetShadowRoot();
  ASSERT_TRUE(shadow);
  ShadowRoot* nested =
      shadow->getElementById(AtomicString("nested-host"))->GetShadowRoot();
  ASSERT_TRUE(nested);
  ShadowRoot* author_override =
      GetElementById("override-host")->GetShadowRoot();
  ASSERT_TRUE(author_override);
  Element* override_target =
      author_override->getElementById(AtomicString("target"));
  ASSERT_TRUE(override_target);

  struct TreeScopeTarget {
    STACK_ALLOCATED();

   public:
    std::string_view scope_name;
    Element* element;
  };
  const auto targets = std::to_array<TreeScopeTarget>({
      {"document", GetElementById("target")},
      {"shadow", shadow->getElementById(AtomicString("target"))},
      {"nested shadow", nested->getElementById(AtomicString("target"))},
  });
  auto expect_widths = [&](const char* user_width) {
    for (const auto& [scope_name, target] : targets) {
      SCOPED_TRACE(scope_name);
      ASSERT_TRUE(target);
      ASSERT_TRUE(target->GetComputedStyle());
      EXPECT_EQ(user_width, ComputedValue(target, "width")->CssText());
    }
    ASSERT_TRUE(override_target->GetComputedStyle());
    EXPECT_EQ("20px", ComputedValue(override_target, "width")->CssText());
  };

  auto expect_invalidation = [&] {
    for (const auto& [scope_name, target] : targets) {
      SCOPED_TRACE(scope_name);
      ASSERT_TRUE(target);
      ASSERT_TRUE(target->GetComputedStyle());
      EXPECT_TRUE(target->ComputedStyleRef().AffectedByCSSFunction());
      EXPECT_EQ(kLocalStyleChange, target->GetStyleChangeType());

      Element* unrelated =
          target->GetTreeScope().getElementById(AtomicString("unrelated"));
      ASSERT_TRUE(unrelated);
      ASSERT_TRUE(unrelated->GetComputedStyle());
      EXPECT_FALSE(unrelated->ComputedStyleRef().AffectedByCSSFunction());
      EXPECT_FALSE(unrelated->NeedsStyleRecalc());
    }
    EXPECT_FALSE(GetDocument().documentElement()->NeedsStyleRecalc());
    EXPECT_FALSE(GetDocument().body()->NeedsStyleRecalc());
    EXPECT_FALSE(shadow->host().NeedsStyleRecalc());
    EXPECT_FALSE(nested->host().NeedsStyleRecalc());
    EXPECT_FALSE(author_override->host().NeedsStyleRecalc());
  };

  UpdateAllLifecyclePhases();
  expect_widths("10px");
  ASSERT_FALSE(GetStyleRecalcRoot());

  InjectSheet("user2", WebCssOrigin::kUser, R"CSS(
    @function --f() { result: 30px; }
  )CSS");
  GetStyleEngine().UpdateActiveStyle();
  expect_invalidation();
  UpdateAllLifecyclePhases();
  expect_widths("30px");
  ASSERT_FALSE(GetStyleRecalcRoot());

  GetStyleEngine().RemoveInjectedSheet(StyleSheetKey("user2"),
                                       WebCssOrigin::kUser);
  GetStyleEngine().UpdateActiveStyle();
  expect_invalidation();
  UpdateAllLifecyclePhases();
  expect_widths("10px");
}

TEST_F(StyleEngineTest, RevertUseCount) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<style>div { display: unset; }</style><div></div>");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kCSSKeywordRevert));

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<style>div { display: revert; }</style><div></div>");
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kCSSKeywordRevert));
}

TEST_F(StyleEngineTest, RevertUseCountForCustomProperties) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<style>div { --x: unset; }</style><div></div>");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kCSSKeywordRevert));

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<style>div { --x: revert; }</style><div></div>");
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kCSSKeywordRevert));
}

TEST_F(StyleEngineTest, NoRevertUseCountForForcedColors) {
  ScopedForcedColorsForTest scoped_feature(true);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #elem { color: red; }
    </style>
    <div id=ref></div>
    <div id=elem></div>
  )HTML");
  UpdateAllLifecyclePhases();

  Element* ref = GetElementById("ref");
  Element* elem = GetElementById("elem");
  ASSERT_TRUE(ref);
  ASSERT_TRUE(elem);

  // This test assumes that the initial color is not 'red'. Verify that
  // assumption.
  ASSERT_NE(ComputedValue(ref, "color")->CssText(),
            ComputedValue(elem, "color")->CssText());

  EXPECT_EQ("rgb(255, 0, 0)", ComputedValue(elem, "color")->CssText());

  ColorSchemeHelper color_scheme_helper(GetDocument());
  color_scheme_helper.SetInForcedColors(GetDocument(),
                                        /*in_forced_colors=*/true);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(ComputedValue(ref, "color")->CssText(),
            ComputedValue(elem, "color")->CssText());

  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kCSSKeywordRevert));
}

TEST_F(StyleEngineTest, PrintNoDarkColorScheme) {
  ColorSchemeHelper color_scheme_helper(GetDocument());
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kDark);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      :root { color-scheme: light dark }
      @media (prefers-color-scheme: light) {
        body { color: green; }
      }
      @media (prefers-color-scheme: dark) {
        body { color: red; }
      }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  Element* body = GetDocument().body();
  Element* root = GetDocument().documentElement();

  EXPECT_EQ(Color::kWhite, root->GetComputedStyle()->VisitedDependentColor(
                               GetCSSPropertyColor()));
  EXPECT_EQ(mojom::blink::ColorScheme::kDark,
            root->GetComputedStyle()->UsedColorScheme());
  EXPECT_EQ(
      Color::FromRGB(255, 0, 0),
      body->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  gfx::SizeF page_size(400, 400);
  GetDocument().GetFrame()->StartPrinting(WebPrintParams(page_size));
  EXPECT_EQ(Color::kBlack, root->GetComputedStyle()->VisitedDependentColor(
                               GetCSSPropertyColor()));
  EXPECT_EQ(mojom::blink::ColorScheme::kLight,
            root->GetComputedStyle()->UsedColorScheme());
  EXPECT_EQ(
      Color::FromRGB(0, 128, 0),
      body->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  GetDocument().GetFrame()->EndPrinting();
  EXPECT_EQ(Color::kWhite, root->GetComputedStyle()->VisitedDependentColor(
                               GetCSSPropertyColor()));
  EXPECT_EQ(mojom::blink::ColorScheme::kDark,
            root->GetComputedStyle()->UsedColorScheme());
  EXPECT_EQ(
      Color::FromRGB(255, 0, 0),
      body->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, PrintNoForceDarkMode) {
  auto* frame_view = GetDocument().View();
  GetDocument().documentElement()->SetInlineStyleProperty(
      CSSPropertyID::kBackgroundColor, "white");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(frame_view->DocumentBackgroundColor(), Color::kWhite);
  EXPECT_EQ(GetDocument().documentElement()->GetComputedStyle()->ForceDark(),
            false);

  GetDocument().GetSettings()->SetForceDarkModeEnabled(true);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(frame_view->DocumentBackgroundColor(), Color(18, 18, 18));
  EXPECT_EQ(GetDocument().documentElement()->GetComputedStyle()->ForceDark(),
            true);

  gfx::SizeF page_size(400, 400);
  GetDocument().GetFrame()->StartPrinting(WebPrintParams(page_size));
  EXPECT_EQ(frame_view->DocumentBackgroundColor(), Color::kWhite);
  EXPECT_EQ(GetDocument().documentElement()->GetComputedStyle()->ForceDark(),
            false);

  GetDocument().GetFrame()->EndPrinting();
  EXPECT_EQ(frame_view->DocumentBackgroundColor(), Color(18, 18, 18));
  EXPECT_EQ(GetDocument().documentElement()->GetComputedStyle()->ForceDark(),
            true);
}

TEST_F(StyleEngineTest, PrintScriptingEnabled) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
      <style>
        @media (scripting) {
          body { color: green; }
        }
        @media (scripting: none) {
          body { color: red; }
        }
      </style>
    )HTML");
  GetFrame().GetSettings()->SetScriptEnabled(true);
  UpdateAllLifecyclePhases();
  Element* body = GetDocument().body();

  EXPECT_EQ(true,
            GetDocument().GetExecutionContext()->CanExecuteScripts(
                ReasonForCallingCanExecuteScripts::kNotAboutToExecuteScript));

  EXPECT_EQ(
      Color::FromRGB(0, 128, 0),
      body->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  gfx::SizeF page_size(400, 400);
  GetDocument().GetFrame()->StartPrinting(WebPrintParams(page_size));
  EXPECT_EQ(
      Color::FromRGB(0, 128, 0),
      body->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  GetDocument().GetFrame()->EndPrinting();
}

TEST_F(StyleEngineTest, MediaQueriesChangeScripting) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
        <style>
          @media (scripting) {
            body { color: green; }
          }
          @media (scripting: none) {
            body { color: red; }
          }
        </style>
      )HTML");
  GetFrame().GetSettings()->SetScriptEnabled(true);
  UpdateAllLifecyclePhases();
  Element* body = GetDocument().body();

  EXPECT_EQ(true,
            GetDocument().GetExecutionContext()->CanExecuteScripts(
                ReasonForCallingCanExecuteScripts::kNotAboutToExecuteScript));

  EXPECT_EQ(
      Color::FromRGB(0, 128, 0),
      body->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  GetFrame().GetSettings()->SetScriptEnabled(false);
  UpdateAllLifecyclePhases();

  EXPECT_EQ(false,
            GetDocument().GetExecutionContext()->CanExecuteScripts(
                ReasonForCallingCanExecuteScripts::kNotAboutToExecuteScript));

  EXPECT_EQ(
      Color::FromRGB(255, 0, 0),
      body->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, AtPropertyUseCount) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body { --x: No @property rule here; }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kCSSAtRuleProperty));

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @property --x {
        syntax: "<length>";
        inherits: false;
        initial-value: 0px;
      }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kCSSAtRuleProperty));
}

TEST_F(StyleEngineTest, AtScopeUseCount) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body { --x: No @scope rule here; }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kCSSAtRuleScope));

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @scope (.a) {
        body { --x:true; }
      }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kCSSAtRuleScope));
}

TEST_F(StyleEngineTest, UnchangedAtPropertyAfterMediaChange) {
  GetDocument().View()->SetLayoutSizeFixedToFrameSize(false);
  GetDocument().View()->SetLayoutSize(gfx::Size(800, 600));
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @property --unused {
        syntax: "<number>";
        inherits: false;
        initial-value: 0;
      }
      @media (min-width: 1000px) {
        .does-not-exist { color: red; }
      }
    </style>
    <div><span>Unchanged</span></div>
  )HTML");
  UpdateAllLifecyclePhases();

  const PropertyRegistry* registry = GetDocument().GetPropertyRegistry();
  ASSERT_TRUE(registry);
  const PropertyRegistration* registration =
      registry->Registration(AtomicString("--unused"));
  ASSERT_TRUE(registration);
  const size_t version = registry->Version();
  const unsigned initial_count = GetStyleEngine().StyleForElementCount();

  GetDocument().View()->SetLayoutSize(gfx::Size(1100, 600));
  UpdateAllLifecyclePhases();
  EXPECT_EQ(registration, registry->Registration(AtomicString("--unused")));
  EXPECT_EQ(version, registry->Version());
  EXPECT_EQ(initial_count, GetStyleEngine().StyleForElementCount());
}

TEST_F(StyleEngineTest, UnchangedUserAtPropertyAfterMediaChange) {
  GetDocument().View()->SetLayoutSizeFixedToFrameSize(false);
  GetDocument().View()->SetLayoutSize(gfx::Size(800, 600));
  InjectSheet("user", WebCssOrigin::kUser, R"CSS(
    @property --unused {
      syntax: "<number>";
      inherits: false;
      initial-value: 0;
    }
    @media (min-width: 1000px) {
      .does-not-exist { color: red; }
    }
  )CSS");
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<div><span>Unchanged</span></div>");
  UpdateAllLifecyclePhases();

  const PropertyRegistry* registry = GetDocument().GetPropertyRegistry();
  ASSERT_TRUE(registry);
  const size_t version = registry->Version();
  const unsigned initial_count = GetStyleEngine().StyleForElementCount();

  GetDocument().View()->SetLayoutSize(gfx::Size(1100, 600));
  UpdateAllLifecyclePhases();
  EXPECT_EQ(version, registry->Version());
  EXPECT_EQ(initial_count, GetStyleEngine().StyleForElementCount());
}

TEST_F(StyleEngineTest, AtPropertyInUserOrigin) {
  // @property in the user origin:
  InjectSheet("user1", WebCssOrigin::kUser, R"CSS(
    @property --x {
      syntax: "<length>";
      inherits: false;
      initial-value: 10px;
    }
  )CSS");
  UpdateAllLifecyclePhases();
  ASSERT_TRUE(ComputedValue(GetDocument().body(), "--x"));
  EXPECT_EQ("10px", ComputedValue(GetDocument().body(), "--x")->CssText());

  // @property in the author origin (should win over user origin)
  InjectSheet("author", WebCssOrigin::kAuthor, R"CSS(
    @property --x {
      syntax: "<length>";
      inherits: false;
      initial-value: 20px;
    }
  )CSS");
  UpdateAllLifecyclePhases();
  ASSERT_TRUE(ComputedValue(GetDocument().body(), "--x"));
  EXPECT_EQ("20px", ComputedValue(GetDocument().body(), "--x")->CssText());

  // An additional @property in the user origin:
  InjectSheet("user2", WebCssOrigin::kUser, R"CSS(
    @property --y {
      syntax: "<length>";
      inherits: false;
      initial-value: 30px;
    }
  )CSS");
  UpdateAllLifecyclePhases();
  ASSERT_TRUE(ComputedValue(GetDocument().body(), "--x"));
  ASSERT_TRUE(ComputedValue(GetDocument().body(), "--y"));
  EXPECT_EQ("20px", ComputedValue(GetDocument().body(), "--x")->CssText());
  EXPECT_EQ("30px", ComputedValue(GetDocument().body(), "--y")->CssText());
}

// https://crbug.com/1050564
TEST_F(StyleEngineTest, MediaAttributeChangeUpdatesFontCacheVersion) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @font-face { font-family: custom-font; src: url(fake-font.woff); }
    </style>
    <style id=target>
      .display-none { display: none; }
    </style>
    <div style="font-family: custom-font">foo</div>
    <div class="display-none">bar</div>
  )HTML");
  UpdateAllLifecyclePhases();

  Element* target = GetElementById("target");
  target->setAttribute(html_names::kMediaAttr, AtomicString("print"));

  // Shouldn't crash.
  UpdateAllLifecyclePhases();
}

// Properties stored for forced colors mode should only be usable by the UA.
TEST_F(StyleEngineTest, InternalForcedProperties) {
  String properties_to_test[] = {
      "-internal-forced-background-color", "-internal-forced-border-color",
      "-internal-forced-color", "-internal-forced-outline-color",
      "-internal-forced-visited-color"};
  for (auto property : properties_to_test) {
    String declaration = property + ":red";
    ASSERT_TRUE(
        css_test_helpers::ParseDeclarationBlock(declaration, kHTMLStandardMode)
            ->IsEmpty());
    ASSERT_TRUE(
        !css_test_helpers::ParseDeclarationBlock(declaration, kUASheetMode)
             ->IsEmpty());
  }
}

TEST_F(StyleEngineTest, HasViewportUnitFlags) {
  struct {
    const char* value;
    bool has_static;
    bool has_dynamic;
  } test_data[] = {
      {"1px", false, false},
      {"1em", false, false},
      {"1rem", false, false},

      {"1vw", true, false},
      {"1vh", true, false},
      {"1vi", true, false},
      {"1vb", true, false},
      {"1vmin", true, false},
      {"1vmax", true, false},

      {"1svw", true, false},
      {"1svh", true, false},
      {"1svi", true, false},
      {"1svb", true, false},
      {"1svmin", true, false},
      {"1svmax", true, false},

      {"1lvw", true, false},
      {"1lvh", true, false},
      {"1lvi", true, false},
      {"1lvb", true, false},
      {"1lvmin", true, false},
      {"1lvmax", true, false},

      {"1dvw", false, true},
      {"1dvh", false, true},
      {"1dvi", false, true},
      {"1dvb", false, true},
      {"1dvmin", false, true},
      {"1dvmax", false, true},

      {"calc(1vh)", true, false},
      {"calc(1dvh)", false, true},
      {"calc(1vh + 1dvh)", true, true},
  };

  for (const auto& data : test_data) {
    SCOPED_TRACE(data.value);
    auto holder = std::make_unique<DummyPageHolder>(gfx::Size(800, 600));
    Document& document = holder->GetDocument();
    document.body()->SetInnerHTMLWithoutTrustedTypes(Format(R"HTML(
      <style>
        div {{ width: {}; }}
      </style>
      <div id=target></div>
    )HTML",
                                                            data.value));
    document.View()->UpdateAllLifecyclePhasesForTest();

    Element* target = document.getElementById(AtomicString("target"));
    ASSERT_TRUE(target);

    EXPECT_EQ(data.has_static,
              target->GetComputedStyle()->HasStaticViewportUnits());
    EXPECT_EQ(data.has_dynamic,
              target->GetComputedStyle()->HasDynamicViewportUnits());
    EXPECT_EQ(data.has_static, document.HasStaticViewportUnits());
    EXPECT_EQ(data.has_dynamic, document.HasDynamicViewportUnits());
  }
}

TEST_F(StyleEngineTest, HasViewportUnitFlagsInGradient) {
  // Gradient color stops are resolved lazily, when the gradient is painted,
  // rather than during style resolution. The viewport dependency still has to
  // be recorded on the style, or a viewport resize would not invalidate it.
  struct {
    const char* value;
    bool has_static;
    bool has_dynamic;
  } test_data[] = {
      {"10px", false, false},
      {"10em", false, false},
      {"50%", false, false},

      {"10vw", true, false},
      {"10vh", true, false},
      {"10vmin", true, false},
      {"10vmax", true, false},
      {"10svh", true, false},
      {"10lvh", true, false},

      {"10dvw", false, true},
      {"10dvh", false, true},

      {"calc(10px + 10vh)", true, false},
      {"calc(10px + 10dvh)", false, true},
  };

  for (const auto& data : test_data) {
    SCOPED_TRACE(data.value);
    auto holder = std::make_unique<DummyPageHolder>(gfx::Size(800, 600));
    Document& document = holder->GetDocument();
    document.body()->SetInnerHTMLWithoutTrustedTypes(Format(R"HTML(
      <style>
        div {{
          width: 100px;
          height: 100px;
          background-image: linear-gradient(to bottom, red 0, blue {});
        }}
      </style>
      <div id=target></div>
    )HTML",
                                                            data.value));
    document.View()->UpdateAllLifecyclePhasesForTest();

    Element* target = document.getElementById(AtomicString("target"));
    ASSERT_TRUE(target);

    EXPECT_EQ(data.has_static,
              target->GetComputedStyle()->HasStaticViewportUnits());
    EXPECT_EQ(data.has_dynamic,
              target->GetComputedStyle()->HasDynamicViewportUnits());
  }
}

TEST_F(StyleEngineTest, DynamicViewportUnitInvalidation) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
  <style>
    #target_px { width: 1px; }
    #target_svh { width: 1svh; }
    #target_dvh { width: 1dvh; }
  </style>
  <div id=target_px></div>
  <div id=target_svh></div>
  <div id=target_dvh></div>
  )HTML");
  UpdateAllLifecyclePhases();

  Element* target_px = GetElementById("target_px");
  Element* target_svh = GetElementById("target_svh");
  Element* target_dvh = GetElementById("target_dvh");
  ASSERT_TRUE(target_px);
  ASSERT_TRUE(target_svh);
  ASSERT_TRUE(target_dvh);

  EXPECT_FALSE(target_px->NeedsStyleRecalc());
  EXPECT_FALSE(target_svh->NeedsStyleRecalc());
  EXPECT_FALSE(target_dvh->NeedsStyleRecalc());

  // Only dvh should be affected:
  GetDocument().DynamicViewportUnitsChanged();
  GetStyleEngine().InvalidateViewportUnitStylesIfNeeded();
  EXPECT_FALSE(target_px->NeedsStyleRecalc());
  EXPECT_FALSE(target_svh->NeedsStyleRecalc());
  EXPECT_TRUE(target_dvh->NeedsStyleRecalc());
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(target_px->NeedsStyleRecalc());
  EXPECT_FALSE(target_svh->NeedsStyleRecalc());
  EXPECT_FALSE(target_dvh->NeedsStyleRecalc());

  //  svh/dvh should be affected:
  GetDocument().LayoutViewportWasResized();
  GetStyleEngine().InvalidateViewportUnitStylesIfNeeded();
  EXPECT_FALSE(target_px->NeedsStyleRecalc());
  EXPECT_TRUE(target_svh->NeedsStyleRecalc());
  EXPECT_TRUE(target_dvh->NeedsStyleRecalc());
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(target_px->NeedsStyleRecalc());
  EXPECT_FALSE(target_svh->NeedsStyleRecalc());
  EXPECT_FALSE(target_dvh->NeedsStyleRecalc());
}

TEST_F(StyleEngineTest, DynamicViewportUnitsInMediaQuery) {
  // Changes in the dynamic viewport should not affect NeedsActiveStyleUpdate
  // when we don't use dynamic viewport units.
  {
    auto holder = DummyPageHolderWithHTML(R"HTML(
        <style>
          @media (min-width: 50vh) {
            :root { color: green; }
          }
        </style>
      )HTML");
    Document& document = holder->GetDocument();

    EXPECT_FALSE(document.GetStyleEngine().NeedsActiveStyleUpdate());
    document.DynamicViewportUnitsChanged();
    EXPECT_FALSE(document.GetStyleEngine().NeedsActiveStyleUpdate());
  }

  // NeedsActiveStyleUpdate should be set when dv* units are used.
  {
    auto holder = DummyPageHolderWithHTML(R"HTML(
        <style>
          @media (min-width: 50dvh) {
            :root { color: green; }
          }
        </style>
      )HTML");
    Document& document = holder->GetDocument();

    EXPECT_FALSE(document.GetStyleEngine().NeedsActiveStyleUpdate());
    document.DynamicViewportUnitsChanged();
    EXPECT_TRUE(document.GetStyleEngine().NeedsActiveStyleUpdate());
  }

  // Same as the first test, but with media attribute.
  {
    auto holder = DummyPageHolderWithHTML(R"HTML(
        <style media="(min-width: 50vh)">
          :root { color: green; }
        </style>
      )HTML");
    Document& document = holder->GetDocument();

    EXPECT_FALSE(document.GetStyleEngine().NeedsActiveStyleUpdate());
    document.DynamicViewportUnitsChanged();
    EXPECT_FALSE(document.GetStyleEngine().NeedsActiveStyleUpdate());
  }

  // // Same as the second test, but with media attribute.
  {
    auto holder = DummyPageHolderWithHTML(R"HTML(
      <style media="(min-width: 50dvh)">
        :root { color: green; }
      </style>
    )HTML");
    Document& document = holder->GetDocument();

    EXPECT_FALSE(document.GetStyleEngine().NeedsActiveStyleUpdate());
    document.DynamicViewportUnitsChanged();
    EXPECT_TRUE(document.GetStyleEngine().NeedsActiveStyleUpdate());
  }
}

TEST_F(StyleEngineTest, MediaQueriesChangeDisplayState) {
  ScopedDesktopPWAsAdditionalWindowingControlsForTest scoped_feature(true);
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body {
        background-color: white;
      }
      @media (display-state: normal) {
        body {
          background-color: yellow;
        }
      }
      @media (display-state: minimized) {
        body {
          background-color: cyan;
        }
      }
      @media (display-state: maximized) {
        body {
          background-color: red;
        }
      }
      @media (display-state: fullscreen) {
        body {
          background-color: blue;
        }
      }
    </style>
    <body></body>
  )HTML");

  // display-state: normal
  // Default is set in /third_party/blink/renderer/core/frame/settings.json5.
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(/*yellow*/ 255, 255, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyBackgroundColor()));

  Vector<std::pair<ui::mojom::blink::WindowShowState, Color>> test_cases = {
      {ui::mojom::blink::WindowShowState::kMinimized,
       Color::FromRGB(/*cyan*/ 0, 255, 255)},
      {ui::mojom::blink::WindowShowState::kMaximized,
       Color::FromRGB(/*red*/ 255, 0, 0)},
      {ui::mojom::blink::WindowShowState::kFullscreen,
       Color::FromRGB(/*blue*/ 0, 0, 255)}};

  for (const auto& [show_state, color] : test_cases) {
    GetFrame().GetSettings()->SetWindowShowState(show_state);
    UpdateAllLifecyclePhases();
    EXPECT_EQ(color,
              GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                  GetCSSPropertyBackgroundColor()));
  }
}

TEST_F(StyleEngineTest, MediaQueriesChangeResizable) {
  ScopedDesktopPWAsAdditionalWindowingControlsForTest scoped_feature(true);
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body {
        background-color: white;
      }
      @media (resizable: true) {
        body {
          background-color: yellow;
        }
      }
      @media (resizable: false) {
        body {
          background-color: cyan;
        }
      }
    </style>
    <body></body>
  )HTML");

  // resizable: true
  // Default is set in /third_party/blink/renderer/core/frame/settings.json5.
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(/*yellow*/ 255, 255, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyBackgroundColor()));

  // resizable: false
  GetFrame().GetSettings()->SetResizable(false);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(/*cyan*/ 0, 255, 255),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyBackgroundColor()));
}

TEST_F(StyleEngineTest, MediaQueriesChangeResizableBooleanContext) {
  ScopedDesktopPWAsAdditionalWindowingControlsForTest scoped_feature(true);
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body {
        background-color: white;
      }
      @media (resizable) {
        body {
          background-color: yellow;
        }
      }
      @media not (resizable) {
        body {
          background-color: cyan;
        }
      }
    </style>
    <body></body>
  )HTML");

  // resizable
  // Default is set in /third_party/blink/renderer/core/frame/settings.json5.
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(/*yellow*/ 255, 255, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyBackgroundColor()));

  // not resizable
  GetFrame().GetSettings()->SetResizable(false);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(/*cyan*/ 0, 255, 255),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyBackgroundColor()));
}

namespace {

class TestMediaQueryListListener : public MediaQueryListListener {
 public:
  void NotifyMediaQueryChanged() override { notified = true; }
  bool notified = false;
};

}  // namespace

TEST_F(StyleEngineTest, DynamicViewportUnitsInMediaQueryMatcher) {
  auto& matcher = GetDocument().GetMediaQueryMatcher();
  auto* listener = MakeGarbageCollected<TestMediaQueryListListener>();
  matcher.AddViewportListener(listener);

  // Note: SimulateFrame is responsible for eventually causing dispatch of
  // pending events to MediaQueryListListener.
  // See step 10.8 (call to CallMediaQueryListListeners) in
  // ScriptedAnimationController::ServiceScriptedAnimations.

  MediaQuerySet* mq_static = MediaQuerySet::Create(
      "(min-width: 50vh)", GetDocument().GetExecutionContext());
  ASSERT_TRUE(mq_static);
  matcher.Evaluate(mq_static);
  GetDocument().DynamicViewportUnitsChanged();
  SimulateFrame();
  EXPECT_FALSE(listener->notified);

  // Evaluating a media query with dv* units will mark the MediaQueryMatcher
  // as dependent on such units, hence we should see events when calling
  // DynamicViewportUnitsChanged after that.
  MediaQuerySet* mq_dynamic = MediaQuerySet::Create(
      "(min-width: 50dvh)", GetDocument().GetExecutionContext());
  ASSERT_TRUE(mq_dynamic);
  matcher.Evaluate(mq_dynamic);
  GetDocument().DynamicViewportUnitsChanged();
  SimulateFrame();
  EXPECT_TRUE(listener->notified);
}

class StyleEngineSimTest : public SimTest {
 protected:
  void CheckIFrameAWCPropertyVisibility(std::string_view unchanged_match,
                                        std::string_view changed_match,
                                        auto state_change_call);
};

TEST_F(StyleEngineSimTest, LoadedCascadeLayerOrderInvalidatesStyle) {
  constexpr Color kRed = Color::FromRGB(255, 0, 0);
  constexpr Color kGreen = Color::FromRGB(0, 128, 0);

  SimRequest main_resource("https://example.com/", "text/html");
  SimSubresourceRequest css_resource("https://example.com/order.css",
                                     "text/css");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <div id="order"></div>
    <style>
      @layer first { #target { color: green; } }
      @layer second { #target { color: red; } }
    </style>
    <div id="target"></div>
  )HTML");
  test::RunPendingTasks();
  Compositor().BeginFrame();

  Element* target = GetElementById("target");
  ASSERT_TRUE(target);
  ASSERT_TRUE(target->GetComputedStyle());
  ASSERT_EQ(kRed, target->GetComputedStyle()->VisitedDependentColor(
                      GetCSSPropertyColor()));

  GetElementById("order")->SetInnerHTMLWithoutTrustedTypes(
      "<link rel=stylesheet href=order.css>");
  test::RunPendingTasks();
  Compositor().BeginFrame();
  ASSERT_TRUE(target->GetComputedStyle());
  ASSERT_EQ(kRed, target->GetComputedStyle()->VisitedDependentColor(
                      GetCSSPropertyColor()));

  // Complete the earlier sheet only after the target has a computed style.
  css_resource.Complete("@layer second, first;");
  test::RunPendingTasks();
  Compositor().BeginFrame();

  ASSERT_TRUE(target->GetComputedStyle());
  EXPECT_EQ(kGreen, target->GetComputedStyle()->VisitedDependentColor(
                        GetCSSPropertyColor()));
}

TEST_F(StyleEngineSimTest, OwnerColorScheme) {
  SimRequest main_resource("https://example.com", "text/html");
  SimRequest frame_resource("https://example.com/frame.html", "text/html");

  LoadURL("https://example.com");

  main_resource.Complete(R"HTML(
    <!doctype html>
    <style>
      iframe { color-scheme: dark }
    </style>
    <iframe id="frame" src="https://example.com/frame.html"></iframe>
  )HTML");

  frame_resource.Complete(R"HTML(
    <!doctype html>
    <p>Frame</p>
  )HTML");

  test::RunPendingTasks();
  Compositor().BeginFrame();

  auto* frame_element = To<HTMLIFrameElement>(GetElementById("frame"));
  auto* frame_document = frame_element->contentDocument();
  ASSERT_TRUE(frame_document);
  EXPECT_EQ(mojom::blink::ColorScheme::kDark,
            frame_document->GetStyleEngine().GetOwnerColorScheme());

  frame_element->SetInlineStyleProperty(CSSPropertyID::kColorScheme, "light");

  test::RunPendingTasks();
  Compositor().BeginFrame();
  EXPECT_EQ(mojom::blink::ColorScheme::kLight,
            frame_document->GetStyleEngine().GetOwnerColorScheme());
}

TEST_F(StyleEngineSimTest, OwnerColorSchemeBaseBackground) {
  SimRequest main_resource("https://example.com", "text/html");
  SimRequest dark_frame_resource("https://example.com/dark.html", "text/html");
  SimRequest light_frame_resource("https://example.com/light.html",
                                  "text/html");

  LoadURL("https://example.com");

  main_resource.Complete(R"HTML(
    <style>
      .dark { color-scheme: dark }
    </style>
    <iframe id="dark-frame" src="dark.html"></iframe>
    <iframe id="light-frame" src="light.html"></iframe>
  )HTML");

  dark_frame_resource.Complete(R"HTML(
    <!doctype html>
    <meta name=color-scheme content="dark">
    <p>Frame</p>
  )HTML");

  light_frame_resource.Complete(R"HTML(
    <!doctype html>
    <p>Frame</p>
  )HTML");

  test::RunPendingTasks();
  Compositor().BeginFrame();

  auto* dark_document =
      To<HTMLIFrameElement>(GetElementById("dark-frame"))->contentDocument();
  auto* light_document =
      To<HTMLIFrameElement>(GetElementById("light-frame"))->contentDocument();
  ASSERT_TRUE(dark_document);
  ASSERT_TRUE(light_document);

  EXPECT_TRUE(dark_document->View()->ShouldPaintBaseBackgroundColor());
  EXPECT_EQ(Color(0x12, 0x12, 0x12),
            dark_document->View()->BaseBackgroundColor());
  EXPECT_FALSE(light_document->View()->ShouldPaintBaseBackgroundColor());

  GetDocument().documentElement()->setAttribute(blink::html_names::kClassAttr,
                                                AtomicString("dark"));

  test::RunPendingTasks();
  Compositor().BeginFrame();

  EXPECT_FALSE(dark_document->View()->ShouldPaintBaseBackgroundColor());
  EXPECT_TRUE(light_document->View()->ShouldPaintBaseBackgroundColor());
  EXPECT_EQ(Color::kWhite, light_document->View()->BaseBackgroundColor());
}

TEST_F(StyleEngineSimTest, ColorSchemeBaseBackgroundWhileRenderBlocking) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest css_resource("https://example.com/slow.css",
                                     "text/css");

  LoadURL("https://example.com");

  main_resource.Write(R"HTML(
    <!doctype html>
    <meta name="color-scheme" content="dark">
    <link rel="stylesheet" href="slow.css">
    Some content
  )HTML");

  css_resource.Start();
  test::RunPendingTasks();

  // No rendering updates should have happened yet.
  ASSERT_TRUE(GetDocument().documentElement());
  ASSERT_FALSE(GetDocument().documentElement()->GetComputedStyle());
  EXPECT_TRUE(Compositor().DeferMainFrameUpdate());

  // The dark color-scheme meta should affect the canvas color.
  EXPECT_EQ(Color(0x12, 0x12, 0x12),
            GetDocument().View()->BaseBackgroundColor());

  main_resource.Finish();
  css_resource.Finish();
}

TEST_F(StyleEngineSimTest, AboutBlankPageRespectsDarkModeOnUserActionFeature) {
  // This test refers to AboutBlankPageRespectsDarkModeOnUserAction feature
  // flag.

  ScopedAboutBlankPageRespectsDarkModeOnUserActionForTest forced_scoped_feature(
      false);

  LoadURL("about:blank");
  ColorSchemeHelper color_scheme_helper(GetDocument());
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kDark);

  test::RunPendingTasks();
  Compositor().BeginFrame();

  EXPECT_EQ(Color::kWhite, GetDocument().View()->BaseBackgroundColor());
}

TEST_F(StyleEngineSimTest, AboutBlankPageRespectsUserPreferredColorScheme) {
  // This refers to opening about:blank likely via non-programmatic means.
  // We do this to apply DarkMode to newly opened tabs and user initiated
  // navigations directly to about:blank.
  // See: https://issues.chromium.org/issues/40190899.

  LoadURL("about:blank");
  ColorSchemeHelper color_scheme_helper(GetDocument());
  // Set preferred color scheme to light.
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kLight);
  test::RunPendingTasks();
  Compositor().BeginFrame();

  EXPECT_EQ(Color::kWhite, GetDocument().View()->BaseBackgroundColor());

  // Set preferred color scheme to dark.
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kDark);
  test::RunPendingTasks();
  Compositor().BeginFrame();

  EXPECT_EQ(Color(0x12, 0x12, 0x12),
            GetDocument().View()->BaseBackgroundColor());
}

TEST_F(StyleEngineSimTest, IFramePreferredColorScheme) {
  ColorSchemeHelper color_scheme_helper(GetDocument());
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kLight);

  SimRequest main_resource("https://example.com", "text/html");
  SimRequest frame_resource("https://example.com/frame.html", "text/html");

  LoadURL("https://example.com");

  main_resource.Complete(R"HTML(
    <!doctype html>
    <iframe id="frame" src="https://example.com/frame.html"></iframe>
  )HTML");

  frame_resource.Complete(R"HTML(
    <!doctype html>
    <style>
      @media (prefers-color-scheme: light) {
        body { background: lime; }
      }
      @media (prefers-color-scheme: dark) {
        body { background: green; }
      }
    </style>
  )HTML");

  test::RunPendingTasks();
  Compositor().BeginFrame();

  auto* frame_element = To<HTMLIFrameElement>(GetElementById("frame"));
  auto* frame_document = frame_element->contentDocument();
  ASSERT_TRUE(frame_document);
  EXPECT_EQ(mojom::blink::PreferredColorScheme::kLight,
            GetDocument().GetStyleEngine().GetPreferredColorScheme());
  EXPECT_EQ(mojom::blink::PreferredColorScheme::kLight,
            frame_document->GetStyleEngine().GetPreferredColorScheme());

  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kDark);
  test::RunPendingTasks();
  Compositor().BeginFrame();

  EXPECT_EQ(mojom::blink::PreferredColorScheme::kDark,
            GetDocument().GetStyleEngine().GetPreferredColorScheme());
  EXPECT_EQ(mojom::blink::PreferredColorScheme::kDark,
            frame_document->GetStyleEngine().GetPreferredColorScheme());
}

void StyleEngineSimTest::CheckIFrameAWCPropertyVisibility(
    std::string_view unchanged_match,
    std::string_view changed_match,
    auto state_change_call) {
  ScopedDesktopPWAsAdditionalWindowingControlsForTest scoped_feature(true);

  SimRequest main_resource("https://example.com", "text/html");
  SimRequest frame_resource("https://example.com/frame.html", "text/html");

  LoadURL("https://example.com");

  main_resource.Complete(Format(R"HTML(
    <!doctype html>
    <style>
      body {{ background-color: black; }}
      @media ({}) {{
        body {{ background-color: red; }}
      }}
      @media ({}) {{
        body {{ background-color: lime; }}
      }}
    </style>
    <iframe id="frame" src="https://example.com/frame.html"></iframe>
  )HTML",
                                unchanged_match, changed_match));

  frame_resource.Complete(Format(R"HTML(
    <!doctype html>
    <style>
      body {{ background-color: black; }}
      @media ({}) {{
        body {{ background-color: red; }}
      }}
      @media ({}) {{
        body {{ background-color: lime; }}
      }}
    </style>
  )HTML",
                                 unchanged_match, changed_match));

  test::RunPendingTasks();
  Compositor().BeginFrame();

  auto* frame_element = To<HTMLIFrameElement>(
      GetDocument().getElementById(AtomicString("frame")));
  auto* frame_document = frame_element->contentDocument();
  ASSERT_TRUE(frame_document);

  // Initial state.
  EXPECT_EQ(Color::FromRGB(/*red*/ 255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyBackgroundColor()));
  EXPECT_TRUE(GetDocument()
                  .domWindow()
                  ->matchMedia(Format("({})", unchanged_match))
                  ->matches());
  EXPECT_FALSE(GetDocument()
                   .domWindow()
                   ->matchMedia(Format("({})", changed_match))
                   ->matches());

  EXPECT_EQ(Color::FromRGB(/*red*/ 255, 0, 0),
            frame_document->body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyBackgroundColor()));
  EXPECT_TRUE(frame_document->domWindow()
                  ->matchMedia(Format("({})", unchanged_match))
                  ->matches());
  EXPECT_FALSE(frame_document->domWindow()
                   ->matchMedia(Format("({})", changed_match))
                   ->matches());

  Settings* settings = GetDocument().GetSettings();
  ASSERT_TRUE(settings);
  state_change_call(*settings);
  test::RunPendingTasks();
  Compositor().BeginFrame();

  // In top-level frame the call changed the state.
  EXPECT_EQ(Color::FromRGB(/*lime*/ 0, 255, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyBackgroundColor()));
  EXPECT_TRUE(GetDocument()
                  .domWindow()
                  ->matchMedia(Format("({})", changed_match))
                  ->matches());
  EXPECT_FALSE(GetDocument()
                   .domWindow()
                   ->matchMedia(Format("({})", unchanged_match))
                   ->matches());

  // In child frame the media query should yield the same value as it was
  // initially - the change should not be visible to prevent fingerprinting.
  EXPECT_EQ(Color::FromRGB(/*red*/ 255, 0, 0),
            frame_document->body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyBackgroundColor()));
  EXPECT_TRUE(frame_document->domWindow()
                  ->matchMedia(Format("({})", unchanged_match))
                  ->matches());
  EXPECT_FALSE(frame_document->domWindow()
                   ->matchMedia(Format("({})", changed_match))
                   ->matches());
}

TEST_F(StyleEngineSimTest, IFrameDisplayStateMaximizedVisibility) {
  CheckIFrameAWCPropertyVisibility(
      "display-state: normal", "display-state: maximized",
      [](Settings& settings) {
        settings.SetWindowShowState(
            ui::mojom::blink::WindowShowState::kMaximized);
      });
}

TEST_F(StyleEngineSimTest, IFrameDisplayStateMinimizedVisibility) {
  CheckIFrameAWCPropertyVisibility(
      "display-state: normal", "display-state: minimized",
      [](Settings& settings) {
        settings.SetWindowShowState(
            ui::mojom::blink::WindowShowState::kMinimized);
      });
}

TEST_F(StyleEngineSimTest, IFrameDisplayStateFullscreenVisibility) {
  CheckIFrameAWCPropertyVisibility(
      "display-state: normal", "display-state: fullscreen",
      [](Settings& settings) {
        settings.SetWindowShowState(
            ui::mojom::blink::WindowShowState::kFullscreen);
      });
}

TEST_F(StyleEngineSimTest, IFrameResizableVisibility) {
  CheckIFrameAWCPropertyVisibility(
      "resizable: true", "resizable: false",
      [](Settings& settings) { settings.SetResizable(false); });
}

TEST_F(StyleEngineContainerQueryTest,
       UpdateStyleAndLayoutTreeForSizeContainer) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .container {
        container-type: size;
        width: 100px;
        height: 100px;
      }
      @container (min-width: 200px) {
        .affected { background-color: green; }
      }
    </style>
    <div id="container1" class="container">
      <span class="affected"></span>
      <div id="container2" class="container affected">
        <span class="affected"></span>
        <span></span>
        <span class="affected"></span>
        <span><span class="affected"></span></span>
        <span class="affected"></span>
        <div style="display:none" class="affected">
          <span class="affected"></span>
        </div>
        <div style="display:none">
          <span class="affected"></span>
          <span class="affected"></span>
        </div>
      </div>
      <span></span>
      <div class="container">
        <span class="affected"></span>
        <span class="affected"></span>
      </div>
      <span class="container" style="display:inline-block">
        <span class="affected"></span>
      </span>
    </div>
  )HTML");

  UpdateAllLifecyclePhases();

  auto* container1 = GetElementById("container1");
  auto* container2 = GetElementById("container2");
  ASSERT_TRUE(container1);
  ASSERT_TRUE(container2);

  unsigned start_count = GetStyleEngine().StyleForElementCount();
  GetStyleEngine().UpdateStyleAndLayoutTreeForSizeContainer(
      *container1, LogicalSize(200, 100), kLogicalAxesBoth);

  // The first span.affected child and #container2
  EXPECT_EQ(2u, GetStyleEngine().StyleForElementCount() - start_count);

  start_count = GetStyleEngine().StyleForElementCount();
  GetStyleEngine().UpdateStyleAndLayoutTreeForSizeContainer(
      *container2, LogicalSize(200, 100), kLogicalAxesBoth);

  // Three direct span.affected children, and the two display:none elements.
  EXPECT_EQ(6u, GetStyleEngine().StyleForElementCount() - start_count);
}

TEST_F(StyleEngineContainerQueryTest,
       UpdateStyleAndLayoutTreeForContainerNameChange) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #container {
        container-type: size;
        width: 100px;
        height: 100px;
      }
      @container --foo (width = 100px) {
        .affected { background-color: green; }
      }
      .foo { container-name: --foo; }
    </style>
    <div id="container">
      <span class="affected"></span>
      <div>
        <span class="affected"></span>
        <span></span>
        <span></span>
        <span></span>
        <span></span>
        <span class="affected"></span>
        <span>
          <span></span>
          <span class="affected"></span></span>
          <span></span>
        </span>
      </div>
    </div>
  )HTML");

  UpdateAllLifecyclePhases();

  Element* container = GetElementById("container");
  ASSERT_TRUE(container);
  unsigned start_count = GetStyleEngine().StyleForElementCount();

  container->setAttribute(html_names::kClassAttr, AtomicString("foo"));
  UpdateAllLifecyclePhases();

  // Recalc the four  .affected elements + #container
  EXPECT_EQ(5u, GetStyleEngine().StyleForElementCount() - start_count);
}

TEST_F(StyleEngineContainerQueryTest, ContainerQueriesContainmentNotApplying) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .container {
        container-type: size;
        width: 100px;
        height: 100px;
      }
      @container (min-width: 200px) {
        .toggle { background-color: green; }
      }
    </style>
    <div id="container" class="container">

      <!-- None of the following should be affected by a change in the
           size of #container. -->
      <div class="container" style="display:contents">
        <span class="toggle"></span>
      </div>
      <span class="container">
        <span class="toggle"></span>
      </span>
      <rt class="container">
        <span class="toggle"></span>
      </rt>
      <div class="container" style="display:table">
        <span class="toggle"></span>
      </div>
      <div class="container" style="display:table-cell">
        <span class="toggle"></span>
      </div>
      <div class="container" style="display:table-row">
        <span class="toggle"></span>
      </div>
      <div class="container" style="display:table-row-group">
        <span class="toggle"></span>
      </div>

      <!-- This should be affected, however. -->
      <div class="toggle">Affected</div>
    </div>
  )HTML");

  UpdateAllLifecyclePhases();

  auto* container = GetElementById("container");
  ASSERT_TRUE(container);

  unsigned start_count = GetStyleEngine().StyleForElementCount();

  GetStyleEngine().UpdateStyleAndLayoutTreeForSizeContainer(
      *container, LogicalSize(200, 100), kLogicalAxesBoth);

  // Even though none of the inner containers are eligible for containment,
  // they are still containers for the purposes of evaluating container
  // queries. Hence, they should not be affected when the outer container
  // changes its size.
  EXPECT_EQ(1u, GetStyleEngine().StyleForElementCount() - start_count);
}

TEST_F(StyleEngineContainerQueryTest, PseudoElementContainerQueryRecalc) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #container {
        container-type: size;
        width: 100px;
        height: 100px;
      }
      @container (min-width: 200px) {
        #container::before { content: " " }
        span::before { content: " " }
      }
    </style>
    <div id="container">
      <span id="span"></span>
    </div>
  )HTML");

  UpdateAllLifecyclePhases();

  auto* container = GetElementById("container");
  auto* span = GetElementById("span");
  ASSERT_TRUE(container);
  ASSERT_TRUE(span);

  unsigned start_count = GetStyleEngine().StyleForElementCount();
  GetStyleEngine().UpdateStyleAndLayoutTreeForSizeContainer(
      *container, LogicalSize(200, 100), kLogicalAxesBoth);

  // The two ::before elements + #span.
  EXPECT_EQ(3u, GetStyleEngine().StyleForElementCount() - start_count);
}

TEST_F(StyleEngineContainerQueryTest, MarkStyleDirtyFromContainerRecalc) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #container {
        container-type: size;
        width: 100px;
        height: 100px;
      }
      @container (min-width: 200px) {
        #input { background-color: green; }
      }
    </style>
    <div id="container">
      <input id="input" type="text">
    </div>
  )HTML");

  UpdateAllLifecyclePhases();

  auto* container = GetElementById("container");
  auto* input = GetElementById("input");
  ASSERT_TRUE(container);
  ASSERT_TRUE(IsA<HTMLInputElement>(input));
  auto* inner_editor = To<HTMLInputElement>(*input).InnerEditorElement();
  ASSERT_TRUE(inner_editor);

  const ComputedStyle* old_inner_style = inner_editor->GetComputedStyle();
  EXPECT_TRUE(old_inner_style);

  unsigned start_count = GetStyleEngine().StyleForElementCount();
  GetStyleEngine().UpdateStyleAndLayoutTreeForSizeContainer(
      *container, LogicalSize(200, 100), kLogicalAxesBoth);

  // Input elements mark their InnerEditorElement() style-dirty when they are
  // recalculated. That means the UpdateStyleAndLayoutTreeForSizeContainer()
  // call above will involve marking ChildNeedsStyleRecalc all the way up to the
  // documentElement. Check that we don't leave anything dirty.
  EXPECT_FALSE(GetDocument().NeedsLayoutTreeUpdate());
  EXPECT_FALSE(GetDocument().documentElement()->ChildNeedsStyleRecalc());

  // The input element is recalculated. The inner editor element isn't counted
  // because we don't do normal style resolution to create the ComputedStyle for
  // it, but check that we have a new ComputedStyle object for it.
  EXPECT_EQ(1u, GetStyleEngine().StyleForElementCount() - start_count);

  const ComputedStyle* new_inner_style = inner_editor->GetComputedStyle();
  EXPECT_TRUE(new_inner_style);
  EXPECT_NE(old_inner_style, new_inner_style);
}

TEST_F(StyleEngineContainerQueryTest,
       UpdateStyleAndLayoutTreeWithoutLayoutDependency) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .toggle { width: 200px; }
    </style>
    <div id=a></div>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(GetDocument().View()->NeedsLayout());

  Element* a = GetElementById("a");
  ASSERT_TRUE(a);
  a->classList().Add(AtomicString("toggle"));

  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_TRUE(GetDocument().View()->NeedsLayout())
      << "No layout if style does not depend on layout";
}

TEST_F(StyleEngineContainerQueryTest,
       UpdateStyleAndLayoutTreeWithLayoutDependency) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #container {
        container-type: inline-size;
      }
      #container.toggle {
        width: 200px;
      }

      @container (min-width: 200px) {
        #a { z-index: 2; }
      }
    </style>
    <main id=container>
      <div id=a></div>
    </main>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(GetDocument().View()->NeedsLayout());

  Element* container = GetElementById("container");
  ASSERT_TRUE(container);
  container->classList().Add(AtomicString("toggle"));

  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_FALSE(GetDocument().View()->NeedsLayout())
      << "Layout should happen as part of UpdateStyleAndLayoutTree";

  Element* a = GetElementById("a");
  ASSERT_TRUE(a);
  EXPECT_EQ(2, a->ComputedStyleRef().ZIndex());
}

// https://crbug.com/1343570
TEST_F(StyleEngineContainerQueryTest,
       UpdateStyleAndLayoutTreeWithUpgradeInDisplayNone) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #container {
        container-type: inline-size;
      }
      #container.toggle {
        --x:1;
      }
      #a {
        display: none;
      }
      /* Intentionally no @container rule. */
    </style>
    <main id=container>
      <div id=a></div>
    </main>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(GetDocument().View()->NeedsLayout());
  EXPECT_FALSE(GetStyleEngine().StyleAffectedByLayout());

  Element* container = GetElementById("container");
  Element* a = GetElementById("a");
  ASSERT_TRUE(container);
  ASSERT_TRUE(a);

  EXPECT_FALSE(GetDocument().View()->NeedsLayout());
  EXPECT_FALSE(GetDocument().NeedsLayoutTreeUpdateForNode(*a));
  EXPECT_FALSE(GetStyleEngine().StyleAffectedByLayout());

  // Mutate DOM to invalidate style recalc.
  container->classList().Add(AtomicString("toggle"));
  EXPECT_EQ(Document::StyleAndLayoutTreeUpdate::kAnalyzed,
            GetDocument().CalculateStyleAndLayoutTreeUpdate());

  // Pretend something needs layout.
  GetDocument().View()->SetNeedsLayout();
  EXPECT_TRUE(GetDocument().View()->NeedsLayout());
  EXPECT_TRUE(GetDocument().NeedsLayoutTreeUpdateForNode(*a));

  // Even though style doesn't depend on layout in this case, we still need to
  // do a layout upgrade for elements that are 1) in display:none, and 2)
  // inside a container query container.
  //
  // See implementation of `ElementLayoutUpgrade::ShouldUpgrade` for more
  // information.
  GetDocument().UpdateStyleAndLayoutTreeForElement(a,
                                                   DocumentUpdateReason::kTest);
  EXPECT_FALSE(GetStyleEngine().StyleAffectedByLayout());
  EXPECT_FALSE(GetDocument().View()->NeedsLayout());
  EXPECT_FALSE(GetDocument().NeedsLayoutTreeUpdateForNode(*a));
}

TEST_F(StyleEngineTest, UpdateStyleAndLayoutTreeWithAnchorQuery) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #anchored {
        position: absolute;
        left: anchor(--a left, 42px);
      }
      #anchored.toggle {
        left: anchor(--a left, 84px);
      }

      #inner { left: inherit; }
    </style>
    <main id=anchored>
      <div id=inner></div>
    </main>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(GetDocument().View()->NeedsLayout());

  Element* anchored = GetElementById("anchored");
  ASSERT_TRUE(anchored);
  anchored->classList().Add(AtomicString("toggle"));

  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_FALSE(GetDocument().View()->NeedsLayout())
      << "Layout should happen as part of UpdateStyleAndLayoutTree";

  Element* inner = GetElementById("inner");
  ASSERT_TRUE(inner);
  EXPECT_EQ("84px", ComputedValue(inner, "left")->CssText());
}

TEST_F(StyleEngineTest, UpdateStyleAndLayoutTreeForElementWithAnchorQuery) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #anchored {
        position: absolute;
        left: anchor(--a left, 42px);
      }
      #anchored.toggle {
        left: anchor(--a left, 84px);
      }

      #inner { left: inherit; }
    </style>
    <main id=anchored>
      <div id=inner></div>
    </main>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(GetDocument().View()->NeedsLayout());

  Element* anchored = GetElementById("anchored");
  ASSERT_TRUE(anchored);
  anchored->classList().Add(AtomicString("toggle"));

  Element* inner = GetElementById("inner");
  ASSERT_TRUE(inner);

  GetDocument().UpdateStyleAndLayoutTreeForElement(inner,
                                                   DocumentUpdateReason::kTest);
  EXPECT_FALSE(GetDocument().View()->NeedsLayout())
      << "Layout should happen as part of UpdateStyleAndLayoutTreeForElement";

  EXPECT_EQ("84px", ComputedValue(inner, "left")->CssText());
}

TEST_F(StyleEngineTest, AnchorQueryComputed) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #anchor {
        anchor-name: --a;
        position: absolute;
        width: 100px;
        height: 100px;
        left: 200px;
        top: 300px;
      }
      #anchored {
        position: absolute;
        width: anchor-size(--a width);
        height: anchor-size(--unknown height, 42px);
        left: anchor(--a right);
        top: anchor(--a bottom);
      }
    </style>
    <div id=anchor>Anchor</div>
    <div id=anchored>Anchored</div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* anchored = GetElementById("anchored");
  ASSERT_TRUE(anchored);

  EXPECT_EQ("300px", ComputedValue(anchored, "left")->CssText());
  EXPECT_EQ("400px", ComputedValue(anchored, "top")->CssText());
  EXPECT_EQ("100px", ComputedValue(anchored, "width")->CssText());
  EXPECT_EQ("42px", ComputedValue(anchored, "height")->CssText());
}

TEST_F(StyleEngineTest, AnchorQueryComputedChild) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #anchor {
        anchor-name: --a;
        position: absolute;
        width: 100px;
        height: 100px;
        left: 200px;
        top: 300px;
      }
      #anchored {
        position: absolute;
        width: anchor-size(--a width);
        height: width: anchor-size(--a height);
      }
      #child {
        width: anchor-size(--a width, 42px);
        height: inherit;
      }
    </style>
    <div id=anchor>Anchor</div>
    <div id=anchored>
      <div id=child>Child</div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* child = GetElementById("child");
  ASSERT_TRUE(child);

  // Non-absolutely positioned child may not evaluate queries.
  EXPECT_EQ("42px", ComputedValue(child, "width")->CssText());
}

TEST_F(StyleEngineTest, VideoControlsReject) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <video controls></video>
    <div id="target"></div>
  )HTML");
  UpdateAllLifecyclePhases();

  StyleEngine& engine = GetStyleEngine();
  // Even if the Stats() were already enabled, the following resets it to 0.
  engine.SetStatsEnabled(true);

  StyleResolverStats* stats = engine.Stats();
  ASSERT_TRUE(stats);
  EXPECT_EQ(0u, stats->rules_fast_rejected);
  EXPECT_EQ(0u, stats->rules_rejected);

  Element* target = GetElementById("target");
  ASSERT_TRUE(target);
  target->SetInlineStyleProperty(CSSPropertyID::kColor, "green");

  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
  GetStyleEngine().RecalcStyle();

  // There should be no UA rules for a div to reject
  EXPECT_EQ(0u, stats->rules_fast_rejected);
  EXPECT_EQ(0u, stats->rules_rejected);
}

TEST_F(StyleEngineTest, IndependentInheritWithCustomProperties) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #wrapper { --fg: green; }
      #target { color: var(--fg); }
    </style>
    <div id="wrapper">
      <div id="target"></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhases();

  Element* wrapper = GetElementById("wrapper");
  Element* target = GetElementById("target");
  ASSERT_TRUE(wrapper);
  ASSERT_TRUE(target);

  unsigned before_count = GetStyleEngine().StyleForElementCount();
  wrapper->SetBooleanAttribute(html_names::kInertAttr, true);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(1u, GetStyleEngine().StyleForElementCount() - before_count);
  EXPECT_TRUE(target->ComputedStyleRef().IsInert());

  before_count = GetStyleEngine().StyleForElementCount();
  wrapper->setAttribute(html_names::kStyleAttr, AtomicString("--fg: blue"));
  UpdateAllLifecyclePhases();
  EXPECT_EQ(2u, GetStyleEngine().StyleForElementCount() - before_count);
}

TEST_F(StyleEngineTest, FastRejectForHostChild) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .notfound span {
        color: pink;
      }
    </style>
    <div id="host">
      <span id="slotted"></span>
    </div>
  )HTML");

  Element* host = GetElementById("host");
  ASSERT_TRUE(host);
  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <slot></slot>
  )HTML");
  UpdateAllLifecyclePhases();

  StyleEngine& engine = GetStyleEngine();
  // Even if the Stats() were already enabled, the following resets it to 0.
  engine.SetStatsEnabled(true);

  StyleResolverStats* stats = engine.Stats();
  ASSERT_TRUE(stats);
  EXPECT_EQ(0u, stats->rules_fast_rejected);

  Element* span = GetElementById("slotted");
  ASSERT_TRUE(span);
  span->SetInlineStyleProperty(CSSPropertyID::kColor, "green");

  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
  GetStyleEngine().RecalcStyle();

  // Should fast reject ".notfound span"
  EXPECT_EQ(1u, stats->rules_fast_rejected);
}

TEST_F(StyleEngineTest, RejectSlottedSelector) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id="host">
      <span id="slotted"></span>
    </div>
  )HTML");

  Element* host = GetElementById("host");
  ASSERT_TRUE(host);
  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .notfound ::slotted(span) {
        color: pink;
      }
    </style>
    <slot></slot>
  )HTML");
  UpdateAllLifecyclePhases();

  StyleEngine& engine = GetStyleEngine();
  // Even if the Stats() were already enabled, the following resets it to 0.
  engine.SetStatsEnabled(true);

  StyleResolverStats* stats = engine.Stats();
  ASSERT_TRUE(stats);
  EXPECT_EQ(0u, stats->rules_fast_rejected);

  Element* span = GetElementById("slotted");
  ASSERT_TRUE(span);
  span->SetInlineStyleProperty(CSSPropertyID::kColor, "green");

  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
  GetStyleEngine().RecalcStyle();

  // Should fast reject ".notfound ::slotted(span)"
  EXPECT_EQ(1u, stats->rules_fast_rejected);
}

TEST_F(StyleEngineTest, FastRejectForNesting) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .notfound {
        & span {
          color: pink;
        }
      }
    </style>
    <div>
      <span id="child">not pink</span>
    </div>
  )HTML");

  UpdateAllLifecyclePhases();

  StyleEngine& engine = GetStyleEngine();
  // Even if the Stats() were already enabled, the following resets it to 0.
  engine.SetStatsEnabled(true);

  StyleResolverStats* stats = engine.Stats();
  ASSERT_TRUE(stats);
  EXPECT_EQ(0u, stats->rules_fast_rejected);

  Element* span = GetElementById("child");
  ASSERT_TRUE(span);
  span->SetInlineStyleProperty(CSSPropertyID::kColor, "green");

  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
  GetStyleEngine().RecalcStyle();

  // Should fast reject "& span"
  EXPECT_EQ(1u, stats->rules_fast_rejected);
}

TEST_F(StyleEngineTest, FastRejectForComplexSingleIs) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      :is(#parent .notfound) > span {
        color: pink;
      }
    </style>
    <div id="parent">
      <span id="child">not pink</span>
    </div>
  )HTML");

  UpdateAllLifecyclePhases();

  StyleEngine& engine = GetStyleEngine();
  // Even if the Stats() were already enabled, the following resets it to 0.
  engine.SetStatsEnabled(true);

  StyleResolverStats* stats = engine.Stats();
  ASSERT_TRUE(stats);
  EXPECT_EQ(0u, stats->rules_fast_rejected);

  Element* span = GetElementById("child");
  ASSERT_TRUE(span);
  span->SetInlineStyleProperty(CSSPropertyID::kColor, "green");

  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
  GetStyleEngine().RecalcStyle();

  // Should fast reject ":is(#parent .notfound) > span", even though it is not
  // the same as "#parent .notfound > span".
  EXPECT_EQ(1u, stats->rules_fast_rejected);
}

TEST_F(StyleEngineTest, NoFastRejectForMultipleIs) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      :is(#foo, #bar) span {
        color: pink;
      }
    </style>
    <div id="parent">
      <span id="child">not pink</span>
    </div>
  )HTML");

  UpdateAllLifecyclePhases();

  StyleEngine& engine = GetStyleEngine();
  // Even if the Stats() were already enabled, the following resets it to 0.
  engine.SetStatsEnabled(true);

  StyleResolverStats* stats = engine.Stats();
  ASSERT_TRUE(stats);
  EXPECT_EQ(0u, stats->rules_fast_rejected);

  Element* span = GetElementById("child");
  ASSERT_TRUE(span);
  span->SetInlineStyleProperty(CSSPropertyID::kColor, "green");

  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
  GetStyleEngine().RecalcStyle();

  // Should not try to fast reject due to the (multiple-element) selector list.
  EXPECT_EQ(0u, stats->rules_fast_rejected);
}

TEST_F(StyleEngineTest, ScrollbarPartPseudoDoesNotMatchElement) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .parent ::-webkit-scrollbar-button { background-color: red; }
      .parent ::-webkit-scrollbar-corner { background-color: red; }
      .parent ::-webkit-scrollbar-thumb { background-color: red; }
      .parent ::-webkit-scrollbar-track { background-color: red; }
      .parent ::-webkit-scrollbar-track-piece { background-color: red; }
    </style>
    <div class="parent">
      <div class="child"></div>
    </div>
  )HTML");

  UpdateAllLifecyclePhases();

  StyleEngine& engine = GetStyleEngine();
  // Even if the Stats() were already enabled, the following resets it to 0.
  engine.SetStatsEnabled(true);

  StyleResolverStats* stats = engine.Stats();
  ASSERT_TRUE(stats);
  EXPECT_EQ(0u, stats->rules_matched);

  Element* div = GetDocument().QuerySelector(AtomicString(".child"));
  ASSERT_TRUE(div);
  div->SetInlineStyleProperty(CSSPropertyID::kColor, "green");

  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
  GetStyleEngine().RecalcStyle();

  // We have two UA rule for <div> that match:
  //  div { display: block; }
  //  div { unicode-bidi: isolate; }
  EXPECT_EQ(stats->rules_matched, 2u);
}

TEST_F(StyleEngineTest, AudioUAStyleNameSpace) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <audio id="html-audio"></audio>
  )HTML");
  Element* html_audio = GetElementById("html-audio");
  Element* audio =
      GetDocument().createElementNS(AtomicString("http://dummyns"),
                                    AtomicString("audio"), ASSERT_NO_EXCEPTION);
  GetDocument().body()->appendChild(audio);
  UpdateAllLifecyclePhases();

  // display:none UA rule for audio element should not apply outside html.
  EXPECT_TRUE(audio->GetComputedStyle());
  EXPECT_FALSE(html_audio->GetComputedStyle());

  gfx::SizeF page_size(400, 400);
  GetDocument().GetFrame()->StartPrinting(WebPrintParams(page_size));

  // Also for printing.
  EXPECT_TRUE(audio->GetComputedStyle());
  EXPECT_FALSE(html_audio->GetComputedStyle());
}

TEST_F(StyleEngineTest, TargetTextUseCount) {
  ClearUseCounter(WebFeature::kCSSSelectorTargetText);
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #nevermatch::target-text { background-color: pink }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSSelectorTargetText));
  ClearUseCounter(WebFeature::kCSSSelectorTargetText);

  // Count ::target-text if we would have matched if the page was loaded with a
  // text fragment url.
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      div::target-text { background-color: pink }
    </style>
    <div></div>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSSelectorTargetText));
  ClearUseCounter(WebFeature::kCSSSelectorTargetText);
}

TEST_F(StyleEngineTest, NonDirtyStyleRecalcRoot) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id="host">
      <span id="slotted"></span>
    </div>
  )HTML");

  auto* host = GetElementById("host");
  auto* slotted = GetElementById("slotted");

  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes("<slot></slot>");
  UpdateAllLifecyclePhases();

  slotted->remove();
  GetDocument().body()->appendChild(slotted);
  host->remove();
  auto* recalc_root = GetStyleRecalcRoot();
  EXPECT_EQ(recalc_root, &GetDocument());
  EXPECT_TRUE(GetDocument().documentElement()->ChildNeedsStyleRecalc());
}

TEST_F(StyleEngineTest, AtCounterStyleUseCounter) {
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSAtRuleCounterStyle));

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<style>@counter-style foo {}</style>");
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSAtRuleCounterStyle));
}

TEST_F(StyleEngineTest, AtContainerUseCount) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body { --x: No @container rule here; }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kCSSAtRuleContainer));

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @container (width > 0px) {
        body { --x: Hello world; }
      }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kCSSAtRuleContainer));
}

TEST_F(StyleEngineTest, StyleQueryUseCount) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @container (width = 200px) {
        body { background: red; }
      }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kCSSAtRuleContainer));
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kCSSStyleContainerQuery));

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @container ((width > 0px) and style(--foo: bar)) {
        body { background: lime; }
      }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kCSSAtRuleContainer));
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kCSSStyleContainerQuery));
}

TEST_F(StyleEngineTest, NestingUseCount) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body { --x: No @nest or & rule here; }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kCSSNesting));

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body {
        & .foo { color: fuchsia; }
      }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kCSSNesting));
}

TEST_F(StyleEngineTest, NestingUseCountUnsupportedDeclaration) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body { unsupported: 100px; }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kCSSNesting));
}

TEST_F(StyleEngineTest, NestingUseCountSupportedDeclaration) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body { width: 100px; }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kCSSNesting));
}

TEST_F(StyleEngineTest, NestingUseCountDimensionToken) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body { 500px: 300px; }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kCSSNesting));
}

TEST_F(StyleEngineTest, NestingUseCountInvalidSelector) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body { & !!! { color: fuchsia; } }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kCSSNesting));
}

TEST_F(StyleEngineTest, NestingUseCountUnknownAtRule) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body {
        @unsupported {
          color: fuchsia;
        }
      }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kCSSNesting));
}

TEST_F(StyleEngineTest, NestingUseCountAtRule) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body {
        @media {
          color: fuchsia;
        }
      }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kCSSNesting));
}

TEST_F(StyleEngineTest, NestingUseCountNotStartingWithAmpersand) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body { --x: No @nest rule or & here; }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kCSSNesting));

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      body {
        .foo & { color: lemonchiffon; }
      }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kCSSNesting));
}

TEST_F(StyleEngineTest, UseCounter_CSSPseudoParentInScope) {
  // & in @scope should trigger the counter.
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @scope {
        & { color: green; }
      }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSPseudoParentInScope));
  ClearUseCounter(WebFeature::kCSSPseudoParentInScope);

  // & in @scope with a selector should trigger the counter.
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @scope (.foo) {
        & { color: green; }
      }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSPseudoParentInScope));
  ClearUseCounter(WebFeature::kCSSPseudoParentInScope);

  // & not in @scope should not trigger the counter.
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      div {
        & { color: green; }
      }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSPseudoParentInScope));
  ClearUseCounter(WebFeature::kCSSPseudoParentInScope);

  // No & in @scope should not trigger the counter.
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @scope {
        div { color: green; }
      }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSPseudoParentInScope));
  ClearUseCounter(WebFeature::kCSSPseudoParentInScope);

  // & in a nested rule inside @scope should not trigger the counter,
  // as it's not a direct child of the @scope rule.
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @scope {
        div {
          & { color: green; }
        }
      }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSPseudoParentInScope));
  ClearUseCounter(WebFeature::kCSSPseudoParentInScope);

  // Complex selector with & in @scope should trigger the counter.
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @scope {
        .foo, &:hover { color: green; }
      }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSPseudoParentInScope));
  ClearUseCounter(WebFeature::kCSSPseudoParentInScope);

  // & in :is() should trigger the counter.
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @scope {
        .foo, :is(&) { color: green; }
      }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSPseudoParentInScope));
  ClearUseCounter(WebFeature::kCSSPseudoParentInScope);
}

TEST_F(StyleEngineTest, SystemFontsObeyDefaultFontSize) {
  // <input> get assigned "font: -webkit-small-control" in the UA sheet.
  Element* body = GetDocument().body();
  body->SetInnerHTMLWithoutTrustedTypes("<input>");
  Element* input = GetDocument().QuerySelector(AtomicString("input"));

  // Test the standard font sizes that can be chosen in chrome://settings/
  for (int fontSize : {9, 12, 16, 20, 24}) {
    GetDocument().GetSettings()->SetDefaultFontSize(fontSize);
    UpdateAllLifecyclePhases();
    EXPECT_EQ(fontSize, body->GetComputedStyle()->FontSize());
    EXPECT_EQ(fontSize - 3, input->GetComputedStyle()->FontSize());
  }

  // Now test degenerate cases
  GetDocument().GetSettings()->SetDefaultFontSize(-1);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(1, body->GetComputedStyle()->FontSize());
  EXPECT_EQ(1, input->GetComputedStyle()->FontSize());

  GetDocument().GetSettings()->SetDefaultFontSize(0);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(1, body->GetComputedStyle()->FontSize());
  EXPECT_EQ(13, input->GetComputedStyle()->FontSize());

  GetDocument().GetSettings()->SetDefaultFontSize(1);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(1, body->GetComputedStyle()->FontSize());
  EXPECT_EQ(1, input->GetComputedStyle()->FontSize());

  GetDocument().GetSettings()->SetDefaultFontSize(2);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(2, body->GetComputedStyle()->FontSize());
  EXPECT_EQ(2, input->GetComputedStyle()->FontSize());

  GetDocument().GetSettings()->SetDefaultFontSize(3);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(3, body->GetComputedStyle()->FontSize());
  EXPECT_EQ(0, input->GetComputedStyle()->FontSize());

  GetDocument().GetSettings()->SetDefaultFontSize(12345);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(10000, body->GetComputedStyle()->FontSize());
  EXPECT_EQ(10000, input->GetComputedStyle()->FontSize());
}

// Minimum font size changes must apply whether or not the body style changes.
TEST_F(StyleEngineTest, MinimumFontSizeChange) {
  GetDocument().GetSettings()->SetDefaultFontSize(16);
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      R"HTML(<span style="font-size: 0.75rem"></span>)HTML");
  UpdateAllLifecyclePhases();

  Element* span = GetDocument().QuerySelector(AtomicString("span"));
  ASSERT_TRUE(span);
  EXPECT_EQ(12, span->GetComputedStyle()->FontSize());

  GetDocument().GetSettings()->SetMinimumFontSize(14);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(14, span->GetComputedStyle()->FontSize());

  GetDocument().GetSettings()->SetMinimumFontSize(0);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(12, span->GetComputedStyle()->FontSize());

  GetDocument().GetSettings()->SetMinimumFontSize(20);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(20, span->GetComputedStyle()->FontSize());
}

// Same as above, with em since the logical minimum skips rem.
TEST_F(StyleEngineTest, MinimumLogicalFontSizeChange) {
  GetDocument().GetSettings()->SetDefaultFontSize(16);
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      R"HTML(<span style="font-size: 0.75em"></span>)HTML");
  UpdateAllLifecyclePhases();

  Element* span = GetDocument().QuerySelector(AtomicString("span"));
  ASSERT_TRUE(span);
  EXPECT_EQ(12, span->GetComputedStyle()->FontSize());

  GetDocument().GetSettings()->SetMinimumLogicalFontSize(14);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(14, span->GetComputedStyle()->FontSize());

  GetDocument().GetSettings()->SetMinimumLogicalFontSize(0);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(12, span->GetComputedStyle()->FontSize());

  GetDocument().GetSettings()->SetMinimumLogicalFontSize(20);
  UpdateAllLifecyclePhases();
  EXPECT_EQ(20, span->GetComputedStyle()->FontSize());
}

TEST_F(StyleEngineTest, CascadeLayersInOriginsAndTreeScopes) {
  // Verifies that user layers and author layers in each tree scope are managed
  // separately. Each have their own layer ordering.

  auto* user_sheet = MakeGarbageCollected<StyleSheetContents>(
      MakeGarbageCollected<CSSParserContext>(GetDocument()));
  user_sheet->ParseString("@layer foo, bar;");
  StyleSheetKey user_key("user_layers");
  GetStyleEngine().InjectSheet(user_key, user_sheet, WebCssOrigin::kUser);

  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      @layer bar, foo;
    </style>
    <div id="host">
      <template shadowrootmode="open">
        <style>
          @layer foo, bar, foo.baz;
        </style>
      </template>
    </div>
  )HTML");

  UpdateAllLifecyclePhases();

  // User layer order: foo, bar, (implicit outer layer)
  auto* user_layer_map = GetStyleEngine().GetUserCascadeLayerMap();
  ASSERT_TRUE(user_layer_map);

  const CascadeLayer& user_outer_layer =
      user_sheet->GetRuleSet().CascadeLayers();
  EXPECT_EQ("", user_outer_layer.GetName());
  EXPECT_EQ(CascadeLayerMap::kImplicitOuterLayerOrder,
            user_layer_map->GetLayerOrder(user_outer_layer));

  const CascadeLayer& user_foo = *user_outer_layer.GetDirectSubLayers()[0];
  EXPECT_EQ("foo", user_foo.GetName());
  EXPECT_EQ(0u, user_layer_map->GetLayerOrder(user_foo));

  const CascadeLayer& user_bar = *user_outer_layer.GetDirectSubLayers()[1];
  EXPECT_EQ("bar", user_bar.GetName());
  EXPECT_EQ(1u, user_layer_map->GetLayerOrder(user_bar));

  // Document scope author layer order: bar, foo, (implicit outer layer)
  auto* document_layer_map =
      GetDocument().GetScopedStyleResolver()->GetCascadeLayerMap();
  ASSERT_TRUE(document_layer_map);

  const CascadeLayer& document_outer_layer =
      To<HTMLStyleElement>(GetDocument().QuerySelector(AtomicString("style")))
          ->sheet()
          ->Contents()
          ->GetRuleSet()
          .CascadeLayers();
  EXPECT_EQ("", document_outer_layer.GetName());
  EXPECT_EQ(CascadeLayerMap::kImplicitOuterLayerOrder,
            document_layer_map->GetLayerOrder(document_outer_layer));

  const CascadeLayer& document_bar =
      *document_outer_layer.GetDirectSubLayers()[0];
  EXPECT_EQ("bar", document_bar.GetName());
  EXPECT_EQ(0u, document_layer_map->GetLayerOrder(document_bar));

  const CascadeLayer& document_foo =
      *document_outer_layer.GetDirectSubLayers()[1];
  EXPECT_EQ("foo", document_foo.GetName());
  EXPECT_EQ(1u, document_layer_map->GetLayerOrder(document_foo));

  // Shadow scope author layer order: foo.baz, foo, bar, (implicit outer layer)
  ShadowRoot* shadow = GetElementById("host")->GetShadowRoot();
  auto* shadow_layer_map =
      shadow->GetScopedStyleResolver()->GetCascadeLayerMap();
  ASSERT_TRUE(shadow_layer_map);

  const CascadeLayer& shadow_outer_layer =
      To<HTMLStyleElement>(shadow->QuerySelector(AtomicString("style")))
          ->sheet()
          ->Contents()
          ->GetRuleSet()
          .CascadeLayers();
  EXPECT_EQ("", shadow_outer_layer.GetName());
  EXPECT_EQ(CascadeLayerMap::kImplicitOuterLayerOrder,
            shadow_layer_map->GetLayerOrder(shadow_outer_layer));

  const CascadeLayer& shadow_foo = *shadow_outer_layer.GetDirectSubLayers()[0];
  EXPECT_EQ("foo", shadow_foo.GetName());
  EXPECT_EQ(1u, shadow_layer_map->GetLayerOrder(shadow_foo));

  const CascadeLayer& shadow_foo_baz = *shadow_foo.GetDirectSubLayers()[0];
  EXPECT_EQ("baz", shadow_foo_baz.GetName());
  EXPECT_EQ(0u, shadow_layer_map->GetLayerOrder(shadow_foo_baz));

  const CascadeLayer& shadow_bar = *shadow_outer_layer.GetDirectSubLayers()[1];
  EXPECT_EQ("bar", shadow_bar.GetName());
  EXPECT_EQ(2u, shadow_layer_map->GetLayerOrder(shadow_bar));
}

TEST_F(StyleEngineTest, CascadeLayersFromMultipleSheets) {
  // The layer ordering in sheet2 is different from the final ordering.
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style id="sheet1">
      @layer foo, bar;
    </style>
    <style id="sheet2">
      @layer baz, bar.qux, foo.quux;
    </style>
  )HTML");

  UpdateAllLifecyclePhases();

  // Final layer ordering:
  // foo.quux, foo, bar.qux, bar, baz, (implicit outer layer)
  auto* layer_map =
      GetDocument().GetScopedStyleResolver()->GetCascadeLayerMap();
  ASSERT_TRUE(layer_map);

  const CascadeLayer& sheet1_outer_layer =
      To<HTMLStyleElement>(GetElementById("sheet1"))
          ->sheet()
          ->Contents()
          ->GetRuleSet()
          .CascadeLayers();
  EXPECT_EQ("", sheet1_outer_layer.GetName());
  EXPECT_EQ(CascadeLayerMap::kImplicitOuterLayerOrder,
            layer_map->GetLayerOrder(sheet1_outer_layer));

  const CascadeLayer& sheet1_foo = *sheet1_outer_layer.GetDirectSubLayers()[0];
  EXPECT_EQ("foo", sheet1_foo.GetName());
  EXPECT_EQ(1u, layer_map->GetLayerOrder(sheet1_foo));

  const CascadeLayer& sheet1_bar = *sheet1_outer_layer.GetDirectSubLayers()[1];
  EXPECT_EQ("bar", sheet1_bar.GetName());
  EXPECT_EQ(3u, layer_map->GetLayerOrder(sheet1_bar));

  const CascadeLayer& sheet2_outer_layer =
      To<HTMLStyleElement>(GetElementById("sheet2"))
          ->sheet()
          ->Contents()
          ->GetRuleSet()
          .CascadeLayers();
  EXPECT_EQ("", sheet2_outer_layer.GetName());
  EXPECT_EQ(CascadeLayerMap::kImplicitOuterLayerOrder,
            layer_map->GetLayerOrder(sheet2_outer_layer));

  const CascadeLayer& sheet2_baz = *sheet2_outer_layer.GetDirectSubLayers()[0];
  EXPECT_EQ("baz", sheet2_baz.GetName());
  EXPECT_EQ(4u, layer_map->GetLayerOrder(sheet2_baz));

  const CascadeLayer& sheet2_bar = *sheet2_outer_layer.GetDirectSubLayers()[1];
  EXPECT_EQ("bar", sheet2_bar.GetName());
  EXPECT_EQ(3u, layer_map->GetLayerOrder(sheet2_bar));

  const CascadeLayer& sheet2_bar_qux = *sheet2_bar.GetDirectSubLayers()[0];
  EXPECT_EQ("qux", sheet2_bar_qux.GetName());
  EXPECT_EQ(2u, layer_map->GetLayerOrder(sheet2_bar_qux));

  const CascadeLayer& sheet2_foo = *sheet2_outer_layer.GetDirectSubLayers()[2];
  EXPECT_EQ("foo", sheet2_foo.GetName());
  EXPECT_EQ(1u, layer_map->GetLayerOrder(sheet2_foo));

  const CascadeLayer& sheet2_foo_quux = *sheet2_foo.GetDirectSubLayers()[0];
  EXPECT_EQ("quux", sheet2_foo_quux.GetName());
  EXPECT_EQ(0u, layer_map->GetLayerOrder(sheet2_foo_quux));
}

TEST_F(StyleEngineTest, CascadeLayersNotExplicitlyDeclared) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #no-layers { }
    </style>
  )HTML");

  UpdateAllLifecyclePhases();

  // We don't create CascadeLayerMap if no layers are explicitly declared.
  ASSERT_TRUE(GetDocument().GetScopedStyleResolver());
  ASSERT_FALSE(GetDocument().GetScopedStyleResolver()->GetCascadeLayerMap());
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSCascadeLayers));
}

TEST_F(StyleEngineTest, CascadeLayersSheetsRemoved) {
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <style>
      @layer bar, foo;
    </style>
    <div id="host">
      <template shadowrootmode="open">
        <style>
          @layer foo, bar, foo.baz;
        </style>
      </template>
    </div>
  )HTML");

  UpdateAllLifecyclePhases();

  ASSERT_TRUE(GetDocument().GetScopedStyleResolver());
  ASSERT_TRUE(GetDocument().GetScopedStyleResolver()->GetCascadeLayerMap());

  ShadowRoot* shadow = GetElementById("host")->GetShadowRoot();
  ASSERT_TRUE(shadow->GetScopedStyleResolver());
  ASSERT_TRUE(shadow->GetScopedStyleResolver()->GetCascadeLayerMap());

  GetDocument().QuerySelector(AtomicString("style"))->remove();
  shadow->QuerySelector(AtomicString("style"))->remove();
  UpdateAllLifecyclePhases();

  // When all sheets are removed, document ScopedStyleResolver is not cleared
  // but the CascadeLayerMap should be cleared.
  ASSERT_TRUE(GetDocument().GetScopedStyleResolver());
  ASSERT_FALSE(GetDocument().GetScopedStyleResolver()->GetCascadeLayerMap());

  // When all sheets are removed, shadow tree ScopedStyleResolver is cleared.
  ASSERT_FALSE(shadow->GetScopedStyleResolver());
}

TEST_F(StyleEngineTest, CascadeLayerUseCount) {
  {
    ASSERT_FALSE(IsUseCounted(WebFeature::kCSSCascadeLayers));
    GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
        "<style>@layer foo;</style>");
    EXPECT_TRUE(IsUseCounted(WebFeature::kCSSCascadeLayers));
    ClearUseCounter(WebFeature::kCSSCascadeLayers);
  }

  {
    ASSERT_FALSE(IsUseCounted(WebFeature::kCSSCascadeLayers));
    GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
        "<style>@layer foo { }</style>");
    EXPECT_TRUE(IsUseCounted(WebFeature::kCSSCascadeLayers));
    ClearUseCounter(WebFeature::kCSSCascadeLayers);
  }

  {
    ASSERT_FALSE(IsUseCounted(WebFeature::kCSSCascadeLayers));
    GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
        "<style>@import url(foo.css) layer(foo);</style>");
    EXPECT_TRUE(IsUseCounted(WebFeature::kCSSCascadeLayers));
    ClearUseCounter(WebFeature::kCSSCascadeLayers);
  }
}

TEST_F(StyleEngineTest, ShadowLayerOrderInvalidatesOnlyHostSubtree) {
  constexpr Color kRed = Color::FromRGB(255, 0, 0);
  constexpr Color kGreen = Color::FromRGB(0, 128, 0);

  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <div id="host">
      <template shadowrootmode="open">
        <style id="order"></style>
        <style>
          @layer first { #target { background-color: green; } }
          @layer second { #target { background-color: red; } }
        </style>
        <div id="target"></div>
      </template>
    </div>
    <div id="unrelated"></div>
  )HTML");
  UpdateAllLifecyclePhases();

  Element* host = GetElementById("host");
  Element* unrelated = GetElementById("unrelated");
  ASSERT_TRUE(host);
  ASSERT_TRUE(unrelated);
  ShadowRoot* shadow = host->GetShadowRoot();
  ASSERT_TRUE(shadow);
  Element* target = shadow->getElementById(AtomicString("target"));
  ASSERT_TRUE(target);
  ASSERT_TRUE(target->GetComputedStyle());
  ASSERT_EQ(kRed, target->GetComputedStyle()->VisitedDependentColor(
                      GetCSSPropertyBackgroundColor()));
  ASSERT_FALSE(GetStyleRecalcRoot());

  auto* order =
      To<HTMLStyleElement>(shadow->getElementById(AtomicString("order")));
  ASSERT_TRUE(order);
  ASSERT_TRUE(order->sheet());
  order->sheet()->insertRule("@layer second, first;", 0, ASSERT_NO_EXCEPTION);
  GetStyleEngine().UpdateActiveStyle();

  EXPECT_EQ(host, GetStyleRecalcRoot());
  EXPECT_EQ(kSubtreeStyleChange, host->GetStyleChangeType());
  EXPECT_FALSE(GetDocument().documentElement()->NeedsStyleRecalc());
  EXPECT_FALSE(unrelated->NeedsStyleRecalc());

  UpdateAllLifecyclePhases();
  ASSERT_TRUE(target->GetComputedStyle());
  EXPECT_EQ(kGreen, target->GetComputedStyle()->VisitedDependentColor(
                        GetCSSPropertyBackgroundColor()));
}

TEST_F(StyleEngineTest,
       RemovingUserLayerOrderInvalidatesStyleInNestedShadowTrees) {
  constexpr Color kRed = Color::FromRGB(255, 0, 0);
  constexpr Color kGreen = Color::FromRGB(0, 128, 0);

  InjectSheet("user_layer_order", WebCssOrigin::kUser, "@layer second, first;");
  InjectSheet("user_layer_rules", WebCssOrigin::kUser, R"CSS(
    @layer first { #target { background-color: green; } }
    @layer second { #target { background-color: red; } }
  )CSS");
  GetDocument().body()->SetHTMLUnsafeWithoutTrustedTypes(R"HTML(
    <div id="target"></div>
    <div id="host">
      <template shadowrootmode="open">
        <div id="target"></div>
        <div id="nested-host">
          <template shadowrootmode="open">
            <div id="target"></div>
          </template>
        </div>
      </template>
    </div>
  )HTML");
  UpdateAllLifecyclePhases();

  Element* host = GetElementById("host");
  ASSERT_TRUE(host);
  ShadowRoot* shadow = host->GetShadowRoot();
  ASSERT_TRUE(shadow);
  Element* nested_host = shadow->getElementById(AtomicString("nested-host"));
  ASSERT_TRUE(nested_host);
  ShadowRoot* nested = nested_host->GetShadowRoot();
  ASSERT_TRUE(nested);

  struct TreeScopeTarget {
    STACK_ALLOCATED();

   public:
    std::string_view scope_name;
    Element* element;
  };
  const auto targets = std::to_array<TreeScopeTarget>({
      {"document", GetElementById("target")},
      {"shadow", shadow->getElementById(AtomicString("target"))},
      {"nested shadow", nested->getElementById(AtomicString("target"))},
  });
  for (const auto& [scope_name, target] : targets) {
    SCOPED_TRACE(scope_name);
    ASSERT_TRUE(target);
    ASSERT_TRUE(target->GetComputedStyle());
    ASSERT_EQ(kGreen, target->GetComputedStyle()->VisitedDependentColor(
                          GetCSSPropertyBackgroundColor()));
  }

  // Background color is not inherited, so each target must be recalculated.
  GetStyleEngine().RemoveInjectedSheet(StyleSheetKey("user_layer_order"),
                                       WebCssOrigin::kUser);
  GetStyleEngine().UpdateActiveStyle();
  EXPECT_EQ(kSubtreeStyleChange,
            GetDocument().documentElement()->GetStyleChangeType());
  UpdateAllLifecyclePhases();

  for (const auto& [scope_name, target] : targets) {
    SCOPED_TRACE(scope_name);
    ASSERT_TRUE(target->GetComputedStyle());
    EXPECT_EQ(kRed, target->GetComputedStyle()->VisitedDependentColor(
                        GetCSSPropertyBackgroundColor()));
  }
}

class StyleEngineCascadeLayerOriginTest
    : public StyleEngineTest,
      public testing::WithParamInterface<WebCssOrigin> {};

INSTANTIATE_TEST_SUITE_P(AuthorAndUser,
                         StyleEngineCascadeLayerOriginTest,
                         testing::Values(WebCssOrigin::kAuthor,
                                         WebCssOrigin::kUser),
                         [](const testing::TestParamInfo<WebCssOrigin>& info) {
                           return info.param == WebCssOrigin::kAuthor ? "Author"
                                                                      : "User";
                         });

TEST_P(StyleEngineCascadeLayerOriginTest,
       AppendingLayerOrderDoesNotRecalculateStyle) {
  constexpr Color kRed = Color::FromRGB(255, 0, 0);

  InjectSheet("layer_rules", GetParam(), R"CSS(
    @layer first { #target { color: green; } }
    @layer second { #target { color: red; } }
  )CSS");
  SetBodyInnerHTML("<div id=target></div>");

  Element* target = GetElementById("target");
  ASSERT_TRUE(target);
  ASSERT_TRUE(target->GetComputedStyle());
  ASSERT_EQ(kRed, target->GetComputedStyle()->VisitedDependentColor(
                      GetCSSPropertyColor()));

  // Appending a declaration cannot reorder layers established by earlier
  // sheets.
  const unsigned initial_count = GetStyleEngine().StyleForElementCount();
  InjectSheet("layer_order", GetParam(), "@layer second, first;");
  UpdateAllLifecyclePhases();

  EXPECT_EQ(initial_count, GetStyleEngine().StyleForElementCount());
  ASSERT_TRUE(target->GetComputedStyle());
  EXPECT_EQ(kRed, target->GetComputedStyle()->VisitedDependentColor(
                      GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, UserKeyframesOverrideWithCascadeLayers) {
  auto* user_sheet = MakeGarbageCollected<StyleSheetContents>(
      MakeGarbageCollected<CSSParserContext>(GetDocument()));
  user_sheet->ParseString(R"CSS(
    @layer base, override;

    #target {
      animation: anim 1s paused;
    }

    @layer override {
      @keyframes anim {
        from { width: 100px; }
      }
    }

    @layer base {
      @keyframes anim {
        from { width: 50px; }
      }
    }
  )CSS");
  StyleSheetKey key("user");
  GetStyleEngine().InjectSheet(key, user_sheet, WebCssOrigin::kUser);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<div id=target style='height: 100px'></div>");

  UpdateAllLifecyclePhases();

  Element* target = GetElementById("target");
  EXPECT_EQ(100, target->OffsetWidth());
}

TEST_F(StyleEngineTest, UserCounterStyleOverrideWithCascadeLayers) {
  PageTestBase::LoadAhem(*GetDocument().GetFrame());

  auto* user_sheet = MakeGarbageCollected<StyleSheetContents>(
      MakeGarbageCollected<CSSParserContext>(GetDocument()));
  user_sheet->ParseString(R"CSS(
    @layer base, override;

    #target {
      width: min-content;
      font: 10px/1 Ahem;
    }

    #target::before {
      content: counter(dont-care, cnt-style);
    }

    @layer override {
      @counter-style cnt-style {
        system: cyclic;
        symbols: '0000';
      }
    }

    @layer base {
      @counter-style cnt-style {
        system: cyclic;
        symbols: '000';
      }
    }
  )CSS");
  StyleSheetKey key("user");
  GetStyleEngine().InjectSheet(key, user_sheet, WebCssOrigin::kUser);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<div id=target></div>");

  UpdateAllLifecyclePhases();

  Element* target = GetElementById("target");
  EXPECT_EQ(40, target->OffsetWidth());
}

TEST_F(StyleEngineTest, UserPropertyOverrideWithCascadeLayers) {
  auto* user_sheet = MakeGarbageCollected<StyleSheetContents>(
      MakeGarbageCollected<CSSParserContext>(GetDocument()));
  user_sheet->ParseString(R"CSS(
    @layer base, override;

    #target {
      width: var(--foo);
    }

    @layer override {
      @property --foo {
        syntax: '<length>';
        initial-value: 100px;
        inherits: false;
      }
    }

    @layer base {
      @property --foo {
        syntax: '<length>';
        initial-value: 50px;
        inherits: false;
      }
    }
  )CSS");
  StyleSheetKey key("user");
  GetStyleEngine().InjectSheet(key, user_sheet, WebCssOrigin::kUser);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<div id=target style='height: 100px'></div>");

  UpdateAllLifecyclePhases();

  Element* target = GetElementById("target");
  EXPECT_EQ(100, target->OffsetWidth());
}

TEST_F(StyleEngineTest, UserAndAuthorPropertyOverrideWithCascadeLayers) {
  auto* user_sheet = MakeGarbageCollected<StyleSheetContents>(
      MakeGarbageCollected<CSSParserContext>(GetDocument()));
  user_sheet->ParseString(R"CSS(
    @layer base, override;

    @layer override {
      @property --foo {
        syntax: '<length>';
        initial-value: 50px;
        inherits: false;
      }
    }
  )CSS");
  StyleSheetKey key("user");
  GetStyleEngine().InjectSheet(key, user_sheet, WebCssOrigin::kUser);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      @property --foo {
        syntax: '<length>';
        initial-value: 100px;
        inherits: false;
      }

      #target {
        width: var(--foo);
      }
    </style>
    <div id=target style='height: 100px'></div>
  )HTML");

  UpdateAllLifecyclePhases();

  // User-defined custom properties should not override author-defined
  // properties regardless of cascade layers.
  Element* target = GetElementById("target");
  EXPECT_EQ(100, target->OffsetWidth());
}

TEST_F(StyleEngineSimTest, UserFontFaceOverrideWithCascadeLayers) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest ahem_resource("https://example.com/ahem.woff2",
                                      "font/woff2");

  LoadURL("https://example.com");

  main_resource.Complete(R"HTML(
    <!doctype html>
    <div id=target>Test</div>
  )HTML");

  auto* user_sheet = MakeGarbageCollected<StyleSheetContents>(
      MakeGarbageCollected<CSSParserContext>(GetDocument()));
  user_sheet->ParseString(R"CSS(
    @layer base, override;

    @layer override {
      @font-face {
        font-family: custom-font;
        src: url('ahem.woff2') format('woff2');
      }
    }

    @layer base {
      @font-face {
        font-family: custom-font;
        src: url('ahem.woff2') format('woff2');
        size-adjust: 200%; /* To distinguish with the other @font-face */
      }
    }

    #target {
      font: 20px/1 custom-font;
      width: min-content;
    }
  )CSS");
  StyleSheetKey key("user");
  GetDocument().GetStyleEngine().InjectSheet(key, user_sheet,
                                             WebCssOrigin::kUser);

  Compositor().BeginFrame();

  ahem_resource.Complete(
      *test::ReadFromFile(test::CoreTestDataPath("Ahem.woff2")));

  test::RunPendingTasks();
  Compositor().BeginFrame();

  Element* target = GetElementById("target");
  EXPECT_EQ(80, target->OffsetWidth());
}

TEST_F(StyleEngineSimTest, UserAndAuthorFontFaceOverrideWithCascadeLayers) {
  SimRequest main_resource("https://example.com", "text/html");
  SimSubresourceRequest ahem_resource("https://example.com/ahem.woff2",
                                      "font/woff2");

  LoadURL("https://example.com");

  main_resource.Complete(R"HTML(
    <!doctype html>
    <style>
      @font-face {
        font-family: custom-font;
        src: url('ahem.woff2') format('woff2');
      }

      #target {
        font: 20px/1 custom-font;
        width: min-content;
      }
    </style>
    <div id=target>Test</div>
  )HTML");

  auto* user_sheet = MakeGarbageCollected<StyleSheetContents>(
      MakeGarbageCollected<CSSParserContext>(GetDocument()));
  user_sheet->ParseString(R"CSS(
    @layer base, override;

    @layer override {
      @font-face {
        font-family: custom-font;
        src: url('ahem.woff2') format('woff2');
        size-adjust: 200%; /* To distinguish with the other @font-face */
      }
    }

  )CSS");
  StyleSheetKey key("user");
  GetDocument().GetStyleEngine().InjectSheet(key, user_sheet,
                                             WebCssOrigin::kUser);

  Compositor().BeginFrame();

  ahem_resource.Complete(
      *test::ReadFromFile(test::CoreTestDataPath("Ahem.woff2")));

  test::RunPendingTasks();
  Compositor().BeginFrame();

  // User-defined font faces should not override author-defined font faces
  // regardless of cascade layers.
  Element* target = GetElementById("target");
  EXPECT_EQ(80, target->OffsetWidth());
}

TEST_F(StyleEngineTest, CascadeLayerActiveStyleSheetVectorNullRuleSetCrash) {
  // This creates an ActiveStyleSheetVector where the first entry has no
  // RuleSet, and the second entry has a layer rule difference.
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
      "<style media=invalid></style>"
      "<style>@layer {}</style>");

  // Should not crash
  UpdateAllLifecyclePhases();
}

TEST_F(StyleEngineTest, EmptyDetachParent) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <span id="parent"><b>A</b> <i>B</i></span>
  )HTML");
  UpdateAllLifecyclePhases();

  auto* parent = GetElementById("parent");
  parent->SetInnerHTMLWithoutTrustedTypes("");

  ASSERT_TRUE(parent->GetLayoutObject());
  EXPECT_FALSE(parent->GetLayoutObject()->WhitespaceChildrenMayChange());
  EXPECT_FALSE(GetDocument().NeedsLayoutTreeUpdate());
}

TEST_F(StyleEngineTest, LegacyListItemRebuildRootCrash) {
  UpdateAllLifecyclePhases();

  auto* doc_elm = GetDocument().documentElement();
  ASSERT_TRUE(doc_elm);

  doc_elm->SetInlineStyleProperty(CSSPropertyID::kDisplay, "list-item");
  doc_elm->SetInlineStyleProperty(CSSPropertyID::kColumnCount, "1");
  UpdateAllLifecyclePhases();

  doc_elm->SetInlineStyleProperty(CSSPropertyID::kBackgroundColor, "green");
  // Should not crash
  UpdateAllLifecyclePhases();
}

// Regression test for https://crbug.com/1270190
TEST_F(StyleEngineTest, ScrollbarStyleNoExcessiveCaching) {
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
    .a {
      width: 50px;
      height: 50px;
      background-color: magenta;
      overflow-y: scroll;
      margin: 5px;
      float: left;
    }

    .b {
      height: 100px;
    }

    ::-webkit-scrollbar {
      width: 10px;
    }

    ::-webkit-scrollbar-thumb {
      background: green;
    }

    ::-webkit-scrollbar-thumb:hover {
      background: red;
    }
    </style>
    <div class="a" id="container">
      <div class="b">
      </div>
    </div>
  )HTML");
  UpdateAllLifecyclePhases();

  // We currently don't cache ::-webkit-scrollbar-* pseudo-element styles, so
  // the cache is always empty. If we decide to cache them, we should make sure
  // that the cache size remains bounded.

  Element* container = GetElementById("container");
  EXPECT_FALSE(container->GetComputedStyle()->GetPseudoElementStyleCache());

  PaintLayerScrollableArea* area =
      container->GetLayoutBox()->GetScrollableArea();
  Scrollbar* scrollbar = area->VerticalScrollbar();
  CustomScrollbar* custom_scrollbar = To<CustomScrollbar>(scrollbar);

  scrollbar->SetHoveredPart(kThumbPart);
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(container->GetComputedStyle()->GetPseudoElementStyleCache());
  EXPECT_EQ("rgb(255, 0, 0)", custom_scrollbar->GetPart(kThumbPart)
                                  ->Style()
                                  .BackgroundColor()
                                  .GetColor()
                                  .SerializeAsCSSColor());

  scrollbar->SetHoveredPart(kNoPart);
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(container->GetComputedStyle()->GetPseudoElementStyleCache());
  EXPECT_EQ("rgb(0, 128, 0)", custom_scrollbar->GetPart(kThumbPart)
                                  ->Style()
                                  .BackgroundColor()
                                  .GetColor()
                                  .SerializeAsCSSColor());
}

TEST_F(StyleEngineTest, HasPseudoClassInvalidationSkipIrrelevantClassChange) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>.a:has(.b) { background-color: lime; }</style>
    <div id=div1>
      <div id=div2 class='a'>
        <div id=div3>
          <div id=div4></div>
        </div>
      </div>
    </div>
  )HTML");

  UpdateAllLifecyclePhases();

  unsigned start_count = GetStyleEngine().StyleForElementCount();
  GetElementById("div4")->setAttribute(html_names::kClassAttr,
                                       AtomicString("c"));
  UpdateAllLifecyclePhases();
  unsigned element_count =
      GetStyleEngine().StyleForElementCount() - start_count;
  ASSERT_EQ(0U, element_count);

  start_count = GetStyleEngine().StyleForElementCount();
  GetElementById("div4")->setAttribute(html_names::kClassAttr,
                                       AtomicString("b"));
  UpdateAllLifecyclePhases();
  element_count = GetStyleEngine().StyleForElementCount() - start_count;
  ASSERT_EQ(1U, element_count);
}

TEST_F(StyleEngineTest, HasPseudoClassInvalidationSkipIrrelevantIdChange) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>.a:has(#b) { background-color: lime; }</style>
    <div id=div1>
      <div id=div2 class='a'>
        <div id=div3>
          <div id=div4></div>
        </div>
      </div>
    </div>
  )HTML");

  UpdateAllLifecyclePhases();

  unsigned start_count = GetStyleEngine().StyleForElementCount();
  GetElementById("div4")->setAttribute(html_names::kIdAttr, AtomicString("c"));
  UpdateAllLifecyclePhases();
  unsigned element_count =
      GetStyleEngine().StyleForElementCount() - start_count;
  ASSERT_EQ(0U, element_count);

  start_count = GetStyleEngine().StyleForElementCount();
  GetElementById("c")->setAttribute(html_names::kIdAttr, AtomicString("b"));
  UpdateAllLifecyclePhases();
  element_count = GetStyleEngine().StyleForElementCount() - start_count;
  ASSERT_EQ(1U, element_count);
}

TEST_F(StyleEngineTest,
       HasPseudoClassInvalidationSkipIrrelevantAttributeChange) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>.a:has([b]) { background-color: lime; }</style>
    <div id=div1>
      <div id=div2 class='a'>
        <div id=div3>
          <div id=div4></div>
        </div>
      </div>
    </div>
  )HTML");

  UpdateAllLifecyclePhases();

  unsigned start_count = GetStyleEngine().StyleForElementCount();
  GetElementById("div4")->setAttribute(
      QualifiedName(g_empty_atom, AtomicString("c"), g_empty_atom),
      AtomicString("C"));
  UpdateAllLifecyclePhases();
  unsigned element_count =
      GetStyleEngine().StyleForElementCount() - start_count;
  ASSERT_EQ(0U, element_count);

  start_count = GetStyleEngine().StyleForElementCount();
  GetElementById("div4")->setAttribute(
      QualifiedName(g_empty_atom, AtomicString("b"), g_empty_atom),
      AtomicString("B"));
  UpdateAllLifecyclePhases();
  element_count = GetStyleEngine().StyleForElementCount() - start_count;
  ASSERT_EQ(1U, element_count);
}

TEST_F(StyleEngineTest,
       HasPseudoClassInvalidationSkipIrrelevantInsertionRemoval) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>.a:has(.b) { background-color: lime; }</style>
    <div id=div1>
      <div id=div2 class='a'>
        <div id=div3></div>
        <div id=div4></div>
      </div>
    </div>
  )HTML");

  UpdateAllLifecyclePhases();

  unsigned start_count = GetStyleEngine().StyleForElementCount();
  auto* div5 = MakeGarbageCollected<HTMLDivElement>(GetDocument());
  div5->setAttribute(html_names::kIdAttr, AtomicString("div5"));
  div5->SetInnerHTMLWithoutTrustedTypes(R"HTML(<div class='c'></div>)HTML");
  GetElementById("div3")->AppendChild(div5);
  UpdateAllLifecyclePhases();
  unsigned element_count =
      GetStyleEngine().StyleForElementCount() - start_count;
  ASSERT_EQ(2U, element_count);

  start_count = GetStyleEngine().StyleForElementCount();
  auto* div6 = MakeGarbageCollected<HTMLDivElement>(GetDocument());
  div6->setAttribute(html_names::kIdAttr, AtomicString("div6"));
  div6->SetInnerHTMLWithoutTrustedTypes(R"HTML(<div class='b'></div>)HTML");
  GetElementById("div4")->AppendChild(div6);
  UpdateAllLifecyclePhases();
  element_count = GetStyleEngine().StyleForElementCount() - start_count;
  ASSERT_EQ(3U, element_count);

  start_count = GetStyleEngine().StyleForElementCount();
  GetElementById("div3")->RemoveChild(GetElementById("div5"));
  UpdateAllLifecyclePhases();
  element_count = GetStyleEngine().StyleForElementCount() - start_count;
  ASSERT_EQ(0U, element_count);

  start_count = GetStyleEngine().StyleForElementCount();
  GetElementById("div4")->RemoveChild(GetElementById("div6"));
  UpdateAllLifecyclePhases();
  element_count = GetStyleEngine().StyleForElementCount() - start_count;
  ASSERT_EQ(1U, element_count);
}

TEST_F(StyleEngineTest, HasPseudoClassInvalidationUniversalInArgument) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>.a:has(*) { background-color: lime; }</style>
    <div id=div1>
      <div id=div2 class='a'>
      </div>
    </div>
  )HTML");

  UpdateAllLifecyclePhases();

  unsigned start_count = GetStyleEngine().StyleForElementCount();
  auto* div3 = MakeGarbageCollected<HTMLDivElement>(GetDocument());
  div3->setAttribute(html_names::kIdAttr, AtomicString("div3"));
  GetElementById("div2")->AppendChild(div3);
  UpdateAllLifecyclePhases();
  unsigned element_count =
      GetStyleEngine().StyleForElementCount() - start_count;
  ASSERT_EQ(2U, element_count);

  start_count = GetStyleEngine().StyleForElementCount();
  GetElementById("div2")->RemoveChild(GetElementById("div3"));
  UpdateAllLifecyclePhases();
  element_count = GetStyleEngine().StyleForElementCount() - start_count;
  ASSERT_EQ(1U, element_count);
}

TEST_F(StyleEngineTest,
       HasPseudoClassInvalidationInsertionRemovalWithPseudoInHas) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .a:has(.b:focus) { background-color: lime; }
      .c:has(.d) { background-color: green; }
    </style>
    <div id=div1>
      <div id=div2 class='a'></div>
      <div id=div3 class='c'></div>
    </div>
  )HTML");

  UpdateAllLifecyclePhases();

  unsigned start_count = GetStyleEngine().StyleForElementCount();
  auto* div4 = MakeGarbageCollected<HTMLDivElement>(GetDocument());
  div4->setAttribute(html_names::kIdAttr, AtomicString("div4"));
  GetElementById("div2")->AppendChild(div4);
  UpdateAllLifecyclePhases();
  unsigned element_count =
      GetStyleEngine().StyleForElementCount() - start_count;
  ASSERT_EQ(2U, element_count);

  start_count = GetStyleEngine().StyleForElementCount();
  auto* div5 = MakeGarbageCollected<HTMLDivElement>(GetDocument());
  div5->setAttribute(html_names::kIdAttr, AtomicString("div5"));
  GetElementById("div3")->AppendChild(div5);
  UpdateAllLifecyclePhases();
  element_count = GetStyleEngine().StyleForElementCount() - start_count;
  ASSERT_EQ(1U, element_count);

  start_count = GetStyleEngine().StyleForElementCount();
  GetElementById("div2")->RemoveChild(GetElementById("div4"));
  UpdateAllLifecyclePhases();
  element_count = GetStyleEngine().StyleForElementCount() - start_count;
  ASSERT_EQ(1U, element_count);

  start_count = GetStyleEngine().StyleForElementCount();
  GetElementById("div3")->RemoveChild(GetElementById("div5"));
  UpdateAllLifecyclePhases();
  element_count = GetStyleEngine().StyleForElementCount() - start_count;
  ASSERT_EQ(0U, element_count);
}

TEST_F(StyleEngineTest, HasPseudoClassInvalidationLinkInHas) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .a:has(:link) { background-color: lime; }
    </style>
    <div id=div1 class='a'>
      <a href="unvisited"></a>
    </div>
  )HTML");

  UpdateAllLifecyclePhases();

  unsigned start_count = GetStyleEngine().StyleForElementCount();
  auto* anchor = MakeGarbageCollected<HTMLAnchorElement>(GetDocument());
  anchor->setAttribute(html_names::kIdAttr, AtomicString("anchor1"));
  GetElementById("div1")->AppendChild(anchor);
  UpdateAllLifecyclePhases();
  unsigned element_count =
      GetStyleEngine().StyleForElementCount() - start_count;
  ASSERT_EQ(2U, element_count);

  start_count = GetStyleEngine().StyleForElementCount();
  GetElementById("div1")->RemoveChild(GetElementById("anchor1"));
  UpdateAllLifecyclePhases();
  element_count = GetStyleEngine().StyleForElementCount() - start_count;
  ASSERT_EQ(1U, element_count);
}

TEST_F(StyleEngineTest, HasPseudoClassInvalidationIgnoreVisitedPseudoInHas) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .a:has(:visited) { background-color: lime; }
    </style>
    <div id=div1 class='a'>
      <a href="unvisited"></a>
    </div>
  )HTML");

  UpdateAllLifecyclePhases();

  unsigned start_count = GetStyleEngine().StyleForElementCount();
  auto* anchor = MakeGarbageCollected<HTMLAnchorElement>(GetDocument());
  anchor->SetHref(g_empty_atom);
  anchor->setAttribute(html_names::kIdAttr, AtomicString("anchor1"));
  GetElementById("div1")->AppendChild(anchor);
  UpdateAllLifecyclePhases();
  unsigned element_count =
      GetStyleEngine().StyleForElementCount() - start_count;
  ASSERT_EQ(1U, element_count);

  start_count = GetStyleEngine().StyleForElementCount();
  GetElementById("div1")->RemoveChild(GetElementById("anchor1"));
  UpdateAllLifecyclePhases();
  element_count = GetStyleEngine().StyleForElementCount() - start_count;
  ASSERT_EQ(0U, element_count);
}

TEST_F(StyleEngineTest, HasPseudoClassInvalidationCheckFiltering) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
    div { color: grey }
    .a:has(.b) { color: red }
    .c:has(.d) { color: green }
    .e:has(.f) .g { color: blue }
    .e:has(.h) .i { color: navy }
    .e:has(.f.h) .j { color: lightgreen }
    </style>
    <div class='a e'>
      <div class=g></div>
      <div class=i></div>
      <div class=j></div>
      <div id=child></div>
    </div>
  )HTML");

  UpdateAllLifecyclePhases();

  // TODO(blee@igalia.com) Should be 0U. Need additional filtering
  // - skip invalidation of non-subject :has() rules
  //    - .e:has(.f) .g
  //    - .e:has(.h) .i
  //    - .e:has(.f.h) .j
  // - skip invalidation of the irrelevant ancestor
  //    - .a:has(.b)
  unsigned start_count = GetStyleEngine().StyleForElementCount();
  GetElementById("child")->setAttribute(html_names::kClassAttr,
                                        AtomicString("d"));
  UpdateAllLifecyclePhases();
  unsigned element_count =
      GetStyleEngine().StyleForElementCount() - start_count;
  EXPECT_EQ(4U, element_count);

  GetElementById("child")->setAttribute(html_names::kClassAttr, g_empty_atom);
  UpdateAllLifecyclePhases();

  // TODO(blee@igalia.com) Should be 1U. Need additional filtering
  // - skip invalidation of subject :has() rules
  //    - .a:has(.b)
  // - skip invalidation of irrelevant rules
  //    - .e:has(.h) .i
  // - skip invalidation of the mutation on irrelevant element
  //    - .e:has(.f.h) .j
  start_count = GetStyleEngine().StyleForElementCount();
  GetElementById("child")->setAttribute(html_names::kClassAttr,
                                        AtomicString("b"));
  UpdateAllLifecyclePhases();
  element_count = GetStyleEngine().StyleForElementCount() - start_count;
  EXPECT_EQ(4U, element_count);
}

TEST_F(StyleEngineTest, CSSComparisonFunctionsUseCount) {
  ClearUseCounter(WebFeature::kCSSComparisonFunctions);
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      div { width: calc(10px + 20%); }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSComparisonFunctions));
  ClearUseCounter(WebFeature::kCSSComparisonFunctions);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      div { width: calc(min(10px, 20%) + max(20px, 10%)); }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSComparisonFunctions));
  ClearUseCounter(WebFeature::kCSSComparisonFunctions);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      div { width: calc(clamp(10px, 20px, 30px)); }
    </style>
    <div></div>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSComparisonFunctions));
  ClearUseCounter(WebFeature::kCSSComparisonFunctions);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      div { width: calc(clamp(10px, 20%, 20px + 30%)); }
    </style>
    <div></div>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSComparisonFunctions));
  ClearUseCounter(WebFeature::kCSSComparisonFunctions);
}

TEST_F(StyleEngineTest, MathDepthOverflow) {
  css_test_helpers::RegisterProperty(
      GetDocument(), "--int16-max", "<integer>",
      String::Number(std::numeric_limits<int16_t>::max()), false);

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #parent1 {
        math-style: compact;
        math-depth: var(--int16-max);
      }
      #parent2 {
        math-style: compact;
        math-depth: 1;
      }
      #child1, #control1 {
        math-depth: add(1);
      }
      #child2, #control2 {
        math-depth: auto-add;
      }
      #child3 {
        math-depth: calc(var(--int16-max) + 1);
      }
    </style>
    <div id=parent1>
      <div id=child1></div>
      <div id=child2></div>
      <div id=child3></div>
    </div>
    <div id=parent2>
      <div id=control1></div>
      <div id=control2></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhases();

  Element* control1 = GetElementById("control1");
  Element* control2 = GetElementById("control2");

  ASSERT_TRUE(control1 && control1->GetComputedStyle());
  ASSERT_TRUE(control2 && control2->GetComputedStyle());

  EXPECT_EQ(2, control1->GetComputedStyle()->MathDepth());
  EXPECT_EQ(2, control2->GetComputedStyle()->MathDepth());

  Element* child1 = GetElementById("child1");
  Element* child2 = GetElementById("child2");
  Element* child3 = GetElementById("child3");

  ASSERT_TRUE(child1 && child1->GetComputedStyle());
  ASSERT_TRUE(child2 && child2->GetComputedStyle());
  ASSERT_TRUE(child3 && child3->GetComputedStyle());

  EXPECT_EQ(std::numeric_limits<int16_t>::max(),
            child1->GetComputedStyle()->MathDepth());
  EXPECT_EQ(std::numeric_limits<int16_t>::max(),
            child2->GetComputedStyle()->MathDepth());
  EXPECT_EQ(std::numeric_limits<int16_t>::max(),
            child3->GetComputedStyle()->MathDepth());
}

TEST_F(StyleEngineTest, RemovedBodyToHTMLPropagation) {
  GetDocument().body()->SetInlineStyleProperty(CSSPropertyID::kWritingMode,
                                               "vertical-lr");

  UpdateAllLifecyclePhases();

  Element* root = GetDocument().documentElement();
  ASSERT_TRUE(root);
  EXPECT_TRUE(root->ComputedStyleRef().IsHorizontalWritingMode())
      << "body to html propagation does not affect computed value";
  EXPECT_FALSE(root->GetLayoutObject()->Style().IsHorizontalWritingMode())
      << "body to html propagation affects used value";

  // Make sure that recalculating style for the root element does not trigger a
  // visual diff that requires layout. That is, we take the body -> root
  // propagation of writing-mode into account before setting ComputedStyle on
  // the root LayoutObject.
  GetDocument().body()->remove();

  UpdateAllLifecyclePhases();
  EXPECT_TRUE(root->ComputedStyleRef().IsHorizontalWritingMode())
      << "body to html propagation does not affect computed value";
  EXPECT_TRUE(root->GetLayoutObject()->Style().IsHorizontalWritingMode())
      << "No propagation from removed body";
}

TEST_F(StyleEngineTest, RevertWithPresentationalHints) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      img {
        width: revert;
        height: revert;
      }
    </style>
    <img id="img" width="44" height="33"></img>
  )HTML");
  UpdateAllLifecyclePhases();

  // For the purpose of the 'revert' keyword, presentational hints are
  // considered part of the author origin.
  Element* img = GetElementById("img");
  EXPECT_NE(44, img->OffsetWidth());
  EXPECT_NE(33, img->OffsetHeight());
}

TEST_F(StyleEngineTest, RevertLayerWithPresentationalHints) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      img {
        width: revert-layer;
        height: revert-layer;
      }
    </style>
    <img id="img" width="44" height="33"></img>
  )HTML");
  UpdateAllLifecyclePhases();

  // 'revert-layer' from the lowest author layer should revert to the
  // presentational hints.
  Element* img = GetElementById("img");
  EXPECT_EQ(44, img->OffsetWidth());
  EXPECT_EQ(33, img->OffsetHeight());
}

TEST_F(StyleEngineSimTest, ResizeWithBlockingSheetTransition) {
  WebView().MainFrameWidget()->Resize(gfx::Size(500, 500));

  SimRequest html_request("https://example.com/test.html", "text/html");
  SimSubresourceRequest css_request("https://example.com/slow.css", "text/css");

  LoadURL("https://example.com/test.html");
  html_request.Complete(R"HTML(
      <!DOCTYPE html>
      <style>
        #trans {
          transition-duration: 30s;
          color: red;
        }
      </style>
      <link rel="stylesheet" href="slow.css">
      <div id="trans"></div>
  )HTML");

  css_request.Start();
  WebView().MainFrameWidget()->Resize(gfx::Size(800, 800));

  css_request.Complete(R"CSS(
    #trans { color: green; }
  )CSS");

  Compositor().BeginFrame();
  test::RunPendingTasks();

  Element* trans = GetElementById("trans");
  ASSERT_TRUE(trans);

  // Completing the linked stylesheet should not start a transition since the
  // sheet is render-blocking.
  EXPECT_EQ(
      trans->ComputedStyleRef().VisitedDependentColor(GetCSSPropertyColor()),
      Color::FromRGB(0, 128, 0));
}

TEST_F(StyleEngineSimTest, FocusWithBlockingSheetTransition) {
  WebView().MainFrameWidget()->Resize(gfx::Size(500, 500));

  SimRequest html_request("https://example.com/test.html", "text/html");
  SimSubresourceRequest css_request("https://example.com/slow.css", "text/css");

  LoadURL("https://example.com/test.html");
  html_request.Complete(R"HTML(
      <!DOCTYPE html>
      <style>
        #trans {
          transition-duration: 30s;
          color: red;
        }
      </style>
      <link rel="stylesheet" href="slow.css">
      <div id="trans"></div>
  )HTML");

  css_request.Start();

  GetDocument().GetPage()->GetFocusController().SetActive(true);
  GetDocument().GetPage()->GetFocusController().SetFocused(true);
  GetDocument().GetPage()->GetFocusController().SetFocusedFrame(
      GetDocument().GetFrame());

  css_request.Complete(R"CSS(
    #trans { color: green; }
  )CSS");

  Compositor().BeginFrame();
  test::RunPendingTasks();

  Element* trans = GetElementById("trans");
  ASSERT_TRUE(trans);

  // Completing the linked stylesheet should not start a transition since the
  // sheet is render-blocking.
  EXPECT_EQ(
      trans->ComputedStyleRef().VisitedDependentColor(GetCSSPropertyColor()),
      Color::FromRGB(0, 128, 0));
}

TEST_F(StyleEngineSimTest,
       ShouldInvalidateSubjectPseudoHasAfterChildrenParsingFinished) {
  SimRequest main_resource("https://example.com/", "text/html");

  LoadURL("https://example.com/");

  main_resource.Write(R"HTML(
    <!DOCTYPE html>
    <style>
      .a { color: black }
      .a:not(:has(+ div)) { color: red }
    </style>
    <div id="first" class="a"> First </div>
    <div id="second" class="a"> Second
  )HTML");

  Compositor().BeginFrame();
  test::RunPendingTasks();

  Element* first = GetElementById("first");
  EXPECT_TRUE(first);
  EXPECT_EQ(
      Color::FromRGB(0, 0, 0),
      first->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  Element* second = GetElementById("second");
  EXPECT_TRUE(second);
  EXPECT_EQ(
      Color::FromRGB(255, 0, 0),
      second->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  main_resource.Write(R"HTML(
    </div>
    <div id="third" class="a"> Third
  )HTML");

  Compositor().BeginFrame();
  test::RunPendingTasks();

  first = GetElementById("first");
  EXPECT_TRUE(first);
  EXPECT_EQ(
      Color::FromRGB(0, 0, 0),
      first->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  second = GetElementById("second");
  EXPECT_TRUE(second);
  EXPECT_EQ(
      Color::FromRGB(255, 0, 0),
      second->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  Element* third = GetElementById("third");
  EXPECT_TRUE(third);
  EXPECT_EQ(
      Color::FromRGB(255, 0, 0),
      third->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  main_resource.Complete(R"HTML(
    </div>
    <div id="fourth"> Fourth </div>
  )HTML");

  first = GetElementById("first");
  EXPECT_TRUE(first);
  EXPECT_EQ(
      Color::FromRGB(0, 0, 0),
      first->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  second = GetElementById("second");
  EXPECT_TRUE(second);
  EXPECT_EQ(
      Color::FromRGB(0, 0, 0),
      second->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  third = GetElementById("third");
  EXPECT_TRUE(third);
  EXPECT_EQ(
      Color::FromRGB(0, 0, 0),
      third->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  Element* fourth = GetElementById("fourth");
  EXPECT_TRUE(fourth);
  EXPECT_EQ(
      Color::FromRGB(0, 0, 0),
      fourth->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, HasPseudoClassInvalidationForInsertionWithAttribute) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .a:has([any]) .d { background-color: lime; }
    </style>
    <div class='a'>
      <div class="d"></div><div class="d"></div><div class="d"></div>
      <div id="parent"></div>
    </div>
  )HTML");

  UpdateAllLifecyclePhases();

  unsigned start_count = GetStyleEngine().StyleForElementCount();
  auto* div = MakeGarbageCollected<HTMLDivElement>(GetDocument());
  GetElementById("parent")->AppendChild(div);
  UpdateAllLifecyclePhases();
  unsigned element_count =
      GetStyleEngine().StyleForElementCount() - start_count;
  ASSERT_EQ(1U, element_count);

  start_count = GetStyleEngine().StyleForElementCount();
  div = MakeGarbageCollected<HTMLDivElement>(GetDocument());
  div->setAttribute(
      QualifiedName(g_empty_atom, AtomicString("attr1"), g_empty_atom),
      AtomicString("value1"));
  GetElementById("parent")->AppendChild(div);
  UpdateAllLifecyclePhases();
  element_count = GetStyleEngine().StyleForElementCount() - start_count;
  ASSERT_EQ(4U, element_count);
}

TEST_F(StyleEngineTest, HasPseudoClassInvalidationForInsertionWithIdAttribute) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .a:has([id="b"]) .c { background-color: lime; }
    </style>
    <div class='a'>
      <div class="c"></div><div class="c"></div><div class="c"></div>
      <div id="parent"></div>
    </div>
  )HTML");

  UpdateAllLifecyclePhases();

  unsigned start_count = GetStyleEngine().StyleForElementCount();
  auto* div = MakeGarbageCollected<HTMLDivElement>(GetDocument());
  GetElementById("parent")->AppendChild(div);
  UpdateAllLifecyclePhases();
  unsigned element_count =
      GetStyleEngine().StyleForElementCount() - start_count;
  ASSERT_EQ(1U, element_count);

  start_count = GetStyleEngine().StyleForElementCount();
  div = MakeGarbageCollected<HTMLDivElement>(GetDocument());
  div->setAttribute(html_names::kIdAttr, AtomicString("b"));
  GetElementById("parent")->AppendChild(div);
  UpdateAllLifecyclePhases();
  element_count = GetStyleEngine().StyleForElementCount() - start_count;
  ASSERT_EQ(4U, element_count);
}

TEST_F(StyleEngineTest,
       HasPseudoClassInvalidationForInsertionWithClassAttribute) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      .a:has([class="b"]) .c { background-color: lime; }
    </style>
    <div class='a'>
      <div class="c"></div><div class="c"></div><div class="c"></div>
      <div id="parent"></div>
    </div>
  )HTML");

  UpdateAllLifecyclePhases();

  unsigned start_count = GetStyleEngine().StyleForElementCount();
  auto* div = MakeGarbageCollected<HTMLDivElement>(GetDocument());
  GetElementById("parent")->AppendChild(div);
  UpdateAllLifecyclePhases();
  unsigned element_count =
      GetStyleEngine().StyleForElementCount() - start_count;
  ASSERT_EQ(1U, element_count);

  start_count = GetStyleEngine().StyleForElementCount();
  div = MakeGarbageCollected<HTMLDivElement>(GetDocument());
  div->setAttribute(html_names::kClassAttr, AtomicString("b"));
  GetElementById("parent")->AppendChild(div);
  UpdateAllLifecyclePhases();
  element_count = GetStyleEngine().StyleForElementCount() - start_count;
  ASSERT_EQ(4U, element_count);
}

TEST_F(StyleEngineTest, StyleElementTypeAttrChange) {
  Element* style = GetDocument().CreateElementForBinding(AtomicString("style"));
  style->setAttribute(html_names::kTypeAttr, AtomicString("invalid"));
  style->SetInnerHTMLWithoutTrustedTypes("body { color: red }");
  GetDocument().body()->appendChild(style);

  // <style> has no effect due to invalid type attribute value
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(0, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));

  // <style> should now be effective with a valid type attribute value
  style->setAttribute(html_names::kTypeAttr, AtomicString("text/css"));
  UpdateAllLifecyclePhases();
  EXPECT_EQ(Color::FromRGB(255, 0, 0),
            GetDocument().body()->GetComputedStyle()->VisitedDependentColor(
                GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, SVGURIValueCacheClipPath) {
  Element* body = GetDocument().body();
  body->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <svg><text clip-path="inset(10px)">CLIPPED</text><svg>
  )HTML");
  UpdateAllLifecyclePhases();

  EXPECT_EQ(FillOrClipPathCacheSize(), 0u);

  body->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <svg><text clip-path="url(#clipped)">CLIPPED</text><svg>
  )HTML");
  UpdateAllLifecyclePhases();

  EXPECT_EQ(FillOrClipPathCacheSize(), 1u);
}

TEST_F(StyleEngineTest, SVGURIValueCacheFill) {
  Element* body = GetDocument().body();
  body->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <svg><rect fill="red">FILLED</rect><svg>
  )HTML");
  UpdateAllLifecyclePhases();

  EXPECT_EQ(FillOrClipPathCacheSize(), 0u);

  body->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <svg><rect fill="url(#fill)">FILLED</rect><svg>
  )HTML");
  UpdateAllLifecyclePhases();

  EXPECT_EQ(FillOrClipPathCacheSize(), 1u);
}

TEST_F(StyleEngineTest, BorderWidthsAreRecalculatedWhenZoomChanges) {
  // Tests that Border Widths are recalculated as expected
  // when Zoom and Device Scale Factor are changed.

  frame_test_helpers::WebViewHelper web_view_helper;
  WebViewImpl* web_view_impl = web_view_helper.Initialize();

  WebFrameWidget* mainFrameWidget = web_view_impl->MainFrameWidget();

  const auto setZoom{[&](const float zoomFactor) {
    mainFrameWidget->SetZoomLevelForTesting(ZoomFactorToZoomLevel(zoomFactor));

    mainFrameWidget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);
  }};

  auto resetZoom{[&]() { setZoom(1.0f); }};

  const auto setDeviceScaleFactor{[&](const float deviceScaleFactor) {
    mainFrameWidget->SetDeviceScaleFactorForTesting(deviceScaleFactor);

    mainFrameWidget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);
  }};

  auto resetDeviceScaleFactor{[&]() { setDeviceScaleFactor(1.0f); }};

  auto reset{[&]() {
    resetZoom();
    resetDeviceScaleFactor();
  }};

  Document* document =
      To<LocalFrame>(web_view_impl->GetPage()->MainFrame())->GetDocument();

  document->body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
    #square {
      height: 100px;
      width: 100px;
      border: 1.5px solid gray;
    }
    </style>
    <div id='square'></div>
  )HTML");

  mainFrameWidget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);

  const Element* square = document->getElementById(AtomicString("square"));
  ASSERT_NE(square, nullptr);

  const auto checkBorderWidth{[&](const float expected) {
    const ComputedStyle* computedStyle = square->GetComputedStyle();
    ASSERT_NE(computedStyle, nullptr);

    EXPECT_FLOAT_EQ(expected, computedStyle->BorderTopWidth());
  }};

  // Check initial border width.
  reset();
  checkBorderWidth(1.0f);

  // Check border width with zoom factors.
  setZoom(0.33f);
  checkBorderWidth(1.0f);

  setZoom(1.75f);
  checkBorderWidth(2.0f);

  setZoom(2.0f);
  checkBorderWidth(3.0f);

  // Check border width after zoom is reset.
  resetZoom();
  checkBorderWidth(1.0f);

  // Check border width with device scale factors.
  setDeviceScaleFactor(2.0f);
  checkBorderWidth(3.0f);

  setDeviceScaleFactor(3.0f);
  checkBorderWidth(4.0f);

  // Check border width after device scale factor is reset.
  resetDeviceScaleFactor();
  checkBorderWidth(1.0f);

  // Check border width with a combination
  // of zoom and device scale factors.
  setZoom(2.0f);
  setDeviceScaleFactor(2.0f);
  checkBorderWidth(6.0f);

  setZoom(1.5f);
  checkBorderWidth(4.0f);

  setDeviceScaleFactor(2.6f);
  checkBorderWidth(5.0f);

  setZoom(0.33f);
  checkBorderWidth(1.0f);

  // Check border width after resetting both
  // zoom and device scale factor is reset.
  reset();
  checkBorderWidth(1.0f);
}

TEST_F(StyleEngineTest, InitialBorderAndOutlineWidthsUpdateWhenZoomChanges) {
  frame_test_helpers::WebViewHelper web_view_helper;
  WebViewImpl* web_view_impl = web_view_helper.Initialize();
  WebFrameWidget* main_frame_widget = web_view_impl->MainFrameWidget();

  const auto set_zoom = [&](float zoom_factor) {
    main_frame_widget->SetZoomLevelForTesting(
        ZoomFactorToZoomLevel(zoom_factor));
    main_frame_widget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);
  };

  const auto set_device_scale_factor = [&](float device_scale_factor) {
    main_frame_widget->SetDeviceScaleFactorForTesting(device_scale_factor);
    main_frame_widget->UpdateAllLifecyclePhases(DocumentUpdateReason::kTest);
  };

  Document* document =
      To<LocalFrame>(web_view_impl->GetPage()->MainFrame())->GetDocument();
  document->body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #target {
        border-top-style: solid;
        outline-style: solid;
      }
    </style>
    <div id="target"></div>
  )HTML");

  set_zoom(1.0f);
  set_device_scale_factor(1.0f);

  const Element* target = document->getElementById(AtomicString("target"));
  ASSERT_NE(target, nullptr);

  const auto check_widths = [&](int expected_width) {
    const ComputedStyle* style = target->GetComputedStyle();
    ASSERT_NE(style, nullptr);
    EXPECT_EQ(expected_width, style->BorderTopWidth());
    EXPECT_EQ(expected_width, style->OutlineWidth());
  };

  check_widths(3);

  set_zoom(2.0f);
  check_widths(6);

  set_device_scale_factor(2.0f);
  check_widths(12);

  set_zoom(1.0f);
  check_widths(6);

  set_device_scale_factor(1.0f);
  check_widths(3);
}

TEST_F(StyleEngineTest, InitialStyle_Recalc) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #target {
        background-color: green;
        @starting-style { background-color: red; }
      }
    </style>
    <div id="target"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  constexpr Color green = Color::FromRGB(0, 128, 0);
  constexpr Color lime = Color::FromRGB(0, 255, 0);

  Element* target = GetElementById("target");
  unsigned before_count = GetStyleEngine().StyleForElementCount();

  target->SetInlineStyleProperty(CSSPropertyID::kColor, "lime");
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(GetStyleEngine().StyleForElementCount() - before_count, 1u)
      << "The style recalc should not do a separate @starting-style pass since "
         "the element already has a style";
  EXPECT_EQ(target->ComputedStyleRef().VisitedDependentColor(
                GetCSSPropertyBackgroundColor()),
            green)
      << "Make sure @starting-style rules do not apply for the second pass";
  EXPECT_EQ(
      target->ComputedStyleRef().VisitedDependentColor(GetCSSPropertyColor()),
      lime)
      << "Check that the color changed to lime";
}

TEST_F(StyleEngineTest, InitialStyle_FromDisplayNone) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #target {
        background-color: green;
        @starting-style { background-color: red; }
      }
    </style>
    <div id="target" style="display:none"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  constexpr Color green = Color::FromRGB(0, 128, 0);

  Element* target = GetElementById("target");
  unsigned before_count = GetStyleEngine().StyleForElementCount();

  target->SetInlineStyleProperty(CSSPropertyID::kDisplay, "block");
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(GetStyleEngine().StyleForElementCount() - before_count, 2u)
      << "The style recalc needs to do two passes because the element was "
         "display:none and @starting-style styles are matching";
  EXPECT_EQ(target->ComputedStyleRef().VisitedDependentColor(
                GetCSSPropertyBackgroundColor()),
            green)
      << "Make sure @starting-style do not apply for the second pass";
}

TEST_F(StyleEngineTest, InitialStyleCount_EnsureComputedStyle) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #target {
        background-color: green;
        transition: background-color 100s step-end;
        @starting-style { background-color: red; }
      }
    </style>
    <div id="target" style="display:none"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  constexpr Color green = Color::FromRGB(0, 128, 0);

  Element* target = GetElementById("target");
  unsigned before_count = GetStyleEngine().StyleForElementCount();

  ASSERT_FALSE(target->GetComputedStyle())
      << "Initially no ComputedStyle on display:none element";

  const ComputedStyle* none_style = target->EnsureComputedStyle();
  ASSERT_TRUE(none_style);

  EXPECT_EQ(GetStyleEngine().StyleForElementCount() - before_count, 1u)
      << "No @starting-style pass for EnsureComputedStyle";

  EXPECT_EQ(target->ComputedStyleRef().VisitedDependentColor(
                GetCSSPropertyBackgroundColor()),
            green)
      << "Transitions are not started and @starting-style does not apply in "
         "display:none";
}

TEST_F(StyleEngineTest, UseCountCSSAnchorPositioning) {
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSAnchorPositioning));

  SetBodyInnerHTML("<style>#foo { top: anchor(top); }");
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSAnchorPositioning));

  ClearUseCounter(WebFeature::kCSSAnchorPositioning);
  SetBodyInnerHTML("<style>#foo { width: anchor-size(width); }");
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSAnchorPositioning));

  ClearUseCounter(WebFeature::kCSSAnchorPositioning);
  SetBodyInnerHTML("<style>@position-try --pf {}</style>");
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSAnchorPositioning));
}

TEST_F(StyleEngineTest, EnsureAppRegionTriggersRelayout) {
  frame_test_helpers::WebViewHelper web_view_helper;
  WebViewImpl* web_view_impl = web_view_helper.Initialize();
  web_view_impl->SetSupportsDraggableRegions(true);
  web_view_impl->MainFrameWidget()->UpdateAllLifecyclePhases(
      DocumentUpdateReason::kTest);

  Document* document =
      To<LocalFrame>(web_view_impl->GetPage()->MainFrame())->GetDocument();
  document->body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <head>
    <style>
      .drag {
        app-region: drag
      }
      .no-drag {
        app-region: no-drag
      }
    </style>
    </head>
    <body>
       <div id="drag-region"></div>
    </body>
  )HTML");

  Element* drag_element = document->getElementById(AtomicString("drag-region"));

  auto regions = document->DraggableRegions();
  auto it =
      std::find_if(regions.begin(), regions.end(),
                   [](blink::DraggableRegionValue s) { return s.draggable; });
  EXPECT_EQ(it, regions.end()) << "There should be no drag regions";

  drag_element->classList().Add(AtomicString("drag"));
  web_view_impl->MainFrameWidget()->UpdateAllLifecyclePhases(
      DocumentUpdateReason::kTest);

  regions = document->DraggableRegions();
  it = std::find_if(regions.begin(), regions.end(),
                    [](blink::DraggableRegionValue s) { return s.draggable; });
  EXPECT_NE(it, regions.end()) << "There should be one drag region";

  drag_element->classList().Add(AtomicString("no-drag"));
  web_view_impl->MainFrameWidget()->UpdateAllLifecyclePhases(
      DocumentUpdateReason::kTest);

  regions = document->DraggableRegions();
  it = std::find_if(regions.begin(), regions.end(),
                    [](blink::DraggableRegionValue s) { return s.draggable; });

  EXPECT_EQ(it, regions.end()) << "There should be no drag regions";
}

TEST_F(StyleEngineTest, ForcedColorsLightDark) {
  ScopedForcedColorsForTest scoped_feature(true);
  ColorSchemeHelper color_scheme_helper(GetDocument());
  color_scheme_helper.SetInForcedColors(GetDocument(),
                                        /*in_forced_colors=*/true);
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      :root { color-scheme: light only; }
      #light-dark {
        color: light-dark(GrayText, red);
      }
      #reference {
        color: GrayText;
      }
    </style>
    <div id="light-dark"></div>
    <div id="reference"></div>
  )HTML");
  UpdateAllLifecyclePhases();

  const ComputedStyle& light_dark =
      GetElementById("light-dark")->ComputedStyleRef();
  const ComputedStyle& reference =
      GetElementById("reference")->ComputedStyleRef();

  EXPECT_EQ(light_dark.VisitedDependentColor(GetCSSPropertyColor()),
            reference.VisitedDependentColor(GetCSSPropertyColor()));
}

TEST_F(StyleEngineTest, UseCountMediaQueryRangeSyntax) {
  EXPECT_FALSE(IsUseCounted(WebFeature::kMediaQueryRangeSyntax));

  ClearUseCounter(WebFeature::kMediaQueryRangeSyntax);
  SetBodyInnerHTML("<style>@media (width: 1px){}</style>");
  EXPECT_FALSE(IsUseCounted(WebFeature::kMediaQueryRangeSyntax));

  ClearUseCounter(WebFeature::kMediaQueryRangeSyntax);
  SetBodyInnerHTML("<style>@media (width = 1px){}</style>");
  EXPECT_TRUE(IsUseCounted(WebFeature::kMediaQueryRangeSyntax));

  ClearUseCounter(WebFeature::kMediaQueryRangeSyntax);
  SetBodyInnerHTML("<style>@media ((width: 1px) and (height: 1px)){}</style>");
  EXPECT_FALSE(IsUseCounted(WebFeature::kMediaQueryRangeSyntax));

  ClearUseCounter(WebFeature::kMediaQueryRangeSyntax);
  SetBodyInnerHTML("<style>@media (width){}</style>");
  EXPECT_FALSE(IsUseCounted(WebFeature::kMediaQueryRangeSyntax));

  ClearUseCounter(WebFeature::kMediaQueryRangeSyntax);
  SetBodyInnerHTML("<style>@media (width < 1px){}</style>");
  EXPECT_TRUE(IsUseCounted(WebFeature::kMediaQueryRangeSyntax));

  ClearUseCounter(WebFeature::kMediaQueryRangeSyntax);
  SetBodyInnerHTML("<style>@media (1px < width){}</style>");
  EXPECT_TRUE(IsUseCounted(WebFeature::kMediaQueryRangeSyntax));

  ClearUseCounter(WebFeature::kMediaQueryRangeSyntax);
  SetBodyInnerHTML("<style>@media (1px < width < 2px){}</style>");
  EXPECT_TRUE(IsUseCounted(WebFeature::kMediaQueryRangeSyntax));
}

TEST_F(StyleEngineTest, CreateUnconnectedRuleSet) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style id=style>
      .a { color: green; }
      .a { width: 100px; }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();

  CSSStyleSheet* sheet = To<HTMLStyleElement>(GetElementById("style"))->sheet();
  ASSERT_TRUE(sheet);
  EXPECT_TRUE(sheet->Contents()->HasRuleSet());

  sheet->Contents()->ClearRuleSet();
  EXPECT_FALSE(sheet->Contents()->HasRuleSet());

  RuleSet* rule_set =
      GetStyleEngine().CreateUnconnectedRuleSet(*sheet, /*mixins=*/{});
  ASSERT_TRUE(rule_set);
  rule_set->AssertCompacted();
  EXPECT_EQ(2u, rule_set->ClassRules(AtomicString("a")).size());

  // As the above RuleSet is unconnected, it should not have affected
  // the RuleSet held by StyleSheetContents.
  EXPECT_FALSE(sheet->Contents()->HasRuleSet());
}

TEST_F(StyleEngineTest, CreateUnconnectedRuleSetMedia) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style id=style media=print>
      .a { color: green; }
      .a { width: 100px; }
    </style>
  )HTML");
  UpdateAllLifecyclePhases();
  CSSStyleSheet* sheet = To<HTMLStyleElement>(GetElementById("style"))->sheet();
  EXPECT_FALSE(
      GetStyleEngine().CreateUnconnectedRuleSet(*sheet, /*mixins=*/{}));
}

TEST_F(StyleEngineTest, HasComplexSafeAreaConstraints) {
  ScopedUpdateComplexSafaAreaConstraintsForTest
      update_complex_safe_area_constraints(true);

  // (a) Any styles that are not 'bottom' anchored, should not have complex
  // safe area constraints.

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div style="padding-bottom: 30px" />
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(GetStyleEngine().HasComplexSafeAreaConstraints());

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div style="padding-bottom: env(safe-area-inset-bottom)" />
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(GetStyleEngine().HasComplexSafeAreaConstraints());

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div style="height: calc(env(safe-area-inset-bottom) + 30px)" />
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(GetStyleEngine().HasComplexSafeAreaConstraints());

  // (b) Any styles that are 'bottom' anchored, may have complex safe area
  // constraints depending on the following usages.

  // When no style properties use env(safe-area-inset-bottom), there are no
  // complex safe area constraints.
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div style="bottom: 5px; padding-bottom: 30px" />
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(GetStyleEngine().HasComplexSafeAreaConstraints());

  // When a style property other than 'bottom' uses env(safe-area-inset-bottom),
  // there are complex safe area constraints.
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div style="bottom: 5px; padding-bottom: env(safe-area-inset-bottom)" />
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(GetStyleEngine().HasComplexSafeAreaConstraints());

  // When the 'bottom' style property uses env(safe-area-inset-bottom)
  // as defined under 'IsBottomRelativeToSafeAreaInset' in
  // computed_style_extra_fields.json5, this is considered a "fast-path"
  // and there are no complex safe area constraints.
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div style="bottom: env(safe-area-inset-bottom)" />
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(GetStyleEngine().HasComplexSafeAreaConstraints());

  // When a style property other than 'bottom' uses calc() with
  // env(safe-area-inset-bottom), there are complex safe area constraints.
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div style="bottom: 5px; height: calc(env(safe-area-inset-bottom) + 30px)" />
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(GetStyleEngine().HasComplexSafeAreaConstraints());
}

TEST_F(StyleEngineTest, HasComplexSafaAreaConstraintsNestedBottom) {
  ScopedUpdateComplexSafaAreaConstraintsForTest
      update_complex_safe_area_constraints(true);

  // Any styles that are nested in a 'bottom' anchored element, may have
  // complex safe area constraints depending on the following usages.

  // When no style properties use env(safe-area-inset-bottom), there are no
  // complex safe area constraints.
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div style="bottom: 5px">
      <div style="padding-bottom: 30px" />
    </div>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(GetStyleEngine().HasComplexSafeAreaConstraints());

  // When a style property other than 'bottom' uses env(safe-area-inset-bottom),
  // there are complex safe area constraints.
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div style="bottom: 5px">
      <div style="padding-bottom: env(safe-area-inset-bottom)" />
    </div>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(GetStyleEngine().HasComplexSafeAreaConstraints());

  // When the 'bottom' style property uses env(safe-area-inset-bottom)
  // as defined under 'IsBottomRelativeToSafeAreaInset' in
  // computed_style_extra_fields.json5, this is considered a "fast-path"
  // and there are no complex safe area constraints.
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div style="bottom: 5px">
      <div style="env(safe-area-inset-bottom)" />
    </div>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(GetStyleEngine().HasComplexSafeAreaConstraints());

  // When a style property other than 'bottom' uses calc() with
  // env(safe-area-inset-bottom), there are complex safe area constraints.
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div style="bottom: 5px">
      <div style="height: calc(env(safe-area-inset-bottom) + 30px)" />
    </div>
  )HTML");
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(GetStyleEngine().HasComplexSafeAreaConstraints());
}

TEST_F(StyleEngineTest, ScrollStateUseCounter) {
  EXPECT_FALSE(
      IsWebDXFeatureCounted(WebDXFeature::kContainerScrollStateQueries));

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<style> @container scroll-state(stuck) { * { color: pink } } </style>");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(
      IsWebDXFeatureCounted(WebDXFeature::kContainerScrollStateQueries));

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<style> @container not scroll-state(stuck) { * { color: pink } } "
      "</style>");
  UpdateAllLifecyclePhases();
  EXPECT_FALSE(
      IsWebDXFeatureCounted(WebDXFeature::kContainerScrollStateQueries));

  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(
      "<style> #notfound { container-type: scroll-state } </style>");
  UpdateAllLifecyclePhases();
  EXPECT_TRUE(
      IsWebDXFeatureCounted(WebDXFeature::kContainerScrollStateQueries));
  ClearWebDXFeatureCounter(WebDXFeature::kContainerScrollStateQueries);
}

TEST_F(StyleEngineTest, UpdateRootFontRelativeUnits_NoRecalcForNonInherited) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      :root { font-family: sans-serif; font-size: 16px; }
      div { width: 10rem; height: 100ch; }
    </style>
    <div></div>
    <div></div>
    <div></div>
    <div></div>
    <div></div>
    <div></div>
    <div></div>
    <div></div>
    <div></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  // Verify that the document is using root font-relative units (rem).
  ASSERT_TRUE(GetStyleEngine().UsesRootRelativeUnits())
      << "Document should be using root font-relative units (rem)";
  // Also verify glyph-relative units (ch) are tracked.
  ASSERT_TRUE(GetStyleEngine().UsesGlyphRelativeUnits())
      << "Document should be using glyph-relative units (ch)";

  unsigned before_count = GetStyleEngine().StyleForElementCount();

  Element* root = GetDocument().documentElement();
  ASSERT_TRUE(root);
  root->SetInlineStyleProperty(CSSPropertyID::kBackgroundColor, "green");

  UpdateAllLifecyclePhasesForTest();

  unsigned after_count = GetStyleEngine().StyleForElementCount();

  // Only the root element should be restyled since background-color is
  // non-inherited and doesn't affect font metrics (which would impact rem/ch).
  EXPECT_EQ(1u, after_count - before_count)
      << "Changing root background-color should not trigger recalc cascade for "
         "descendant elements using rem/ch units";
}

TEST_F(StyleEngineTest, TestRandomValueCacheCleanedWhenElementIsGone) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id='test'></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* element = GetElementById("test");

  RandomCacheKey* random_value_sharing = MakeGarbageCollected<RandomCacheKey>(
      AtomicString("--ident"), RandomCacheKey::ElementScoped(false),
      g_null_atom);
  GetStyleEngine().GetCachedRandomBaseValue(*random_value_sharing, element);
  RandomCacheKey* random_value_sharing_element_shared =
      MakeGarbageCollected<RandomCacheKey>(AtomicString("--ident"),
                                           RandomCacheKey::ElementScoped(true),
                                           g_null_atom);
  GetStyleEngine().GetCachedRandomBaseValue(
      *random_value_sharing_element_shared, element);

  EXPECT_EQ(GetRandomBaseValueCacheSize(), 2);

  element->remove();
  ThreadState::Current()->CollectAllGarbageForTesting(
      ThreadState::StackState::kNoHeapPointers);

  EXPECT_EQ(GetRandomBaseValueCacheSize(), 1);
}

// Regression test for crbug.com/406525485: SetActive() on a display:contents
// element without :active rules should not trigger unnecessary style recalc.
TEST_F(StyleEngineTest, DisplayContentsSetActiveNoUnnecessaryRecalc) {
  SetBodyInnerHTML(R"HTML(
    <style>
      ::highlight(test-highlight) { background-color: yellow; }
    </style>
    <div id="container" style="display: contents">
      <span id="child">Highlighted text</span>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* container = GetElementById("container");
  Element* child = GetElementById("child");
  ASSERT_TRUE(container);
  ASSERT_TRUE(child);
  ASSERT_FALSE(container->GetLayoutObject());
  ASSERT_TRUE(child->GetLayoutObject());

  unsigned start_count = GetStyleEngine().StyleForElementCount();
  container->SetActive(true);
  UpdateAllLifecyclePhasesForTest();
  unsigned element_count =
      GetStyleEngine().StyleForElementCount() - start_count;
  // No :active rules match the container, so no style resolutions should occur.
  EXPECT_EQ(0U, element_count);

  start_count = GetStyleEngine().StyleForElementCount();
  container->SetActive(false);
  UpdateAllLifecyclePhasesForTest();
  element_count = GetStyleEngine().StyleForElementCount() - start_count;
  EXPECT_EQ(0U, element_count);
}

// Verify that SetActive() still works correctly for display:contents elements
// when :active rules DO match.
TEST_F(StyleEngineTest, DisplayContentsSetActiveWithActiveRules) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #container:active { color: red; }
    </style>
    <div id="container" style="display: contents">
      <span id="child">Text</span>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* container = GetElementById("container");
  ASSERT_TRUE(container);
  ASSERT_FALSE(container->GetLayoutObject());

  unsigned start_count = GetStyleEngine().StyleForElementCount();
  container->SetActive(true);
  UpdateAllLifecyclePhasesForTest();
  unsigned element_count =
      GetStyleEngine().StyleForElementCount() - start_count;
  // :active rule matches container, so style resolution should happen.
  EXPECT_GT(element_count, 0U);
}

TEST_F(StyleEngineTest, StyleSheetCacheShortAndLongText) {
  StyleEngine& engine = GetStyleEngine();
  const CSSParserContext* context =
      MakeGarbageCollected<CSSParserContext>(GetDocument());

  // 1. Short text (< 1024 chars).
  String short_text = "div { color: red; }";
  EXPECT_EQ(nullptr,
            engine.FindStyleSheetContents(
                short_text, context, StyleEngine::StyleSheetCache::kAuthor));

  auto* short_contents =
      MakeGarbageCollected<StyleSheetContents>(context, NullUrl());
  short_contents->ParseString(short_text, /*allow_import_rules=*/false);
  engine.AddStyleSheetContents(short_text, short_contents,
                               StyleEngine::StyleSheetCache::kAuthor);

  StyleSheetContents* found_short = engine.FindStyleSheetContents(
      short_text, context, StyleEngine::StyleSheetCache::kAuthor);
  EXPECT_EQ(short_contents, found_short);
  EXPECT_TRUE(found_short->IsUsedFromTextCache());

  // 2. Long text (>= 1024 chars, exercising FastHash).
  StringBuilder sb;
  for (int i = 0; i < 60; ++i) {
    sb.Append(".class_");
    sb.AppendNumber(i);
    sb.Append(" { margin: 10px; padding: 5px; color: blue; }\n");
  }
  String long_text = sb.ReleaseString();
  ASSERT_GE(long_text.length(), 1024u);

  EXPECT_EQ(nullptr,
            engine.FindStyleSheetContents(
                long_text, context, StyleEngine::StyleSheetCache::kAuthor));

  auto* long_contents =
      MakeGarbageCollected<StyleSheetContents>(context, NullUrl());
  long_contents->ParseString(long_text, /*allow_import_rules=*/false);
  engine.AddStyleSheetContents(long_text, long_contents,
                               StyleEngine::StyleSheetCache::kAuthor);

  StyleSheetContents* found_long = engine.FindStyleSheetContents(
      long_text, context, StyleEngine::StyleSheetCache::kAuthor);
  EXPECT_EQ(long_contents, found_long);
  EXPECT_TRUE(found_long->IsUsedFromTextCache());
}

TEST_F(StyleEngineTest, StyleSheetCacheRejectsInvalidAndMismatchedBaseURL) {
  StyleEngine& engine = GetStyleEngine();
  const CSSParserContext* context =
      MakeGarbageCollected<CSSParserContext>(GetDocument());

  // 1. Add null contents or uncacheable contents (e.g. with import rule).
  String text_with_import = "@import url('test.css'); div { color: green; }";
  auto* import_contents =
      MakeGarbageCollected<StyleSheetContents>(context, NullUrl());
  import_contents->ParseString(text_with_import, /*allow_import_rules=*/true);
  engine.AddStyleSheetContents(text_with_import, import_contents,
                               StyleEngine::StyleSheetCache::kAuthor);
  EXPECT_EQ(nullptr, engine.FindStyleSheetContents(
                         text_with_import, context,
                         StyleEngine::StyleSheetCache::kAuthor));

  // 2. Mismatched BaseURL / parser context.
  KURL other_base("https://other-domain.example.com/");
  auto* other_context =
      MakeGarbageCollected<CSSParserContext>(GetDocument(), other_base);
  auto* other_contents =
      MakeGarbageCollected<StyleSheetContents>(other_context, other_base);
  String text = "p { color: yellow; }";
  other_contents->ParseString(text, /*allow_import_rules=*/false);

  // Storing with other_context.
  engine.AddStyleSheetContents(text, other_contents,
                               StyleEngine::StyleSheetCache::kAuthor);

  // Querying with document context should not find it.
  EXPECT_EQ(nullptr, engine.FindStyleSheetContents(
                         text, context, StyleEngine::StyleSheetCache::kAuthor));
  // Querying with other_context should find it.
  EXPECT_EQ(other_contents,
            engine.FindStyleSheetContents(
                text, other_context, StyleEngine::StyleSheetCache::kAuthor));
}

TEST_F(StyleEngineTest, StyleSheetCacheNullAndInvalidContexts) {
  StyleEngine& engine = GetStyleEngine();
  const CSSParserContext* context =
      MakeGarbageCollected<CSSParserContext>(GetDocument());
  String text = "span { color: green; }";

  // 1. Find with null parser_context returns nullptr.
  EXPECT_EQ(nullptr, engine.FindStyleSheetContents(
                         text, nullptr, StyleEngine::StyleSheetCache::kAuthor));

  // 2. Add with null contents or null parser_context does nothing.
  engine.AddStyleSheetContents(text, nullptr,
                               StyleEngine::StyleSheetCache::kAuthor);
  EXPECT_EQ(nullptr, engine.FindStyleSheetContents(
                         text, context, StyleEngine::StyleSheetCache::kAuthor));

  // 3. Add valid contents.
  auto* contents = MakeGarbageCollected<StyleSheetContents>(context, NullUrl());
  contents->ParseString(text, /*allow_import_rules=*/false);
  engine.AddStyleSheetContents(text, contents,
                               StyleEngine::StyleSheetCache::kAuthor);
  EXPECT_EQ(contents,
            engine.FindStyleSheetContents(
                text, context, StyleEngine::StyleSheetCache::kAuthor));

  // 4. Invalidate cacheability (e.g. SetHasSyntacticallyValidCSSHeader(false)),
  // verify FindStyleSheetContents erases the entry and returns nullptr.
  contents->SetHasSyntacticallyValidCSSHeader(false);
  EXPECT_FALSE(contents->IsCacheableForStyleElement());
  EXPECT_EQ(nullptr, engine.FindStyleSheetContents(
                         text, context, StyleEngine::StyleSheetCache::kAuthor));
  // Subsequent find confirms entry was erased from the cache.
  EXPECT_EQ(nullptr, engine.FindStyleSheetContents(
                         text, context, StyleEngine::StyleSheetCache::kAuthor));
}

TEST_F(StyleEngineTest, StyleSheetCacheSeparatesUAShadowTree) {
  StyleEngine& engine = GetStyleEngine();
  const CSSParserContext* context =
      MakeGarbageCollected<CSSParserContext>(GetDocument());

  auto VerifySeparation = [&](const String& text) {
    auto* author_contents =
        MakeGarbageCollected<StyleSheetContents>(context, NullUrl());
    author_contents->ParseString(text, /*allow_import_rules=*/false);
    engine.AddStyleSheetContents(text, author_contents,
                                 StyleEngine::StyleSheetCache::kAuthor);

    EXPECT_EQ(author_contents,
              engine.FindStyleSheetContents(
                  text, context, StyleEngine::StyleSheetCache::kAuthor));
    EXPECT_EQ(nullptr,
              engine.FindStyleSheetContents(
                  text, context, StyleEngine::StyleSheetCache::kUAShadowTree));

    auto* ua_contents =
        MakeGarbageCollected<StyleSheetContents>(context, NullUrl());
    ua_contents->ParseString(text, /*allow_import_rules=*/false);
    engine.AddStyleSheetContents(text, ua_contents,
                                 StyleEngine::StyleSheetCache::kUAShadowTree);

    EXPECT_EQ(ua_contents,
              engine.FindStyleSheetContents(
                  text, context, StyleEngine::StyleSheetCache::kUAShadowTree));
    EXPECT_EQ(author_contents,
              engine.FindStyleSheetContents(
                  text, context, StyleEngine::StyleSheetCache::kAuthor));
  };

  VerifySeparation("div { color: red; }");

  StringBuilder sb;
  for (int i = 0; i < 60; ++i) {
    sb.Append(".ua_sep_");
    sb.AppendNumber(i);
    sb.Append(" { margin: 10px; padding: 5px; color: blue; }\n");
  }
  String long_text = sb.ReleaseString();
  ASSERT_GE(long_text.length(), 1024u);
  VerifySeparation(long_text);
}

TEST_F(StyleEngineTest, NoThrowawayMarkerStyleForListStyleNone) {
  SetBodyInnerHTML(R"HTML(
    <style>
      ul { list-style: none; }
      .green { color: green; }
      .with-content::marker { content: "+"; }
      #str { list-style-type: "*"; }
    </style>
    <ul>
      <li id="none"><span id="child"></span></li>
      <li id="str"></li>
      <li id="content" class="with-content"></li>
    </ul>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* none = GetElementById("none");
  Element* child = GetElementById("child");
  Element* str = GetElementById("str");
  Element* content = GetElementById("content");

  // A list item with neither a list-style nor ::marker rules has no marker;
  // a list-style-type or ::marker 'content' alone is enough to generate one.
  EXPECT_FALSE(none->GetPseudoElement(kPseudoIdMarker));
  EXPECT_TRUE(str->GetPseudoElement(kPseudoIdMarker));
  EXPECT_TRUE(content->GetPseudoElement(kPseudoIdMarker));

  // Restyling a descendant of the markerless list item must not compute (and
  // throw away) a ::marker style for the list item; only #child is resolved.
  unsigned start_count = GetStyleEngine().StyleForElementCount();
  child->classList().Add(AtomicString("green"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(1u, GetStyleEngine().StyleForElementCount() - start_count);
  EXPECT_FALSE(none->GetPseudoElement(kPseudoIdMarker));

  // A (non-independent) inherited change on the list item recalculates the
  // list item and its child, but still no ::marker.
  start_count = GetStyleEngine().StyleForElementCount();
  none->SetInlineStyleProperty(CSSPropertyID::kFontSize, "20px");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(2u, GetStyleEngine().StyleForElementCount() - start_count);
  EXPECT_FALSE(none->GetPseudoElement(kPseudoIdMarker));

  // Giving it a list-style-type generates the marker as usual ...
  none->SetInlineStyleProperty(CSSPropertyID::kListStyleType, "disc");
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(none->GetPseudoElement(kPseudoIdMarker));
  EXPECT_TRUE(none->GetPseudoElement(kPseudoIdMarker)->GetLayoutObject());

  // ... and so does a ::marker rule with 'content', even with no list-style.
  none->RemoveInlineStyleProperty(CSSPropertyID::kListStyleType);
  none->classList().Add(AtomicString("with-content"));
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(none->GetPseudoElement(kPseudoIdMarker));
  EXPECT_TRUE(none->GetPseudoElement(kPseudoIdMarker)->GetLayoutObject());
}

using StyleEngineDeathTest = StyleEngineTest;

TEST_F(StyleEngineDeathTest, RebuildLayoutTreeForbidsSlotAssignmentRecalc) {
  SetBodyInnerHTML(R"HTML(
    <div id="host">
      <div id="slotted" slot="s"></div>
    </div>
  )HTML");
  Element* host = GetElementById("host");
  Element* slotted = GetElementById("slotted");
  ASSERT_TRUE(host);
  ASSERT_TRUE(slotted);
  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes(
      R"HTML(<slot name="s"></slot>)HTML");
  UpdateAllLifecyclePhases();

  EXPECT_CHECK_DEATH_WITH(
      {
        GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
        slotted->SetNeedsReattachLayoutTree();
        shadow_root.SetNeedsAssignmentRecalc();
        GetStyleEngine().RebuildLayoutTree();
      },
      "recalc-forbidden");
}

namespace {

void AddMediaQueryStyleSheetToTextTrack(Document& document, TextTrack& track) {
  auto* contents = MakeGarbageCollected<StyleSheetContents>(
      MakeGarbageCollected<CSSParserContext>(document));
  contents->ParseString("@media (prefers-color-scheme: dark) {}");
  ASSERT_TRUE(contents->HasMediaQueries());
  HeapVector<Member<CSSStyleSheet>> sheets;
  sheets.push_back(MakeGarbageCollected<CSSStyleSheet>(contents, document));
  track.SetCSSStyleSheets(std::move(sheets));
}

}  // namespace

TEST_F(StyleEngineSimTest,
       TextTrackStyleEngineRegistrationAcrossDocumentAdoption) {
  SimRequest main_resource("https://example.com/", "text/html");
  SimRequest frame_resource("https://example.com/frame.html", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <iframe id="f" src="https://example.com/frame.html"></iframe>
    <div id="host"></div>
  )HTML");
  frame_resource.Complete("<!doctype html><body></body>");
  test::RunPendingTasks();
  Compositor().BeginFrame();

  auto* iframe = To<HTMLIFrameElement>(GetElementById("f"));
  Document* child_doc = iframe->contentDocument();
  ASSERT_TRUE(child_doc);
  StyleEngine& parent_engine = GetDocument().GetStyleEngine();
  StyleEngine& child_engine = child_doc->GetStyleEngine();

  // Disconnected video in child_doc must not register its showing track.
  auto* video =
      To<HTMLMediaElement>(child_doc->CreateRawElement(html_names::kVideoTag));
  Element* track_el = child_doc->CreateRawElement(html_names::kTrackTag);
  video->AppendChild(track_el);
  TextTrack* track = video->textTracks()->AnonymousIndexedGetter(0);
  ASSERT_TRUE(track);
  AddMediaQueryStyleSheetToTextTrack(*child_doc, *track);
  track->setMode(V8TextTrackMode(V8TextTrackMode::Enum::kShowing));
  EXPECT_FALSE(StyleEngineTest::HasRegisteredTextTrack(child_engine, track));
  EXPECT_FALSE(StyleEngineTest::HasRegisteredTextTrack(parent_engine, track));

  // Connecting in child_doc registers in child_engine only.
  child_doc->body()->AppendChild(video);
  EXPECT_TRUE(StyleEngineTest::HasRegisteredTextTrack(child_engine, track));
  EXPECT_FALSE(StyleEngineTest::HasRegisteredTextTrack(parent_engine, track));
  Compositor().BeginFrame();

  // Build a cached RuleSet under child_doc's evaluator before adoption.
  StyleSheetContents* sheet_contents =
      track->GetCSSStyleSheets()[0]->Contents();
  sheet_contents->EnsureRuleSet(MediaQueryEvaluator(child_doc->GetFrame()),
                                /*mixins=*/{});
  ASSERT_TRUE(sheet_contents->HasRuleSet());

  // Adopting into the parent document transfers registration to parent_engine
  // and clears cached media-query RuleSets built under the old document.
  GetDocument().body()->AppendChild(video);
  EXPECT_FALSE(StyleEngineTest::HasRegisteredTextTrack(child_engine, track));
  EXPECT_TRUE(StyleEngineTest::HasRegisteredTextTrack(parent_engine, track));
  EXPECT_FALSE(sheet_contents->HasRuleSet());
  Compositor().BeginFrame();

  // Triggering a media query change on the iframe during parent style recalc
  // must not dirty the adopted video or leave pending recalc/layout state.
  iframe->SetInlineStyleProperty(CSSPropertyID::kColorScheme, "dark");
  Compositor().BeginFrame();
  EXPECT_FALSE(video->NeedsStyleRecalc());
  EXPECT_FALSE(GetDocument().body()->ChildNeedsStyleRecalc());
  EXPECT_FALSE(GetDocument().NeedsLayoutTreeUpdate());

  // Changing a media value on the parent document invalidates the adopted
  // video's track.
  parent_engine.MediaQueryAffectingValueChanged(MediaValueChange::kOther);
  EXPECT_TRUE(video->NeedsStyleRecalc());
  Compositor().BeginFrame();

  // Moving into a shadow tree in the parent document and back out preserves
  // accurate registration across connectivity transitions.
  Element* host = GetElementById("host");
  ShadowRoot& shadow = host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow.AppendChild(video);
  EXPECT_TRUE(StyleEngineTest::HasRegisteredTextTrack(parent_engine, track));

  video->remove();
  EXPECT_FALSE(StyleEngineTest::HasRegisteredTextTrack(parent_engine, track));
  parent_engine.MediaQueryAffectingValueChanged(MediaValueChange::kOther);
  EXPECT_FALSE(video->NeedsStyleRecalc());
}

TEST_F(StyleEngineSimTest,
       TextTrackStyleEngineRegistrationKindModeAndReparenting) {
  SimRequest main_resource("https://example.com/", "text/html");
  SimRequest frame_resource("https://example.com/frame.html", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <iframe id="f" src="https://example.com/frame.html"></iframe>
    <video id="parent-video"></video>
  )HTML");
  frame_resource.Complete("<!doctype html><body></body>");
  test::RunPendingTasks();
  Compositor().BeginFrame();

  auto* iframe = To<HTMLIFrameElement>(GetElementById("f"));
  Document* child_doc = iframe->contentDocument();
  ASSERT_TRUE(child_doc);
  StyleEngine& parent_engine = GetDocument().GetStyleEngine();
  StyleEngine& child_engine = child_doc->GetStyleEngine();
  auto* parent_video = To<HTMLMediaElement>(GetElementById("parent-video"));

  // Programmatic addTextTrack tracks register only when connected and showing.
  TextTrack* added_track = parent_video->addTextTrack(
      V8TextTrackKind(V8TextTrackKind::Enum::kSubtitles),
      /*label=*/g_empty_atom, /*language=*/g_empty_atom, ASSERT_NO_EXCEPTION);
  ASSERT_TRUE(added_track);
  EXPECT_FALSE(
      StyleEngineTest::HasRegisteredTextTrack(parent_engine, added_track));
  added_track->setMode(V8TextTrackMode(V8TextTrackMode::Enum::kShowing));
  EXPECT_TRUE(
      StyleEngineTest::HasRegisteredTextTrack(parent_engine, added_track));
  added_track->setMode(V8TextTrackMode(V8TextTrackMode::Enum::kHidden));
  EXPECT_FALSE(
      StyleEngineTest::HasRegisteredTextTrack(parent_engine, added_track));

  // Toggling <track kind> between non-visual (metadata) and visual (subtitles)
  // while showing updates registration and invalidates media queries.
  auto* child_video =
      To<HTMLMediaElement>(child_doc->CreateRawElement(html_names::kVideoTag));
  Element* track_el = child_doc->CreateRawElement(html_names::kTrackTag);
  track_el->setAttribute(html_names::kKindAttr, AtomicString("metadata"));
  child_video->AppendChild(track_el);
  child_doc->body()->AppendChild(child_video);
  TextTrack* track = child_video->textTracks()->AnonymousIndexedGetter(0);
  ASSERT_TRUE(track);
  AddMediaQueryStyleSheetToTextTrack(*child_doc, *track);
  track->setMode(V8TextTrackMode(V8TextTrackMode::Enum::kShowing));
  EXPECT_FALSE(StyleEngineTest::HasRegisteredTextTrack(child_engine, track));
  Compositor().BeginFrame();

  track_el->setAttribute(html_names::kKindAttr, AtomicString("subtitles"));
  EXPECT_TRUE(StyleEngineTest::HasRegisteredTextTrack(child_engine, track));
  EXPECT_TRUE(child_video->NeedsStyleRecalc());
  Compositor().BeginFrame();

  track_el->setAttribute(html_names::kKindAttr, AtomicString("metadata"));
  EXPECT_FALSE(StyleEngineTest::HasRegisteredTextTrack(child_engine, track));
  track_el->setAttribute(html_names::kKindAttr, AtomicString("subtitles"));
  EXPECT_TRUE(StyleEngineTest::HasRegisteredTextTrack(child_engine, track));
  Compositor().BeginFrame();

  // Reparenting <track> from child_video to parent_video transfers registration
  // and invalidates media queries on the new owner without leaving stale state
  // in child_engine.
  parent_video->AppendChild(track_el);
  EXPECT_FALSE(StyleEngineTest::HasRegisteredTextTrack(child_engine, track));
  EXPECT_TRUE(StyleEngineTest::HasRegisteredTextTrack(parent_engine, track));
  EXPECT_TRUE(parent_video->NeedsStyleRecalc());
  Compositor().BeginFrame();

  iframe->SetInlineStyleProperty(CSSPropertyID::kColorScheme, "dark");
  Compositor().BeginFrame();
  EXPECT_FALSE(parent_video->NeedsStyleRecalc());
  EXPECT_FALSE(GetDocument().NeedsLayoutTreeUpdate());
}

TEST_F(StyleEngineSimTest, TextTrackStyleEngineClearedOnDetach) {
  SimRequest main_resource("https://example.com/", "text/html");
  SimRequest frame_resource("https://example.com/frame.html", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <iframe id="f" src="https://example.com/frame.html"></iframe>
  )HTML");
  frame_resource.Complete("<!doctype html><body></body>");
  test::RunPendingTasks();
  Compositor().BeginFrame();

  auto* iframe = To<HTMLIFrameElement>(GetElementById("f"));
  Document* child_doc = iframe->contentDocument();
  ASSERT_TRUE(child_doc);
  StyleEngine& child_engine = child_doc->GetStyleEngine();

  auto* video =
      To<HTMLMediaElement>(child_doc->CreateRawElement(html_names::kVideoTag));
  Element* track_el = child_doc->CreateRawElement(html_names::kTrackTag);
  video->AppendChild(track_el);
  TextTrack* track = video->textTracks()->AnonymousIndexedGetter(0);
  ASSERT_TRUE(track);
  AddMediaQueryStyleSheetToTextTrack(*child_doc, *track);
  track->setMode(V8TextTrackMode(V8TextTrackMode::Enum::kShowing));
  child_doc->body()->AppendChild(video);
  EXPECT_TRUE(StyleEngineTest::HasRegisteredTextTrack(child_engine, track));
  Compositor().BeginFrame();

  // Detaching the iframe clears its StyleEngine's text_tracks_ and prevents
  // subsequent track changes in the inactive document from re-registering or
  // dirtying style.
  iframe->remove();
  EXPECT_FALSE(StyleEngineTest::HasRegisteredTextTrack(child_engine, track));

  track->setMode(V8TextTrackMode(V8TextTrackMode::Enum::kHidden));
  track->setMode(V8TextTrackMode(V8TextTrackMode::Enum::kShowing));
  EXPECT_FALSE(StyleEngineTest::HasRegisteredTextTrack(child_engine, track));

  child_engine.MediaQueryAffectingValueChanged(MediaValueChange::kOther);
  EXPECT_FALSE(video->NeedsStyleRecalc());
}

TEST_F(StyleEngineTest, InterleavedContainerReattachMultipleSubtrees) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #cq {
        container-type: inline-size;
        width: 100px;
      }
      @container (width > 150px) {
        .toggle {
          display: inline;
        }
      }
    </style>
    <div id="cq">
      <div>
        <div>
          <div id="a" class="toggle">a</div>
          <div id="b" class="toggle">b</div>
        </div>
        <div><div id="c" class="toggle">c</div></div>
      </div>
    </div>
  )HTML");
  UpdateAllLifecyclePhases();

  Element* cq = GetElementById("cq");
  Element* a = GetElementById("a");
  Element* b = GetElementById("b");
  Element* c = GetElementById("c");
  EXPECT_TRUE(a->GetLayoutObject()->IsLayoutBlock());
  EXPECT_TRUE(b->GetLayoutObject()->IsLayoutBlock());
  EXPECT_TRUE(c->GetLayoutObject()->IsLayoutBlock());

  cq->SetInlineStyleProperty(CSSPropertyID::kWidth, "200px");
  UpdateAllLifecyclePhases();

  EXPECT_TRUE(a->GetLayoutObject()->IsLayoutInline());
  EXPECT_TRUE(b->GetLayoutObject()->IsLayoutInline());
  EXPECT_TRUE(c->GetLayoutObject()->IsLayoutInline());
  EXPECT_FALSE(GetStyleEngine().NeedsLayoutTreeRebuild());
  EXPECT_FALSE(GetStyleEngine().NeedsStyleRecalc());
}

TEST_F(StyleEngineTest, InterleavedValidationRetrySkipsSizeContainerEffects) {
  GetDocument().body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #cq {
        container-type: inline-size;
        width: 100px;
      }
      #cq::selection {
        color: red;
      }
      @container (width > 150px) {
        #cq::selection {
          color: green;
        }
        #other {
          color: blue;
        }
        #img {
          content: linear-gradient(red, blue) linear-gradient(red, blue);
          content-visibility: hidden;
        }
      }
    </style>
    <div id="cq">
      <div id="other">other</div>
    </div>
  )HTML");
  // Build `<img>` with a child via DOM (HTML parser treats `<img>` as void)
  // so it becomes an ineligible `LayoutInline` and triggers a display-lock
  // validation retry inside `#cq`.
  Element* cq = GetElementById("cq");
  Element* img = GetDocument().CreateRawElement(html_names::kImgTag);
  img->setAttribute(html_names::kIdAttr, AtomicString("img"));
  Element* child = GetDocument().CreateRawElement(html_names::kSpanTag);
  child->setTextContent("visible");
  img->AppendChild(child);
  cq->AppendChild(img);
  UpdateAllLifecyclePhases();
  ASSERT_FALSE(img->GetDisplayLockContext());

  unsigned start_count = GetStyleEngine().StyleForElementCount();
  cq->SetInlineStyleProperty(CSSPropertyID::kWidth, "200px");
  UpdateAllLifecyclePhases();

  // Pass 0 resolves `#cq`, `#cq::selection` (twice: once during regular recalc
  // and once in `RecalcHighlightStylesForSizeContainer`), `#other`, and `#img`.
  // Pass 1 (display-lock validation retry) must only resolve `#img` and its
  // newly unlocked `<span>` child without re-running
  // `RecalcStyleForSizeContainer()` (which would resolve `#cq::selection` and
  // `#other` again).
  EXPECT_EQ(GetStyleEngine().StyleForElementCount() - start_count, 7u);
  ASSERT_TRUE(img->GetDisplayLockContext());
  EXPECT_FALSE(img->GetDisplayLockContext()->IsLocked());
  EXPECT_TRUE(img->GetDisplayLockContext()->IsForceUnlocked());
  EXPECT_TRUE(child->GetComputedStyle());
  EXPECT_TRUE(child->GetLayoutObject());
}

}  // namespace blink
