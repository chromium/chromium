// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/css/resolver/matched_properties_cache.h"

#include "base/rand_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_css_style_sheet_init.h"
#include "third_party/blink/renderer/core/css/css_property_name.h"
#include "third_party/blink/renderer/core/css/css_style_sheet.h"
#include "third_party/blink/renderer/core/css/css_test_helpers.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/css/resolver/style_builder.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver_state.h"
#include "third_party/blink/renderer/core/dom/pseudo_element.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/html/forms/html_text_area_element.h"
#include "third_party/blink/renderer/core/html/forms/text_control_inner_elements.h"
#include "third_party/blink/renderer/core/html/html_div_element.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/style/style_image.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/geometry/calculation_expression_node.h"
#include "third_party/blink/renderer/platform/geometry/calculation_value.h"
#include "third_party/blink/renderer/platform/geometry/length.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"

namespace blink {

using css_test_helpers::CreateVariableData;

class MatchedPropertiesCacheTestKey {
  STACK_ALLOCATED();

 public:
  explicit MatchedPropertiesCacheTestKey(String block_text,
                                         unsigned hash,
                                         const TreeScope& tree_scope)
      : key_(ParseBlock(block_text, tree_scope), hash) {}

  const MatchedPropertiesCache::Key& InnerKey() const { return key_; }

 private:
  const MatchResult& ParseBlock(String block_text,
                                const TreeScope& tree_scope) {
    auto* set = css_test_helpers::ParseDeclarationBlock(block_text);
    result_.BeginAddingAuthorRulesForTreeScope(tree_scope);
    result_.AddMatchedProperties(set, /*mixin_parameter_bindings=*/nullptr,
                                 {.origin = CascadeOrigin::kAuthor});
    return result_;
  }

  MatchResult result_;
  MatchedPropertiesCache::Key key_;
};

using TestKey = MatchedPropertiesCacheTestKey;

class MatchedPropertiesCacheTestCache {
  STACK_ALLOCATED();

 public:
  explicit MatchedPropertiesCacheTestCache(Document& document)
      : document_(document) {}

  ~MatchedPropertiesCacheTestCache() {
    // Required by DCHECK in ~MatchedPropertiesCache.
    cache_.Clear();
  }

  void Add(const TestKey& key,
           const ComputedStyle& style,
           const ComputedStyle& parent_style,
           const ComputedStyle* originating_element_style = nullptr) {
    cache_.Add(key.InnerKey(), {ElementType::kHTMLBodyElement}, &style,
               &parent_style, /*layout_parent_style=*/&parent_style,
               originating_element_style);
  }

  MatchedPropertiesCache::FindResult Find(
      const TestKey& key,
      const ComputedStyle& style,
      const ComputedStyle& parent_style,
      const ComputedStyle* originating_element_style = nullptr,
      const StyleRecalcContext* style_recalc_context = nullptr,
      PseudoId pseudo_id = kPseudoIdNone,
      Element* element = nullptr) {
    StyleRequest style_request(&parent_style);
    style_request.pseudo_id = pseudo_id;
    style_request.originating_element_style = originating_element_style;
    style_request.layout_parent_override = &parent_style;
    StyleResolverState state(document_, element ? *element : *document_.body(),
                             style_recalc_context, style_request);
    state.CreateNewClonedStyle(style);
    return cache_.Find(key.InnerKey(), {ElementType::kHTMLBodyElement},
                       pseudo_id, state);
  }

 private:
  MatchedPropertiesCache cache_;
  Document& document_;
};

using TestCache = MatchedPropertiesCacheTestCache;

class MatchedPropertiesCacheTest : public PageTestBase {
 public:
  const ComputedStyle& InitialStyle() {
    return GetDocument().GetStyleResolver().InitialStyle();
  }
  ComputedStyleBuilder CreateStyleBuilder() {
    return GetDocument().GetStyleResolver().CreateComputedStyleBuilder();
  }
};

TEST_F(MatchedPropertiesCacheTest, Miss) {
  TestCache cache(GetDocument());
  TestKey key("color:red", 1, GetDocument());
  const auto& style = InitialStyle();
  const auto& parent = InitialStyle();

  EXPECT_FALSE(cache.Find(key, style, parent));
}

TEST_F(MatchedPropertiesCacheTest, Hit) {
  TestCache cache(GetDocument());
  TestKey key("color:red", 1, GetDocument());

  const auto& style = InitialStyle();
  const auto& parent = InitialStyle();

  cache.Add(key, style, parent);
  EXPECT_TRUE(cache.Find(key, style, parent));
}

TEST_F(MatchedPropertiesCacheTest, HitOnlyForAddedEntry) {
  TestCache cache(GetDocument());

  const auto& style = InitialStyle();
  const auto& parent = InitialStyle();

  TestKey key1("color:red", 1, GetDocument());
  TestKey key2("display:block", 2, GetDocument());

  cache.Add(key1, style, parent);

  EXPECT_TRUE(cache.Find(key1, style, parent));
  EXPECT_FALSE(cache.Find(key2, style, parent));
}

TEST_F(MatchedPropertiesCacheTest, EnsuredInDisplayNone) {
  TestCache cache(GetDocument());

  const auto& style = InitialStyle();
  const auto& parent = InitialStyle();
  ComputedStyleBuilder ensured_parent_builder = CreateStyleBuilder();
  ensured_parent_builder.SetIsEnsuredInDisplayNone(true);
  const auto* ensured_parent = ensured_parent_builder.TakeStyle();

  TestKey key1("display:block", 1, GetDocument());

  cache.Add(key1, style, *ensured_parent);
  EXPECT_FALSE(cache.Find(key1, style, parent));
  EXPECT_TRUE(cache.Find(key1, style, *ensured_parent));

  cache.Add(key1, style, parent);
  EXPECT_TRUE(cache.Find(key1, style, parent));
  EXPECT_TRUE(cache.Find(key1, style, *ensured_parent));
}

TEST_F(MatchedPropertiesCacheTest, WritingModeDependency) {
  TestCache cache(GetDocument());

  auto parent_builder_a = CreateStyleBuilder();
  parent_builder_a.SetWritingMode(WritingMode::kHorizontalTb);
  auto parent_builder_b = CreateStyleBuilder();
  parent_builder_b.SetWritingMode(WritingMode::kVerticalRl);

  const auto* parent_a = parent_builder_a.TakeStyle();
  const auto* parent_b = parent_builder_b.TakeStyle();

  const auto& style_a = InitialStyle();
  const auto& style_b = InitialStyle();

  TestKey key("display:block", 1, GetDocument());

  cache.Add(key, style_a, *parent_a);
  EXPECT_TRUE(cache.Find(key, style_a, *parent_a));
  EXPECT_TRUE(cache.Find(key, style_b, *parent_a));
  EXPECT_FALSE(cache.Find(key, style_b, *parent_b));
}

TEST_F(MatchedPropertiesCacheTest, DirectionDependency) {
  TestCache cache(GetDocument());

  auto parent_builder_a = CreateStyleBuilder();
  parent_builder_a.SetDirection(TextDirection::kLtr);
  auto parent_builder_b = CreateStyleBuilder();
  parent_builder_b.SetDirection(TextDirection::kRtl);

  const auto* parent_a = parent_builder_a.TakeStyle();
  const auto* parent_b = parent_builder_b.TakeStyle();

  const auto& style_a = InitialStyle();
  const auto& style_b = InitialStyle();

  TestKey key("display:block", 1, GetDocument());

  cache.Add(key, style_a, *parent_a);
  EXPECT_TRUE(cache.Find(key, style_a, *parent_a));
  EXPECT_TRUE(cache.Find(key, style_b, *parent_a));
  EXPECT_FALSE(cache.Find(key, style_b, *parent_b));
}

TEST_F(MatchedPropertiesCacheTest, ColorSchemeDependency) {
  TestCache cache(GetDocument());

  auto builder = CreateStyleBuilder();
  builder.SetColorScheme({AtomicString("light")});
  const auto* parent_a = builder.TakeStyle();

  builder = CreateStyleBuilder();
  builder.SetColorScheme({AtomicString("dark")});
  const auto* parent_b = builder.TakeStyle();

  const auto& style_a = InitialStyle();
  const auto& style_b = InitialStyle();

  TestKey key("display:block", 1, GetDocument());

  cache.Add(key, style_a, *parent_a);
  EXPECT_TRUE(cache.Find(key, style_a, *parent_a));
  EXPECT_TRUE(cache.Find(key, style_b, *parent_a));
  EXPECT_FALSE(cache.Find(key, style_b, *parent_b));
}

TEST_F(MatchedPropertiesCacheTest, VariableDependency) {
  TestCache cache(GetDocument());

  auto parent_builder_a = CreateStyleBuilder();
  auto parent_builder_b = CreateStyleBuilder();
  parent_builder_a.SetVariableData(AtomicString("--x"),
                                   CreateVariableData("1px"), true);
  parent_builder_b.SetVariableData(AtomicString("--x"),
                                   CreateVariableData("2px"), true);
  const auto* parent_a = parent_builder_a.TakeStyle();
  const auto* parent_b = parent_builder_b.TakeStyle();

  auto style_builder_a = CreateStyleBuilder();
  auto style_builder_b = CreateStyleBuilder();
  const auto* style_a = style_builder_a.TakeStyle();
  const auto* style_b = style_builder_b.TakeStyle();

  TestKey key("top:var(--x)", 1, GetDocument());
  cache.Add(key, *style_a, *parent_a);
  EXPECT_TRUE(cache.Find(key, *style_a, *parent_a));
  EXPECT_TRUE(cache.Find(key, *style_b, *parent_a));
  EXPECT_FALSE(cache.Find(key, *style_b, *parent_b));
}

TEST_F(MatchedPropertiesCacheTest, VariableDependencyNoVars) {
  TestCache cache(GetDocument());

  const auto& parent_a = InitialStyle();
  const auto& parent_b = InitialStyle();

  auto style_builder_a = CreateStyleBuilder();
  auto style_builder_b = CreateStyleBuilder();
  const auto* style_a = style_builder_a.TakeStyle();
  const auto* style_b = style_builder_b.TakeStyle();

  TestKey key("top:var(--x)", 1, GetDocument());

  cache.Add(key, *style_a, parent_a);
  // parent_a/b both have no variables, so this should be a cache hit.
  EXPECT_TRUE(cache.Find(key, *style_a, parent_a));
  EXPECT_TRUE(cache.Find(key, *style_b, parent_a));
  EXPECT_TRUE(cache.Find(key, *style_b, parent_b));
}

TEST_F(MatchedPropertiesCacheTest, HighlightStyleGetsVariablesFromOriginating) {
  TestCache cache(GetDocument());

  auto parent_builder_a = CreateStyleBuilder();
  auto parent_builder_b = CreateStyleBuilder();
  parent_builder_a.SetVariableData(AtomicString("--x"),
                                   CreateVariableData("red"), true);
  parent_builder_b.SetVariableData(AtomicString("--x"),
                                   CreateVariableData("green"), true);
  const auto* originating_a = parent_builder_a.CloneStyle();
  const auto* originating_b = parent_builder_b.CloneStyle();
  const auto* parent_a = parent_builder_a.TakeStyle();
  const auto* parent_b = parent_builder_b.TakeStyle();

  auto style_builder_a = CreateStyleBuilder();
  const auto* style_a = style_builder_a.TakeStyle();

  TestKey key("color:var(--x)", 1, GetDocument());
  cache.Add(key, *style_a, *parent_a, originating_a);
  EXPECT_TRUE(cache.Find(key, *style_a, *parent_a, originating_a, nullptr,
                         kPseudoIdHighlight));
  EXPECT_TRUE(cache.Find(key, *style_a, *parent_b, originating_a, nullptr,
                         kPseudoIdHighlight));
  EXPECT_FALSE(cache.Find(key, *style_a, *parent_a, originating_b, nullptr,
                          kPseudoIdHighlight));
  EXPECT_FALSE(cache.Find(key, *style_a, *parent_b, originating_b, nullptr,
                          kPseudoIdHighlight));
}

TEST_F(MatchedPropertiesCacheTest,
       HighlightStyleCurrentColorDependsOnOriginatingColor) {
  TestCache cache(GetDocument());

  auto orig_builder_a = CreateStyleBuilder();
  orig_builder_a.SetColor(StyleColor(Color::FromRGB(1, 2, 3)));
  orig_builder_a.SetInternalVisitedColor(StyleColor(Color::FromRGB(4, 5, 6)));
  const auto* orig_a = orig_builder_a.TakeStyle();

  auto orig_builder_b = CreateStyleBuilder();
  orig_builder_b.SetColor(StyleColor(Color::FromRGB(7, 8, 9)));
  orig_builder_b.SetInternalVisitedColor(StyleColor(Color::FromRGB(4, 5, 6)));
  const auto* orig_b = orig_builder_b.TakeStyle();

  auto orig_builder_c = CreateStyleBuilder();
  orig_builder_c.SetColor(StyleColor(Color::FromRGB(1, 2, 3)));
  orig_builder_c.SetInternalVisitedColor(
      StyleColor(Color::FromRGB(10, 11, 12)));
  const auto* orig_c = orig_builder_c.TakeStyle();

  const auto& parent = InitialStyle();

  // Highlight style with color: currentColor must miss when originating Color()
  // differs, and hit when it matches.
  auto current_color_builder = CreateStyleBuilder();
  current_color_builder.SetColorIsCurrentColor(true);
  current_color_builder.SetInternalVisitedColorIsCurrentColor(false);
  const auto* current_color_style = current_color_builder.TakeStyle();

  TestKey current_color_key("color:currentColor", 1, GetDocument());
  cache.Add(current_color_key, *current_color_style, parent, orig_a);
  EXPECT_TRUE(cache.Find(current_color_key, *current_color_style, parent,
                         orig_a, nullptr, kPseudoIdSelection));
  EXPECT_FALSE(cache.Find(current_color_key, *current_color_style, parent,
                          orig_b, nullptr, kPseudoIdSelection));
  EXPECT_TRUE(cache.Find(current_color_key, *current_color_style, parent,
                         orig_c, nullptr, kPseudoIdSelection));

  // Highlight style with visited currentColor must miss when originating
  // InternalVisitedColor() differs.
  auto visited_current_color_builder = CreateStyleBuilder();
  visited_current_color_builder.SetColorIsCurrentColor(false);
  visited_current_color_builder.SetInternalVisitedColorIsCurrentColor(true);
  const auto* visited_current_color_style =
      visited_current_color_builder.TakeStyle();

  TestKey visited_key("color:currentColor", 2, GetDocument());
  cache.Add(visited_key, *visited_current_color_style, parent, orig_a);
  EXPECT_TRUE(cache.Find(visited_key, *visited_current_color_style, parent,
                         orig_a, nullptr, kPseudoIdSelection));
  EXPECT_TRUE(cache.Find(visited_key, *visited_current_color_style, parent,
                         orig_b, nullptr, kPseudoIdSelection));
  EXPECT_FALSE(cache.Find(visited_key, *visited_current_color_style, parent,
                          orig_c, nullptr, kPseudoIdSelection));

  // Highlight style with an explicit color can still share entries across
  // originating elements with different colors.
  auto explicit_color_builder = CreateStyleBuilder();
  explicit_color_builder.SetColorIsCurrentColor(false);
  explicit_color_builder.SetInternalVisitedColorIsCurrentColor(false);
  const auto* explicit_color_style = explicit_color_builder.TakeStyle();

  TestKey explicit_key("color:blue", 3, GetDocument());
  cache.Add(explicit_key, *explicit_color_style, parent, orig_a);
  EXPECT_TRUE(cache.Find(explicit_key, *explicit_color_style, parent, orig_b,
                         nullptr, kPseudoIdSelection));
  EXPECT_TRUE(cache.Find(explicit_key, *explicit_color_style, parent, orig_c,
                         nullptr, kPseudoIdSelection));
}

TEST_F(MatchedPropertiesCacheTest,
       IndependentInheritedAnimatedSourcesAvoidSingleBucketGrowth) {
  ScopedTrackAnimatedSourcesForTest enable_sources(true);
  ScopedTrackAnimatedSourcesForInheritedPropertiesForTest enable_inherited(
      true);
  base::MetricsSubSampler::ScopedAlwaysSampleForTesting always_sample;

  InsertStyleElement(R"CSS(
    @keyframes pulse { to { color: rgb(20, 20, 20); } }
    .item { animation: pulse 10s linear paused; }
    .label { padding: 1px; }
  )CSS");
  UpdateAllLifecyclePhasesForTest();

  // Each `.item` records its own `DOMNodeId` as the `color` source, so `.label`
  // children must hash into separate single-entry buckets.
  base::HistogramTester histograms;
  SetBodyInnerHTML(R"HTML(
    <div class="item">
      <span class="label"></span>
    </div>
    <div class="item">
      <span class="label"></span>
    </div>
    <div class="item">
      <span class="label"></span>
    </div>
    <div class="item">
      <span class="label"></span>
    </div>
  )HTML");

  histograms.ExpectUniqueSample("Blink.Style.MatchedPropertiesCache.BucketSize",
                                1, 4);
}

TEST_F(MatchedPropertiesCacheTest,
       NonInheritedAnimatedSourcesAvoidSingleBucketGrowth) {
  ScopedTrackAnimatedSourcesForTest enable_sources(true);
  base::MetricsSubSampler::ScopedAlwaysSampleForTesting always_sample;

  InsertStyleElement(R"CSS(
    @keyframes spin { to { transform: rotate(360deg); } }
    .item { animation: spin 10s linear paused; }
    .label { box-sizing: inherit; }
  )CSS");
  UpdateAllLifecyclePhasesForTest();

  // Each `.item` records its own `DOMNodeId` as the `transform` source, so
  // `.label` children must hash into separate single-entry buckets.
  base::HistogramTester histograms;
  SetBodyInnerHTML(R"HTML(
    <div class="item">
      <span class="label"></span>
    </div>
    <div class="item">
      <span class="label"></span>
    </div>
    <div class="item">
      <span class="label"></span>
    </div>
    <div class="item">
      <span class="label"></span>
    </div>
  )HTML");

  histograms.ExpectUniqueSample("Blink.Style.MatchedPropertiesCache.BucketSize",
                                1, 4);
}

TEST_F(MatchedPropertiesCacheTest,
       InheritedAnimatedSourcesAvoidSingleBucketGrowth) {
  base::MetricsSubSampler::ScopedAlwaysSampleForTesting always_sample;

  SetBodyInnerHTML(R"HTML(
    <style>.label { padding: 1px; }</style>
    <div id="a"></div>
    <div id="b"></div>
    <div id="c"></div>
    <div id="d"></div>
    <span id="label" class="label"></span>
  )HTML");

  // Each parent records its own `DOMNodeId` in `InheritedAnimatedSources` (no
  // tracked property uses it yet), so `#label` must hash into separate
  // single-entry buckets.
  base::HistogramTester histograms;
  Element* label = GetElementById("label");
  for (const char* id : {"a", "b", "c", "d"}) {
    StyleAnimatedSources sources;
    sources.Set(AnimatedSourceProperty::kColor,
                AnimatedSource::ForElement(GetElementById(id)));
    ComputedStyleBuilder parent_builder(
        GetDocument().body()->ComputedStyleRef());
    parent_builder.SetInheritedAnimatedSources(sources);
    GetDocument().GetStyleResolver().ResolveStyle(
        label, StyleRecalcContext(), StyleRequest(parent_builder.TakeStyle()));
  }

  histograms.ExpectUniqueSample("Blink.Style.MatchedPropertiesCache.BucketSize",
                                1, 4);
}

TEST_F(MatchedPropertiesCacheTest,
       HighlightNonInheritedAnimatedSourcesAvoidSingleBucketGrowth) {
  ScopedTrackAnimatedSourcesForTest enable_sources(true);
  base::MetricsSubSampler::ScopedAlwaysSampleForTesting always_sample;

  SetBodyInnerHTML(R"HTML(
    <style>#text::selection { text-decoration-line: underline; }</style>
    <div id="a"></div>
    <div id="b"></div>
    <div id="c"></div>
    <div id="d"></div>
    <span id="text">text</span>
  )HTML");

  // Each parent highlight records its own `DOMNodeId` as the `background-color`
  // source, so `#text::selection` must hash into separate single-entry buckets.
  base::HistogramTester histograms;
  Element* text = GetElementById("text");
  for (const char* id : {"a", "b", "c", "d"}) {
    ComputedStyleBuilder parent_builder = CreateStyleBuilder();
    parent_builder.SetStyleType(kPseudoIdSelection);
    parent_builder.SetAnimatedSource(CSSPropertyID::kBackgroundColor,
                                     *GetElementById(id));
    GetDocument().GetStyleResolver().ResolveStyle(
        text, StyleRecalcContext(),
        StyleRequest(kPseudoIdSelection, parent_builder.TakeStyle(),
                     text->GetComputedStyle()));
  }

  histograms.ExpectUniqueSample("Blink.Style.MatchedPropertiesCache.BucketSize",
                                1, 4);
}

TEST_F(MatchedPropertiesCacheTest, CalcSignedZeroNotEquated) {
  TestCache cache(GetDocument());

  const auto& style = InitialStyle();
  const auto& parent = InitialStyle();

  TestKey pos_key(
      "line-height: calc(2px + clamp(-1px, 1em / (calc(0px * 1) / 1px), 1px))",
      1, GetDocument());
  TestKey neg_key(
      "line-height: calc(2px + clamp(-1px, 1em / (calc(0px * -1) / 1px), 1px))",
      1, GetDocument());

  cache.Add(pos_key, style, parent);
  EXPECT_TRUE(cache.Find(pos_key, style, parent));
  EXPECT_FALSE(cache.Find(neg_key, style, parent));
}

TEST_F(MatchedPropertiesCacheTest, CalcValueSignedZeroNotEquated) {
  auto* pos_num = MakeGarbageCollected<CalculationExpressionNumberNode>(0.0f);
  auto* neg_num = MakeGarbageCollected<CalculationExpressionNumberNode>(-0.0f);
  EXPECT_FALSE(pos_num->Equals(*neg_num));

  auto* pos_px_node =
      MakeGarbageCollected<CalculationExpressionPixelsAndPercentNode>(
          PixelsAndPercent(0.0f, 10.0f, /*has_explicit_pixels=*/true,
                           /*has_explicit_percent=*/true));
  auto* neg_px_node =
      MakeGarbageCollected<CalculationExpressionPixelsAndPercentNode>(
          PixelsAndPercent(-0.0f, 10.0f, /*has_explicit_pixels=*/true,
                           /*has_explicit_percent=*/true));
  EXPECT_FALSE(pos_px_node->Equals(*neg_px_node));

  auto* pos_pct_node =
      MakeGarbageCollected<CalculationExpressionPixelsAndPercentNode>(
          PixelsAndPercent(10.0f, 0.0f, /*has_explicit_pixels=*/true,
                           /*has_explicit_percent=*/true));
  auto* neg_pct_node =
      MakeGarbageCollected<CalculationExpressionPixelsAndPercentNode>(
          PixelsAndPercent(10.0f, -0.0f, /*has_explicit_pixels=*/true,
                           /*has_explicit_percent=*/true));
  EXPECT_FALSE(pos_pct_node->Equals(*neg_pct_node));

  const auto* pos_val = CalculationValue::CreateSimplified(
      pos_px_node, Length::ValueRange::kAll);
  const auto* neg_val = CalculationValue::CreateSimplified(
      neg_px_node, Length::ValueRange::kAll);
  EXPECT_NE(*pos_val, *neg_val);

  const auto* pos_pct_val = CalculationValue::CreateSimplified(
      pos_pct_node, Length::ValueRange::kAll);
  const auto* neg_pct_val = CalculationValue::CreateSimplified(
      neg_pct_node, Length::ValueRange::kAll);
  EXPECT_NE(*pos_pct_val, *neg_pct_val);

  auto parent_builder_pos = CreateStyleBuilder();
  parent_builder_pos.SetTextIndent(Length(pos_val));
  const auto* parent_pos = parent_builder_pos.TakeStyle();

  auto parent_builder_neg = CreateStyleBuilder();
  parent_builder_neg.SetTextIndent(Length(neg_val));
  const auto* parent_neg = parent_builder_neg.TakeStyle();

  EXPECT_NE(parent_pos->TextIndent(), parent_neg->TextIndent());

  TestCache cache(GetDocument());
  const auto& style = InitialStyle();
  TestKey key("display:block", 1, GetDocument());
  cache.Add(key, style, *parent_pos);
  EXPECT_TRUE(cache.Find(key, style, *parent_pos));
  EXPECT_FALSE(cache.Find(key, style, *parent_neg));
}

TEST_F(MatchedPropertiesCacheTest, LocalMaskImageNotSharedAcrossTreeScopes) {
  SetBodyInnerHTML(R"HTML(
    <div id="host"></div>
    <svg><mask id="m"/></svg>
    <div id="doc-target" class="masked"></div>
  )HTML");

  auto& shadow =
      GetElementById("host")->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow.SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <svg><mask id="m"/></svg>
    <div id="target" class="masked"></div>
  )HTML");

  CSSStyleSheet* sheet = CSSStyleSheet::Create(
      GetDocument(), CSSStyleSheetInit::Create(), ASSERT_NO_EXCEPTION);
  sheet->replaceSync(".masked { mask-image: url(#m); }", ASSERT_NO_EXCEPTION);
  HeapVector<Member<CSSStyleSheet>> sheets{sheet};
  shadow.SetAdoptedStyleSheetsForTesting(sheets);
  GetDocument().SetAdoptedStyleSheetsForTesting(sheets);

  UpdateAllLifecyclePhasesForTest();

  const StyleImage* shadow_image =
      shadow.getElementById(AtomicString("target"))
          ->ComputedStyleRef()
          .MaskLayers()
          .GetImage();
  const StyleImage* doc_image =
      GetElementById("doc-target")->ComputedStyleRef().MaskLayers().GetImage();
  ASSERT_TRUE(shadow_image);
  ASSERT_TRUE(doc_image);
  EXPECT_NE(shadow_image->Data(), nullptr);
  EXPECT_NE(doc_image->Data(), nullptr);
  EXPECT_NE(shadow_image->Data(), doc_image->Data());
}

TEST_F(MatchedPropertiesCacheTest, LocalMaskImageCacheability) {
  auto is_cacheable = [&](const String& value_text, bool dark = false) {
    const CSSValue* parsed = css_test_helpers::ParseLonghand(
        GetDocument(), GetCSSPropertyMaskImage(), value_text);
    EXPECT_TRUE(parsed);
    StyleRequest request(&InitialStyle());
    request.layout_parent_override = &InitialStyle();
    StyleResolverState state(GetDocument(), *GetDocument().body(),
                             /*style_recalc_context=*/nullptr, request);
    state.CreateNewStyle(InitialStyle(), InitialStyle());
    state.StyleBuilder().SetDarkColorScheme(dark);
    StyleBuilder::ApplyProperty(GetCSSPropertyMaskImage(), state, *parsed);
    return MatchedPropertiesCache::IsCacheable(state);
  };

  EXPECT_FALSE(is_cacheable("url(#m)"));
  EXPECT_FALSE(is_cacheable("url(https://example.com/mask.png), url(#m)"));
  EXPECT_TRUE(is_cacheable("url(https://example.com/mask.png)"));
  EXPECT_FALSE(
      is_cacheable("light-dark(url(#m), url(https://example.com/mask.png))"));
  EXPECT_TRUE(is_cacheable(
      "light-dark(url(#m), url(https://example.com/mask.png))", /*dark=*/true));
}

TEST_F(MatchedPropertiesCacheTest, UserAgentShadowUserModifyCacheIsolation) {
  SetBodyInnerHTML(R"HTML(
    <div id="host"></div>
    <div id="light_after" style="-webkit-user-modify: read-write"></div>
    <div id="light_before" style="-webkit-user-modify: read-write; color: green"></div>
    <div id="host2"></div>
  )HTML");

  auto* host = GetElementById("host");
  auto* ua_div = MakeGarbageCollected<HTMLDivElement>(GetDocument());
  ua_div->setAttribute(html_names::kStyleAttr,
                       AtomicString("-webkit-user-modify: read-write"));
  host->EnsureUserAgentShadowRoot().AppendChild(ua_div);

  auto* host2 = GetElementById("host2");
  auto* ua_div2 = MakeGarbageCollected<HTMLDivElement>(GetDocument());
  ua_div2->setAttribute(
      html_names::kStyleAttr,
      AtomicString("-webkit-user-modify: read-write; color: green"));
  host2->EnsureUserAgentShadowRoot().AppendChild(ua_div2);

  // Direct MPC lookup checks: a style-adjusted read-write entry must not hit
  // for a UA shadow element, while a read-only entry still hits.
  TestCache cache(GetDocument());
  TestKey rw_key("-webkit-user-modify: read-write", 1, GetDocument());
  TestKey ro_key("color: blue", 2, GetDocument());

  auto rw_builder = CreateStyleBuilder();
  rw_builder.SetUserModify(EUserModify::kReadWrite);
  const auto* rw_style = rw_builder.TakeStyle();
  const auto& parent = InitialStyle();

  cache.Add(rw_key, *rw_style, parent);
  cache.Add(ro_key, InitialStyle(), parent);

  EXPECT_TRUE(cache.Find(rw_key, *rw_style, parent));
  EXPECT_FALSE(cache.Find(rw_key, *rw_style, parent, nullptr, nullptr,
                          kPseudoIdNone, ua_div));
  EXPECT_TRUE(cache.Find(ro_key, InitialStyle(), parent, nullptr, nullptr,
                         kPseudoIdNone, ua_div));

  // End-to-end style resolution in both orderings (UA-before-light and
  // light-before-UA): UA shadow elements without ShadowPseudoId must resolve
  // to kReadOnly without poisoning light-DOM elements with matching styles.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(EUserModify::kReadOnly,
            ua_div->GetComputedStyle()->UsedUserModify());
  EXPECT_EQ(
      EUserModify::kReadWrite,
      GetElementById("light_after")->GetComputedStyle()->UsedUserModify());
  EXPECT_EQ(
      EUserModify::kReadWrite,
      GetElementById("light_before")->GetComputedStyle()->UsedUserModify());
  EXPECT_EQ(EUserModify::kReadOnly,
            ua_div2->GetComputedStyle()->UsedUserModify());
}

TEST_F(MatchedPropertiesCacheTest, TextControlInnerEditorReusesCacheEntry) {
  SetBodyInnerHTML(R"HTML(
    <textarea id="ta" placeholder="hint"></textarea>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  auto* ta = To<HTMLTextAreaElement>(GetElementById("ta"));
  ASSERT_TRUE(ta);
  Element* inner_editor = ta->InnerEditorElement();
  ASSERT_TRUE(inner_editor);
  Element* placeholder = ta->PlaceholderElement();
  ASSERT_TRUE(placeholder);

  // Appending lines with trailing newlines creates <br> children inside the
  // textarea's inner editor, which inherit -webkit-user-modify:
  // read-write-plaintext-only. After the initial <br> style is cached,
  // repeated appends must hit the MPC rather than missing and growing the
  // bucket.
  String value = "line 0\n";
  ta->SetValue(value);
  UpdateAllLifecyclePhasesForTest();
  {
    base::MetricsSubSampler::ScopedAlwaysSampleForTesting always_sample;
    base::HistogramTester histograms;
    for (int i = 1; i <= 10; ++i) {
      value = value + "line " + String::Number(i) + "\n";
      ta->SetValue(value);
      UpdateAllLifecyclePhasesForTest();
    }
    histograms.ExpectTotalCount("Blink.Style.MatchedPropertiesCache.BucketSize",
                                0);
  }

  auto* br = DynamicTo<Element>(inner_editor->lastChild());
  ASSERT_TRUE(br);

  // Direct MPC lookup checks: the inner editor and its descendants may reuse a
  // style-adjusted editable entry, while sibling UA shadow elements (such as
  // the placeholder) must not.
  TestCache cache(GetDocument());
  TestKey rw_key("-webkit-user-modify: read-write-plaintext-only", 1,
                 GetDocument());
  auto rw_builder = CreateStyleBuilder();
  rw_builder.SetUserModify(EUserModify::kReadWritePlaintextOnly);
  const auto* rw_style = rw_builder.TakeStyle();
  const auto& parent = InitialStyle();

  cache.Add(rw_key, *rw_style, parent);
  EXPECT_TRUE(cache.Find(rw_key, *rw_style, parent, nullptr, nullptr,
                         kPseudoIdNone, inner_editor));
  EXPECT_TRUE(cache.Find(rw_key, *rw_style, parent, nullptr, nullptr,
                         kPseudoIdNone, br));
  EXPECT_FALSE(cache.Find(rw_key, *rw_style, parent, nullptr, nullptr,
                          kPseudoIdNone, placeholder));

  // Pseudo-elements on a UA shadow element (both via StyleRequest::pseudo_id
  // and via a PseudoElement node) are not clamped by AdjustStyleForEditing()
  // and may reuse the cached entry.
  auto before_rw_builder = CreateStyleBuilder();
  before_rw_builder.SetStyleType(kPseudoIdBefore);
  before_rw_builder.SetUserModify(EUserModify::kReadWritePlaintextOnly);
  const auto* before_rw_style = before_rw_builder.TakeStyle();
  cache.Add(rw_key, *before_rw_style, parent);
  EXPECT_TRUE(cache.Find(rw_key, *before_rw_style, parent, nullptr, nullptr,
                         kPseudoIdBefore, placeholder));
  auto* before_pseudo = PseudoElement::Create(placeholder, kPseudoIdBefore);
  ASSERT_TRUE(before_pseudo);
  ASSERT_TRUE(before_pseudo->IsInUserAgentShadowRoot());
  EXPECT_TRUE(cache.Find(rw_key, *rw_style, parent, nullptr, nullptr,
                         kPseudoIdNone, before_pseudo));
  before_pseudo->Dispose();
}

TEST_F(MatchedPropertiesCacheTest, HashCollisionDifferentPropertyNames) {
  TestCache cache(GetDocument());
  const auto& style = InitialStyle();

  // Simulate hash collisions by passing the same explicit hash value to
  // TestKey for declaration blocks with identical values but different
  // property names. Cache lookup must still verify property identity rather
  // than treating colliding entries as equal.
  TestKey width_key("width: 10px", /*hash=*/1, GetDocument());
  TestKey height_key("height: 10px", /*hash=*/1, GetDocument());
  cache.Add(width_key, style, style);
  EXPECT_TRUE(cache.Find(width_key, style, style));
  EXPECT_FALSE(cache.Find(height_key, style, style));

  TestKey var_a_key("--a: 100px", /*hash=*/2, GetDocument());
  TestKey var_b_key("--b: 100px", /*hash=*/2, GetDocument());
  cache.Add(var_a_key, style, style);
  EXPECT_TRUE(cache.Find(var_a_key, style, style));
  EXPECT_FALSE(cache.Find(var_b_key, style, style));
}

}  // namespace blink
