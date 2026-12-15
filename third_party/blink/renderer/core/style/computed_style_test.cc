// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/style/computed_style.h"

#include <optional>

#include "base/memory/values_equivalent.h"
#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/css/css_dynamic_range_limit_mix_value.h"
#include "third_party/blink/renderer/core/css/css_font_selector.h"
#include "third_party/blink/renderer/core/css/css_gradient_value.h"
#include "third_party/blink/renderer/core/css/css_identifier_value.h"
#include "third_party/blink/renderer/core/css/css_math_expression_node.h"
#include "third_party/blink/renderer/core/css/css_math_function_value.h"
#include "third_party/blink/renderer/core/css/css_numeric_literal_value.h"
#include "third_party/blink/renderer/core/css/css_repeat_style_value.h"
#include "third_party/blink/renderer/core/css/css_test_helpers.h"
#include "third_party/blink/renderer/core/css/css_value_list.h"
#include "third_party/blink/renderer/core/css/parser/css_parser.h"
#include "third_party/blink/renderer/core/css/properties/css_property_ref.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/css/property_registry.h"
#include "third_party/blink/renderer/core/css/resolver/style_adjuster.h"
#include "third_party/blink/renderer/core/css/resolver/style_builder_converter.h"
#include "third_party/blink/renderer/core/css/resolver/style_cascade.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver_state.h"
#include "third_party/blink/renderer/core/css/style_auto_color.h"
#include "third_party/blink/renderer/core/css/style_caret_color.h"
#include "third_party/blink/renderer/core/css/style_color.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/html/html_body_element.h"
#include "third_party/blink/renderer/core/layout/layout_box.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/style/clip_path_operation.h"
#include "third_party/blink/renderer/core/style/computed_style_constants.h"
#include "third_party/blink/renderer/core/style/scoped_css_name.h"
#include "third_party/blink/renderer/core/style/shape_clip_path_operation.h"
#include "third_party/blink/renderer/core/style/shape_value.h"
#include "third_party/blink/renderer/core/style/style_difference.h"
#include "third_party/blink/renderer/core/style/style_generated_image.h"
#include "third_party/blink/renderer/core/style/style_initial_data.h"
#include "third_party/blink/renderer/core/testing/color_scheme_helper.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/core/testing/null_execution_context.h"
#include "third_party/blink/renderer/platform/fonts/font.h"
#include "third_party/blink/renderer/platform/fonts/font_data_lookup.h"
#include "third_party/blink/renderer/platform/geometry/layout_unit.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/transforms/scale_transform_operation.h"
#include "third_party/blink/renderer/platform/wtf/text/text_offset_map.h"
#include "ui/base/ui_base_features.h"

namespace blink {

class ComputedStyleTest : public testing::Test {
 protected:
  void SetUp() override {
    dummy_page_holder_ =
        std::make_unique<DummyPageHolder>(gfx::Size(0, 0), nullptr);
    initial_style_ = GetDocument().GetStyleResolver().InitialStyleForElement();
  }

  Document& GetDocument() { return dummy_page_holder_->GetDocument(); }
  Element* GetElementById(const StringView& id) {
    return GetDocument().getElementById(AtomicString(id));
  }

  const ComputedStyle* InitialComputedStyle() { return initial_style_; }

  ComputedStyleBuilder CreateComputedStyleBuilder() {
    return ComputedStyleBuilder(*initial_style_);
  }

  ComputedStyleBuilder CreateComputedStyleBuilderFrom(
      const ComputedStyle& style) {
    return ComputedStyleBuilder(style);
  }

  const ComputedStyle& StyleForElement(const char* id) {
    return GetDocument().getElementById(AtomicString(id))->ComputedStyleRef();
  }

  enum ExpectedChanges { kNoChanges, kCompositingReasonsChanged };

  template <typename SetFlag, typename GetFlag>
  void TestAnimationFlag(const SetFlag& set_flag,
                         const GetFlag& get_flag,
                         ComputedStyle::Difference expected_difference,
                         ExpectedChanges expected_changes) {
    ComputedStyleBuilder builder = CreateComputedStyleBuilder();
    set_flag(&builder);
    const ComputedStyle* style = builder.TakeStyle();
    EXPECT_TRUE(get_flag(style));
    const ComputedStyle* initial = InitialComputedStyle();
    EXPECT_FALSE(get_flag(initial));
    EXPECT_EQ(expected_difference,
              ComputedStyle::ComputeDifference(initial, style));
    StyleDifference diff =
        style->VisualInvalidationDiff(GetDocument(), *initial);
    bool expect_compositing_reasons_changed =
        expected_changes == kCompositingReasonsChanged;
    EXPECT_EQ(expect_compositing_reasons_changed, diff.HasDifference());
    EXPECT_EQ(expect_compositing_reasons_changed,
              diff.compositing_reasons_changed);
  }

 private:
  test::TaskEnvironment task_environment_;
  std::unique_ptr<DummyPageHolder> dummy_page_holder_;
  Persistent<const ComputedStyle> initial_style_;
};

TEST_F(ComputedStyleTest, ShapeOutsideBoxEqual) {
  auto* shape1 = MakeGarbageCollected<ShapeValue>(ShapeBox::kContentBox);
  auto* shape2 = MakeGarbageCollected<ShapeValue>(ShapeBox::kContentBox);
  ComputedStyleBuilder builder1 = CreateComputedStyleBuilder();
  ComputedStyleBuilder builder2 = CreateComputedStyleBuilder();
  builder1.SetShapeOutside(shape1);
  builder2.SetShapeOutside(shape2);
  EXPECT_EQ(*builder1.TakeStyle(), *builder2.TakeStyle());
}

TEST_F(ComputedStyleTest, ShapeOutsideCircleEqual) {
  BasicShapeCircle* circle1 = MakeGarbageCollected<BasicShapeCircle>();
  BasicShapeCircle* circle2 = MakeGarbageCollected<BasicShapeCircle>();
  auto* shape1 =
      MakeGarbageCollected<ShapeValue>(*circle1, ShapeBox::kContentBox);
  auto* shape2 =
      MakeGarbageCollected<ShapeValue>(*circle2, ShapeBox::kContentBox);
  ComputedStyleBuilder builder1 = CreateComputedStyleBuilder();
  ComputedStyleBuilder builder2 = CreateComputedStyleBuilder();
  builder1.SetShapeOutside(shape1);
  builder2.SetShapeOutside(shape2);
  EXPECT_EQ(*builder1.TakeStyle(), *builder2.TakeStyle());
}

TEST_F(ComputedStyleTest, ClipPathEqual) {
  BasicShapeCircle* shape = MakeGarbageCollected<BasicShapeCircle>();
  ShapeClipPathOperation* path1 = MakeGarbageCollected<ShapeClipPathOperation>(
      *shape, GeometryBox::kBorderBox);
  ShapeClipPathOperation* path2 = MakeGarbageCollected<ShapeClipPathOperation>(
      *shape, GeometryBox::kBorderBox);
  ComputedStyleBuilder builder1 = CreateComputedStyleBuilder();
  ComputedStyleBuilder builder2 = CreateComputedStyleBuilder();
  builder1.SetClipPath(path1);
  builder2.SetClipPath(path2);
  EXPECT_EQ(*builder1.TakeStyle(), *builder2.TakeStyle());
}

TEST_F(ComputedStyleTest, ScrollMarkerGroupDifference) {
  auto create_style = [this](ScrollMarkerGroup::ScrollMarkerPosition position,
                             ScrollMarkerGroup::ScrollMarkerMode mode) {
    ComputedStyleBuilder builder = CreateComputedStyleBuilder();
    builder.SetScrollMarkerGroup(
        MakeGarbageCollected<ScrollMarkerGroup>(position, mode));
    return builder.TakeStyle();
  };

  const ComputedStyle* initial = InitialComputedStyle();
  const ComputedStyle* before_links =
      create_style(ScrollMarkerGroup::ScrollMarkerPosition::kBefore,
                   ScrollMarkerGroup::ScrollMarkerMode::kLinks);
  const ComputedStyle* after_links =
      create_style(ScrollMarkerGroup::ScrollMarkerPosition::kAfter,
                   ScrollMarkerGroup::ScrollMarkerMode::kLinks);
  const ComputedStyle* before_tabs =
      create_style(ScrollMarkerGroup::ScrollMarkerPosition::kBefore,
                   ScrollMarkerGroup::ScrollMarkerMode::kTabs);

  // Adding or removing scroll-marker-group affects descendant ::scroll-markers.
  EXPECT_EQ(ComputedStyle::Difference::kDescendantAffecting,
            ComputedStyle::ComputeDifference(initial, before_links));
  EXPECT_EQ(ComputedStyle::Difference::kDescendantAffecting,
            ComputedStyle::ComputeDifference(before_links, initial));

  // Switching between 'before' and 'after' changes which ::scroll-marker-group
  // pseudo-element is generated.
  EXPECT_EQ(ComputedStyle::Difference::kPseudoElementStyle,
            ComputedStyle::ComputeDifference(before_links, after_links));
  EXPECT_EQ(ComputedStyle::Difference::kPseudoElementStyle,
            ComputedStyle::ComputeDifference(after_links, before_links));

  // Changing only the mode keeps the same pseudo-element node, but still
  // reattaches its layout tree.
  EXPECT_EQ(ComputedStyle::Difference::kNonInherited,
            ComputedStyle::ComputeDifference(before_links, before_tabs));
}

TEST_F(ComputedStyleTest, ScrollMarkerGroupScrollContainerDifference) {
  auto create_style = [this](EOverflow overflow, bool has_group) {
    ComputedStyleBuilder builder = CreateComputedStyleBuilder();
    if (has_group) {
      builder.SetScrollMarkerGroup(MakeGarbageCollected<ScrollMarkerGroup>(
          ScrollMarkerGroup::ScrollMarkerPosition::kBefore));
    }
    builder.SetOverflowX(overflow);
    builder.SetOverflowY(overflow);
    return builder.TakeStyle();
  };

  const ComputedStyle* visible_with_group =
      create_style(EOverflow::kVisible, /*has_group=*/true);
  const ComputedStyle* auto_with_group =
      create_style(EOverflow::kAuto, /*has_group=*/true);

  // Becoming or ceasing to be a scroll container affects descendant
  // ::scroll-markers.
  EXPECT_EQ(
      ComputedStyle::Difference::kDescendantAffecting,
      ComputedStyle::ComputeDifference(visible_with_group, auto_with_group));
  EXPECT_EQ(
      ComputedStyle::Difference::kDescendantAffecting,
      ComputedStyle::ComputeDifference(auto_with_group, visible_with_group));

  // Without scroll-marker-group, the overflow change does not affect
  // descendants.
  const ComputedStyle* visible_no_group =
      create_style(EOverflow::kVisible, /*has_group=*/false);
  const ComputedStyle* auto_no_group =
      create_style(EOverflow::kAuto, /*has_group=*/false);
  EXPECT_EQ(ComputedStyle::Difference::kNonInherited,
            ComputedStyle::ComputeDifference(visible_no_group, auto_no_group));
  EXPECT_EQ(ComputedStyle::Difference::kNonInherited,
            ComputedStyle::ComputeDifference(auto_no_group, visible_no_group));
}

TEST_F(ComputedStyleTest, ForcesStackingContext) {
  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  builder.SetForcesStackingContext(true);
  const ComputedStyle* style = builder.TakeStyle();
  EXPECT_TRUE(style->IsStackingContextWithoutContainment());
}

TEST_F(ComputedStyleTest, Preserve3dForceStackingContext) {
  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  builder.SetTransformStyle3D(ETransformStyle3D::kPreserve3d);
  builder.SetOverflowX(EOverflow::kHidden);
  builder.SetOverflowY(EOverflow::kHidden);
  const ComputedStyle* style = builder.TakeStyle();
  EXPECT_EQ(ETransformStyle3D::kFlat, style->UsedTransformStyle3D());
  EXPECT_TRUE(style->IsStackingContextWithoutContainment());
}

TEST_F(ComputedStyleTest, LayoutContainmentStackingContext) {
  const ComputedStyle* style = InitialComputedStyle();
  EXPECT_FALSE(style->IsStackingContextWithoutContainment());

  ComputedStyleBuilder builder(*style);
  builder.SetContain(kContainsLayout);
  style = builder.TakeStyle();
  // Containment doesn't change IsStackingContextWithoutContainment
  EXPECT_FALSE(style->IsStackingContextWithoutContainment());
}

TEST_F(ComputedStyleTest, ViewTransitionScopeUsedContainment) {
  const ComputedStyle* initial_style = InitialComputedStyle();
  EXPECT_EQ(initial_style->Contain(), kContainsNone);
  EXPECT_FALSE(initial_style->ContainsLayout());
  EXPECT_FALSE(initial_style->ContainsSize());
  EXPECT_FALSE(initial_style->ContainsInlineSize());
  EXPECT_FALSE(initial_style->ContainsBlockSize());
  EXPECT_FALSE(initial_style->ContainsAnySize());
  EXPECT_FALSE(initial_style->EffectiveContainIntrinsicWidth().HasAuto());
  EXPECT_FALSE(initial_style->EffectiveContainIntrinsicHeight().HasAuto());
  EXPECT_FALSE(initial_style->EffectiveContainIntrinsicInlineSize().HasAuto());
  EXPECT_FALSE(initial_style->EffectiveContainIntrinsicBlockSize().HasAuto());

  {
    ComputedStyleBuilder builder(*initial_style);
    builder.SetHasLayoutContainmentForViewTransitionScope(true);
    const ComputedStyle* vt_style = builder.TakeStyle();

    // Computed `Contain()` must remain unaffected (used style only).
    EXPECT_EQ(vt_style->Contain(), kContainsNone);
    // Effective containment and query functions must reflect layout
    // containment.
    EXPECT_TRUE(vt_style->ContainsLayout());
    EXPECT_FALSE(vt_style->ContainsSize());
    EXPECT_FALSE(vt_style->ContainsInlineSize());
    EXPECT_FALSE(vt_style->ContainsBlockSize());
    EXPECT_FALSE(vt_style->ContainsAnySize());
    EXPECT_FALSE(vt_style->EffectiveContainIntrinsicWidth().HasAuto());
    EXPECT_FALSE(vt_style->EffectiveContainIntrinsicHeight().HasAuto());
  }

  {
    ComputedStyleBuilder builder(*initial_style);
    builder.SetHasSizeContainmentForViewTransitionScope(true);
    const ComputedStyle* vt_style = builder.TakeStyle();

    // Computed `Contain()` must remain unaffected (used style only).
    EXPECT_EQ(vt_style->Contain(), kContainsNone);
    // Effective containment and query functions must reflect size containment.
    EXPECT_FALSE(vt_style->ContainsLayout());
    EXPECT_TRUE(vt_style->ContainsSize());
    EXPECT_TRUE(vt_style->ContainsInlineSize());
    EXPECT_TRUE(vt_style->ContainsBlockSize());
    EXPECT_TRUE(vt_style->ContainsAnySize());
    EXPECT_FALSE(vt_style->ContainIntrinsicWidth().HasAuto());
    EXPECT_FALSE(vt_style->ContainIntrinsicHeight().HasAuto());
    EXPECT_TRUE(vt_style->EffectiveContainIntrinsicWidth().HasAuto());
    EXPECT_TRUE(vt_style->EffectiveContainIntrinsicHeight().HasAuto());
    EXPECT_TRUE(vt_style->EffectiveContainIntrinsicInlineSize().HasAuto());
    EXPECT_TRUE(vt_style->EffectiveContainIntrinsicBlockSize().HasAuto());
  }

  {
    ComputedStyleBuilder builder(*initial_style);
    builder.SetHasLayoutContainmentForViewTransitionScope(true);
    builder.SetHasSizeContainmentForViewTransitionScope(true);
    const ComputedStyle* vt_style = builder.TakeStyle();

    // Both flags active simultaneously.
    EXPECT_EQ(vt_style->Contain(), kContainsNone);
    EXPECT_TRUE(vt_style->ContainsLayout());
    EXPECT_TRUE(vt_style->ContainsSize());
    EXPECT_TRUE(vt_style->ContainsInlineSize());
    EXPECT_TRUE(vt_style->ContainsBlockSize());
    EXPECT_TRUE(vt_style->ContainsAnySize());
    EXPECT_TRUE(vt_style->EffectiveContainIntrinsicWidth().HasAuto());
    EXPECT_TRUE(vt_style->EffectiveContainIntrinsicHeight().HasAuto());
  }
}

TEST_F(ComputedStyleTest, OverscrollContainerForcedLayoutContainment) {
  const ComputedStyle* initial_style = InitialComputedStyle();
  EXPECT_FALSE(initial_style->ContainsLayout());

  ComputedStyleBuilder builder(*initial_style);
  builder.SetHasLayoutContainmentForOverscrollContainer(true);
  const ComputedStyle* style = builder.TakeStyle();

  EXPECT_EQ(style->Contain(), kContainsNone);
  EXPECT_TRUE(style->ContainsLayout());
}

TEST_F(ComputedStyleTest, IsStackingContextWithoutContainmentAfterClone) {
  ComputedStyleBuilder builder1 = CreateComputedStyleBuilder();
  builder1.SetForcesStackingContext(true);
  const ComputedStyle* style1 = builder1.TakeStyle();
  EXPECT_TRUE(style1->IsStackingContextWithoutContainment());

  ComputedStyleBuilder builder2(*style1);
  const ComputedStyle* style2 = builder2.TakeStyle();
  EXPECT_TRUE(style2->IsStackingContextWithoutContainment());

  // Verify that the cached value for IsStackingContextWithoutContainment
  // isn't copied from `style1`.
  ComputedStyleBuilder builder3(*style1);
  builder3.SetForcesStackingContext(false);
  const ComputedStyle* style3 = builder3.TakeStyle();
  EXPECT_FALSE(style3->IsStackingContextWithoutContainment());
}

TEST_F(ComputedStyleTest, DerivedFlagCopyNonInherited) {
  {
    ComputedStyleBuilder builder1 = CreateComputedStyleBuilder();
    builder1.SetForcesStackingContext(true);
    const ComputedStyle* style1 = builder1.TakeStyle();
    EXPECT_TRUE(style1->IsStackingContextWithoutContainment());

    // Whether the style is a stacking context or not should not be copied
    // from the style we're cloning.
    ComputedStyleBuilder builder2 = CreateComputedStyleBuilderFrom(*style1);
    const ComputedStyle* style2 = builder2.TakeStyle();
    EXPECT_TRUE(style2->IsStackingContextWithoutContainment());
  }

  // The same as above, except that IsStackingContextWithoutContainment is
  // expected to be false.
  {
    ComputedStyleBuilder builder1 = CreateComputedStyleBuilder();
    const ComputedStyle* style1 = builder1.TakeStyle();
    EXPECT_FALSE(style1->IsStackingContextWithoutContainment());

    ComputedStyleBuilder builder2 = CreateComputedStyleBuilderFrom(*style1);
    const ComputedStyle* style2 = builder2.TakeStyle();
    EXPECT_FALSE(style2->IsStackingContextWithoutContainment());
  }

  // The same as the first case, except builder2 sets
  // SetForcesStackingContext(false) after cloning.
  {
    ComputedStyleBuilder builder1 = CreateComputedStyleBuilder();
    builder1.SetForcesStackingContext(true);
    const ComputedStyle* style1 = builder1.TakeStyle();
    EXPECT_TRUE(style1->IsStackingContextWithoutContainment());

    ComputedStyleBuilder builder2 = CreateComputedStyleBuilderFrom(*style1);
    builder2.SetForcesStackingContext(false);
    const ComputedStyle* style2 = builder2.TakeStyle();
    // Value copied from 'style1' must not persist.
    EXPECT_FALSE(style2->IsStackingContextWithoutContainment());
  }
}

TEST_F(ComputedStyleTest, TrackedPseudoStyle) {
  for (uint8_t pseudo_id_int = kFirstPublicPseudoId;
       pseudo_id_int <= kLastTrackedPublicPseudoId; pseudo_id_int++) {
    PseudoId pseudo_id = static_cast<PseudoId>(pseudo_id_int);
    MatchResult match_result;
    match_result.SetHasPseudoElementStyle(pseudo_id);

    ComputedStyleBuilder builder = CreateComputedStyleBuilder();
    builder.SetPseudoElementStyles(match_result.PseudoElementStyles().Bits());
    const ComputedStyle* style = builder.TakeStyle();

    EXPECT_TRUE(style->HasPseudoElementStyle(pseudo_id));
    EXPECT_TRUE(style->HasAnyPseudoElementStyles());
  }
}

TEST_F(ComputedStyleTest,
       UpdatePropertySpecificDifferencesRespectsTransformAnimation) {
  const ComputedStyle* style = InitialComputedStyle();
  ComputedStyleBuilder builder(*style);
  builder.SetHasCurrentTransformAnimation(true);
  const ComputedStyle* other = builder.TakeStyle();

  StyleDifference diff = style->VisualInvalidationDiff(GetDocument(), *other);
  EXPECT_TRUE(diff.transform_changed);
}

TEST_F(ComputedStyleTest,
       UpdatePropertySpecificDifferencesCompositingReasonsTransform) {
  TransformOperations operations;
  // An operation is necessary since having either a non-empty transform list
  // or a transform animation will set HasTransform();
  operations.Operations().push_back(
      MakeGarbageCollected<ScaleTransformOperation>(
          1, 1, TransformOperation::kScale));

  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  builder.SetTransform(operations);
  const ComputedStyle* style = builder.TakeStyle();

  builder = ComputedStyleBuilder(*style);
  builder.SetHasCurrentTransformAnimation(true);
  const ComputedStyle* other = builder.TakeStyle();

  StyleDifference diff = style->VisualInvalidationDiff(GetDocument(), *other);
  EXPECT_FALSE(diff.transform_changed);
  EXPECT_TRUE(diff.compositing_reasons_changed);
}

TEST_F(ComputedStyleTest,
       UpdatePropertySpecificDifferencesRespectsScaleAnimation) {
  const ComputedStyle* style = InitialComputedStyle();
  ComputedStyleBuilder builder(*style);
  builder.SetHasCurrentScaleAnimation(true);
  const ComputedStyle* other = builder.TakeStyle();

  StyleDifference diff = style->VisualInvalidationDiff(GetDocument(), *other);
  EXPECT_TRUE(diff.transform_changed);
}

TEST_F(ComputedStyleTest,
       UpdatePropertySpecificDifferencesRespectsRotateAnimation) {
  const ComputedStyle* style = InitialComputedStyle();
  ComputedStyleBuilder builder(*style);
  builder.SetHasCurrentRotateAnimation(true);
  const ComputedStyle* other = builder.TakeStyle();

  StyleDifference diff = style->VisualInvalidationDiff(GetDocument(), *other);
  EXPECT_TRUE(diff.transform_changed);
}

TEST_F(ComputedStyleTest,
       UpdatePropertySpecificDifferencesRespectsTranslateAnimation) {
  const ComputedStyle* style = InitialComputedStyle();
  ComputedStyleBuilder builder(*style);
  builder.SetHasCurrentTranslateAnimation(true);
  const ComputedStyle* other = builder.TakeStyle();

  StyleDifference diff = style->VisualInvalidationDiff(GetDocument(), *other);
  EXPECT_TRUE(diff.transform_changed);
}

TEST_F(ComputedStyleTest,
       UpdatePropertySpecificDifferencesCompositingReasonsOpacity) {
  const ComputedStyle* style = InitialComputedStyle();
  ComputedStyleBuilder builder(*style);
  builder.SetHasCurrentOpacityAnimation(true);
  const ComputedStyle* other = builder.TakeStyle();

  StyleDifference diff = style->VisualInvalidationDiff(GetDocument(), *other);
  EXPECT_TRUE(diff.compositing_reasons_changed);
}

TEST_F(ComputedStyleTest,
       UpdatePropertySpecificDifferencesCompositingReasonsFilter) {
  const ComputedStyle* style = InitialComputedStyle();
  ComputedStyleBuilder builder(*style);
  builder.SetHasCurrentFilterAnimation(true);
  const ComputedStyle* other = builder.TakeStyle();

  StyleDifference diff = style->VisualInvalidationDiff(GetDocument(), *other);
  EXPECT_TRUE(diff.compositing_reasons_changed);
}

TEST_F(ComputedStyleTest,
       UpdatePropertySpecificDifferencesCompositingReasonsBackdropFilter) {
  const ComputedStyle* style = InitialComputedStyle();
  ComputedStyleBuilder builder(*style);
  builder.SetHasCurrentBackdropFilterAnimation(true);
  const ComputedStyle* other = builder.TakeStyle();

  StyleDifference diff = style->VisualInvalidationDiff(GetDocument(), *other);
  EXPECT_TRUE(diff.compositing_reasons_changed);
}

TEST_F(ComputedStyleTest,
       UpdatePropertySpecificDifferencesCompositingReasonsClipPath) {
  const ComputedStyle* style = InitialComputedStyle();
  ComputedStyleBuilder builder(*style);
  builder.SetHasCurrentClipPathAnimation(true);
  const ComputedStyle* other = builder.TakeStyle();

  StyleDifference diff = style->VisualInvalidationDiff(GetDocument(), *other);
  EXPECT_TRUE(diff.compositing_reasons_changed);
}

TEST_F(ComputedStyleTest,
       UpdatePropertySpecificDifferencesCompositingReasonsBackfaceVisibility) {
  const ComputedStyle* style = InitialComputedStyle();
  ComputedStyleBuilder builder(*style);
  builder.SetBackfaceVisibility(EBackfaceVisibility::kHidden);
  const ComputedStyle* other = builder.TakeStyle();

  StyleDifference diff = style->VisualInvalidationDiff(GetDocument(), *other);
  EXPECT_TRUE(diff.compositing_reasons_changed);
}

TEST_F(ComputedStyleTest,
       UpdatePropertySpecificDifferencesCompositingReasonsWillChange) {
  const ComputedStyle* style = InitialComputedStyle();
  ComputedStyleBuilder builder(*style);
  builder.SetBackfaceVisibility(EBackfaceVisibility::kHidden);

  Vector<AtomicString> values({AtomicString("opacity")});
  CSSBitset bitset({CSSPropertyID::kOpacity});
  builder.SetWillChange(MakeGarbageCollected<StyleWillChangeData>(
      std::move(values), std::move(bitset), false, false, false));

  const ComputedStyle* other = builder.TakeStyle();

  StyleDifference diff = style->VisualInvalidationDiff(GetDocument(), *other);
  EXPECT_TRUE(diff.compositing_reasons_changed);
}

TEST_F(ComputedStyleTest,
       UpdatePropertySpecificDifferencesCompositingReasonsUsedStylePreserve3D) {
  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  builder.SetTransformStyle3D(ETransformStyle3D::kPreserve3d);
  const ComputedStyle* style = builder.TakeStyle();

  builder = ComputedStyleBuilder(*style);
  // This induces a flat used transform style.
  builder.SetOpacity(0.5);
  const ComputedStyle* other = builder.TakeStyle();

  StyleDifference diff = style->VisualInvalidationDiff(GetDocument(), *other);
  EXPECT_TRUE(diff.compositing_reasons_changed);
}

TEST_F(ComputedStyleTest,
       UpdatePropertySpecificDifferencesCompositingReasonsOverflow) {
  const ComputedStyle* style = InitialComputedStyle();
  ComputedStyleBuilder builder(*style);
  builder.SetOverflowX(EOverflow::kHidden);
  const ComputedStyle* other = builder.TakeStyle();

  StyleDifference diff = style->VisualInvalidationDiff(GetDocument(), *other);
  EXPECT_TRUE(diff.compositing_reasons_changed);
}

TEST_F(ComputedStyleTest,
       UpdatePropertySpecificDifferencesCompositingReasonsContainsPaint) {
  const ComputedStyle* style = InitialComputedStyle();
  ComputedStyleBuilder builder(*style);
  // This induces a flat used transform style.
  builder.SetContain(kContainsPaint);
  const ComputedStyle* other = builder.TakeStyle();

  StyleDifference diff = style->VisualInvalidationDiff(GetDocument(), *other);
  EXPECT_TRUE(diff.compositing_reasons_changed);
}

TEST_F(ComputedStyleTest, HasOutlineWithCurrentColor) {
  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  const ComputedStyle* style = builder.TakeStyle();
  EXPECT_FALSE(style->HasOutline());
  EXPECT_FALSE(style->HasOutlineWithCurrentColor());

  builder = CreateComputedStyleBuilder();
  builder.SetOutlineColor(StyleColor::CurrentColor());
  builder.SetOutlineWidth(5);
  style = builder.TakeStyle();
  EXPECT_FALSE(style->HasOutlineWithCurrentColor());

  builder = CreateComputedStyleBuilder();
  builder.SetOutlineColor(StyleColor::CurrentColor());
  builder.SetOutlineWidth(5);
  builder.SetOutlineStyle(EBorderStyle::kSolid);
  style = builder.TakeStyle();
  EXPECT_TRUE(style->HasOutlineWithCurrentColor());
}

TEST_F(ComputedStyleTest, BorderWidth) {
  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  builder.SetBorderBottomWidth(5);
  const ComputedStyle* style = builder.TakeStyle();
  EXPECT_EQ(style->BorderBottomWidth(), 0);

  builder = ComputedStyleBuilder(*style);
  builder.SetBorderBottomStyle(EBorderStyle::kSolid);
  style = builder.TakeStyle();
  EXPECT_EQ(style->BorderBottomWidth(), 5);
}

TEST_F(ComputedStyleTest, CursorList) {
  auto* gradient = MakeGarbageCollected<cssvalue::CSSLinearGradientValue>(
      nullptr, nullptr, nullptr, nullptr, nullptr, cssvalue::kRepeating);

  auto* image_value = MakeGarbageCollected<StyleGeneratedImage>(
      *gradient, StyleGeneratedImage::ContainerSizes(),
      StyleGeneratedImage::ViewportSize());
  auto* other_image_value = MakeGarbageCollected<StyleGeneratedImage>(
      *gradient, StyleGeneratedImage::ContainerSizes(),
      StyleGeneratedImage::ViewportSize());

  EXPECT_TRUE(base::ValuesEquivalent(image_value, other_image_value));

  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  builder.AddCursor(image_value, false);
  const ComputedStyle* style = builder.TakeStyle();

  builder = CreateComputedStyleBuilder();
  builder.AddCursor(other_image_value, false);
  const ComputedStyle* other = builder.TakeStyle();
  EXPECT_EQ(*style, *other);
}

#define UPDATE_STYLE(style_object, setter, value)      \
  {                                                    \
    ComputedStyleBuilder style_builder(*style_object); \
    style_builder.setter(value);                       \
    style_object = style_builder.TakeStyle();          \
  }

TEST_F(ComputedStyleTest, BorderStyle) {
  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  builder.SetBorderLeftStyle(EBorderStyle::kSolid);
  builder.SetBorderTopStyle(EBorderStyle::kSolid);
  builder.SetBorderRightStyle(EBorderStyle::kSolid);
  builder.SetBorderBottomStyle(EBorderStyle::kSolid);
  const ComputedStyle* style = builder.CloneStyle();
  const ComputedStyle* other = builder.TakeStyle();
  EXPECT_TRUE(style->BorderSizeEquals(*other));

  UPDATE_STYLE(style, SetBorderLeftWidth, 1);
  EXPECT_FALSE(style->BorderSizeEquals(*other));
  UPDATE_STYLE(other, SetBorderLeftWidth, 1);
  EXPECT_TRUE(style->BorderSizeEquals(*other));

  UPDATE_STYLE(style, SetBorderTopWidth, 1);
  EXPECT_FALSE(style->BorderSizeEquals(*other));
  UPDATE_STYLE(other, SetBorderTopWidth, 1);
  EXPECT_TRUE(style->BorderSizeEquals(*other));

  UPDATE_STYLE(style, SetBorderRightWidth, 1);
  EXPECT_FALSE(style->BorderSizeEquals(*other));
  UPDATE_STYLE(other, SetBorderRightWidth, 1);
  EXPECT_TRUE(style->BorderSizeEquals(*other));

  UPDATE_STYLE(style, SetBorderBottomWidth, 1);
  EXPECT_FALSE(style->BorderSizeEquals(*other));
  UPDATE_STYLE(other, SetBorderBottomWidth, 1);
  EXPECT_TRUE(style->BorderSizeEquals(*other));

  UPDATE_STYLE(style, SetBorderLeftStyle, EBorderStyle::kHidden);
  EXPECT_EQ(LayoutUnit(), style->BorderLeftWidth());
  EXPECT_FALSE(style->BorderSizeEquals(*other));
  UPDATE_STYLE(style, SetBorderLeftStyle, EBorderStyle::kNone);
  EXPECT_EQ(LayoutUnit(), style->BorderLeftWidth());
  EXPECT_FALSE(style->BorderSizeEquals(*other));
  UPDATE_STYLE(style, SetBorderLeftStyle, EBorderStyle::kSolid);
  EXPECT_EQ(LayoutUnit(1), style->BorderLeftWidth());
  EXPECT_TRUE(style->BorderSizeEquals(*other));

  UPDATE_STYLE(style, SetBorderTopStyle, EBorderStyle::kHidden);
  EXPECT_EQ(LayoutUnit(), style->BorderTopWidth());
  EXPECT_FALSE(style->BorderSizeEquals(*other));
  UPDATE_STYLE(style, SetBorderTopStyle, EBorderStyle::kNone);
  EXPECT_EQ(LayoutUnit(), style->BorderTopWidth());
  EXPECT_FALSE(style->BorderSizeEquals(*other));
  UPDATE_STYLE(style, SetBorderTopStyle, EBorderStyle::kSolid);
  EXPECT_EQ(LayoutUnit(1), style->BorderTopWidth());
  EXPECT_TRUE(style->BorderSizeEquals(*other));

  UPDATE_STYLE(style, SetBorderRightStyle, EBorderStyle::kHidden);
  EXPECT_EQ(LayoutUnit(), style->BorderRightWidth());
  EXPECT_FALSE(style->BorderSizeEquals(*other));
  UPDATE_STYLE(style, SetBorderRightStyle, EBorderStyle::kNone);
  EXPECT_EQ(LayoutUnit(), style->BorderRightWidth());
  EXPECT_FALSE(style->BorderSizeEquals(*other));
  UPDATE_STYLE(style, SetBorderRightStyle, EBorderStyle::kSolid);
  EXPECT_EQ(LayoutUnit(1), style->BorderRightWidth());
  EXPECT_TRUE(style->BorderSizeEquals(*other));

  UPDATE_STYLE(style, SetBorderBottomStyle, EBorderStyle::kHidden);
  EXPECT_EQ(LayoutUnit(), style->BorderBottomWidth());
  EXPECT_FALSE(style->BorderSizeEquals(*other));
  UPDATE_STYLE(style, SetBorderBottomStyle, EBorderStyle::kNone);
  EXPECT_EQ(LayoutUnit(), style->BorderBottomWidth());
  EXPECT_FALSE(style->BorderSizeEquals(*other));
  UPDATE_STYLE(style, SetBorderBottomStyle, EBorderStyle::kSolid);
  EXPECT_EQ(LayoutUnit(1), style->BorderBottomWidth());
  EXPECT_TRUE(style->BorderSizeEquals(*other));

  EXPECT_TRUE(style->HasBorder());
  UPDATE_STYLE(style, SetBorderTopStyle, EBorderStyle::kHidden);
  EXPECT_TRUE(style->HasBorder());
  UPDATE_STYLE(style, SetBorderRightStyle, EBorderStyle::kHidden);
  EXPECT_TRUE(style->HasBorder());
  UPDATE_STYLE(style, SetBorderBottomStyle, EBorderStyle::kHidden);
  EXPECT_TRUE(style->HasBorder());
  UPDATE_STYLE(style, SetBorderLeftStyle, EBorderStyle::kHidden);
  EXPECT_FALSE(style->HasBorder());

  UPDATE_STYLE(style, SetBorderTopStyle, EBorderStyle::kSolid);
  EXPECT_TRUE(style->HasBorder());
  UPDATE_STYLE(style, SetBorderRightStyle, EBorderStyle::kSolid);
  UPDATE_STYLE(style, SetBorderBottomStyle, EBorderStyle::kSolid);
  UPDATE_STYLE(style, SetBorderLeftStyle, EBorderStyle::kSolid);
  EXPECT_TRUE(style->HasBorder());

  UPDATE_STYLE(style, SetBorderTopStyle, EBorderStyle::kNone);
  EXPECT_TRUE(style->HasBorder());
  UPDATE_STYLE(style, SetBorderRightStyle, EBorderStyle::kNone);
  EXPECT_TRUE(style->HasBorder());
  UPDATE_STYLE(style, SetBorderBottomStyle, EBorderStyle::kNone);
  EXPECT_TRUE(style->HasBorder());
  UPDATE_STYLE(style, SetBorderLeftStyle, EBorderStyle::kNone);
  EXPECT_FALSE(style->HasBorder());
}

// The two first parameters to TestAnimationFlag().
#define FLAG_PARAMS(flag)                                          \
  [](ComputedStyleBuilder* builder) { builder->Set##flag(true); }, \
      [](const ComputedStyle* style) { return style->flag(); }

TEST_F(ComputedStyleTest, AnimationFlags) {
  TestAnimationFlag(FLAG_PARAMS(HasCurrentTransformAnimation),
                    ComputedStyle::Difference::kNonInherited,
                    kCompositingReasonsChanged);
  TestAnimationFlag(FLAG_PARAMS(HasCurrentNonAxisAlignedTransformAnimation),
                    ComputedStyle::Difference::kNonInherited,
                    kCompositingReasonsChanged);
  TestAnimationFlag(FLAG_PARAMS(HasCurrentScaleAnimation),
                    ComputedStyle::Difference::kNonInherited,
                    kCompositingReasonsChanged);
  TestAnimationFlag(FLAG_PARAMS(HasCurrentRotateAnimation),
                    ComputedStyle::Difference::kNonInherited,
                    kCompositingReasonsChanged);
  TestAnimationFlag(FLAG_PARAMS(HasCurrentTranslateAnimation),
                    ComputedStyle::Difference::kNonInherited,
                    kCompositingReasonsChanged);
  TestAnimationFlag(FLAG_PARAMS(HasCurrentOpacityAnimation),
                    ComputedStyle::Difference::kNonInherited,
                    kCompositingReasonsChanged);
  TestAnimationFlag(FLAG_PARAMS(HasCurrentFilterAnimation),
                    ComputedStyle::Difference::kNonInherited,
                    kCompositingReasonsChanged);
  TestAnimationFlag(FLAG_PARAMS(HasCurrentBackdropFilterAnimation),
                    ComputedStyle::Difference::kNonInherited,
                    kCompositingReasonsChanged);
  TestAnimationFlag(FLAG_PARAMS(HasCurrentDynamicBackdropFilterAnimation),
                    ComputedStyle::Difference::kNonInherited,
                    kCompositingReasonsChanged);
  TestAnimationFlag(FLAG_PARAMS(HasCurrentClipPathAnimation),
                    ComputedStyle::Difference::kNonInherited,
                    kCompositingReasonsChanged);
  TestAnimationFlag(FLAG_PARAMS(SubtreeWillChangeContents),
                    ComputedStyle::Difference::kInherited,
                    kCompositingReasonsChanged);
  TestAnimationFlag(FLAG_PARAMS(IsRunningTransformAnimationOnCompositor),
                    ComputedStyle::Difference::kNonInherited, kNoChanges);
  TestAnimationFlag(FLAG_PARAMS(IsRunningScaleAnimationOnCompositor),
                    ComputedStyle::Difference::kNonInherited, kNoChanges);
  TestAnimationFlag(FLAG_PARAMS(IsRunningRotateAnimationOnCompositor),
                    ComputedStyle::Difference::kNonInherited, kNoChanges);
  TestAnimationFlag(FLAG_PARAMS(IsRunningTranslateAnimationOnCompositor),
                    ComputedStyle::Difference::kNonInherited, kNoChanges);
  TestAnimationFlag(FLAG_PARAMS(IsRunningOpacityAnimationOnCompositor),
                    ComputedStyle::Difference::kEqual, kNoChanges);
  TestAnimationFlag(FLAG_PARAMS(IsRunningFilterAnimationOnCompositor),
                    ComputedStyle::Difference::kEqual, kNoChanges);
  TestAnimationFlag(FLAG_PARAMS(IsRunningBackdropFilterAnimationOnCompositor),
                    ComputedStyle::Difference::kEqual, kNoChanges);
}

#undef FLAG_PARAMS

TEST_F(ComputedStyleTest, CustomPropertiesEqual_Values) {
  css_test_helpers::RegisterProperty(GetDocument(), "--x", "<length>", "0px",
                                     false);

  using UnitType = CSSPrimitiveValue::UnitType;

  const auto* value1 = CSSNumericLiteralValue::Create(1.0, UnitType::kPixels);
  const auto* value2 = CSSNumericLiteralValue::Create(2.0, UnitType::kPixels);
  const auto* value3 = CSSNumericLiteralValue::Create(1.0, UnitType::kPixels);

  Vector<AtomicString> properties;
  properties.push_back("--x");

  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  builder.SetVariableValue(AtomicString("--x"), value1, false);
  const ComputedStyle* style1 = builder.TakeStyle();

  builder = CreateComputedStyleBuilder();
  builder.SetVariableValue(AtomicString("--x"), value1, false);
  const ComputedStyle* style2 = builder.TakeStyle();
  EXPECT_TRUE(style1->CustomPropertiesEqual(properties, *style2));

  builder = CreateComputedStyleBuilder();
  builder.SetVariableValue(AtomicString("--x"), value3, false);
  style2 = builder.TakeStyle();
  EXPECT_TRUE(style1->CustomPropertiesEqual(properties, *style2));

  builder = CreateComputedStyleBuilder();
  builder.SetVariableValue(AtomicString("--x"), value2, false);
  style2 = builder.TakeStyle();
  EXPECT_FALSE(style1->CustomPropertiesEqual(properties, *style2));
}

TEST_F(ComputedStyleTest, CustomPropertiesEqual_Data) {
  css_test_helpers::RegisterProperty(GetDocument(), "--x", "<length>", "0px",
                                     false);

  const ComputedStyle* style1;
  const ComputedStyle* style2;

  auto* value1 = css_test_helpers::CreateVariableData("foo");
  auto* value2 = css_test_helpers::CreateVariableData("bar");
  auto* value3 = css_test_helpers::CreateVariableData("foo");

  Vector<AtomicString> properties;
  properties.push_back("--x");

  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  builder.SetVariableData(AtomicString("--x"), value1, false);
  style1 = builder.TakeStyle();

  builder = CreateComputedStyleBuilder();
  builder.SetVariableData(AtomicString("--x"), value1, false);
  style2 = builder.TakeStyle();
  EXPECT_TRUE(style1->CustomPropertiesEqual(properties, *style2));

  builder = CreateComputedStyleBuilder();
  builder.SetVariableData(AtomicString("--x"), value3, false);
  style2 = builder.TakeStyle();
  EXPECT_TRUE(style1->CustomPropertiesEqual(properties, *style2));

  builder = CreateComputedStyleBuilder();
  builder.SetVariableData(AtomicString("--x"), value2, false);
  style2 = builder.TakeStyle();
  EXPECT_FALSE(style1->CustomPropertiesEqual(properties, *style2));
}

TEST_F(ComputedStyleTest, CustomPropertiesInheritance_FastPath) {
  css_test_helpers::RegisterProperty(GetDocument(), "--x", "<length>", "0px",
                                     true);

  ComputedStyleBuilder old_builder = CreateComputedStyleBuilder();
  ComputedStyleBuilder new_builder = CreateComputedStyleBuilder();

  using UnitType = CSSPrimitiveValue::UnitType;

  const auto* value1 = CSSNumericLiteralValue::Create(1.0, UnitType::kPixels);
  const auto* value2 = CSSNumericLiteralValue::Create(2.0, UnitType::kPixels);

  const ComputedStyle* old_style = old_builder.TakeStyle();
  const ComputedStyle* new_style = new_builder.TakeStyle();
  EXPECT_FALSE(old_style->HasVariableDeclaration());
  EXPECT_FALSE(old_style->HasVariableReference());
  EXPECT_FALSE(new_style->HasVariableReference());
  EXPECT_FALSE(new_style->HasVariableDeclaration());

  // Removed variable
  old_builder = CreateComputedStyleBuilder();
  old_builder.SetVariableValue(AtomicString("--x"), value1, true);
  old_style = old_builder.TakeStyle();
  EXPECT_EQ(ComputedStyle::Difference::kIndependentInherited,
            ComputedStyle::ComputeDifference(old_style, new_style));

  old_builder = CreateComputedStyleBuilder();
  new_builder = CreateComputedStyleBuilder();

  // Added a new variable
  new_builder.SetVariableValue(AtomicString("--x"), value2, true);
  old_style = old_builder.TakeStyle();
  new_style = new_builder.TakeStyle();
  EXPECT_EQ(ComputedStyle::Difference::kIndependentInherited,
            ComputedStyle::ComputeDifference(old_style, new_style));

  // Change value of variable
  old_builder = CreateComputedStyleBuilder();
  new_builder = ComputedStyleBuilder(*new_style);
  old_builder.SetVariableValue(AtomicString("--x"), value1, true);
  new_builder.SetVariableValue(AtomicString("--x"), value2, true);
  new_builder.SetHasVariableReference();
  old_style = old_builder.TakeStyle();
  new_style = new_builder.TakeStyle();
  EXPECT_FALSE(new_style->HasVariableDeclaration());
  EXPECT_TRUE(new_style->HasVariableReference());
  EXPECT_EQ(ComputedStyle::Difference::kIndependentInherited,
            ComputedStyle::ComputeDifference(old_style, new_style));

  old_builder = CreateComputedStyleBuilder();
  new_builder = CreateComputedStyleBuilder();

  // New styles with variable declaration don't force style recalc
  old_builder.SetVariableValue(AtomicString("--x"), value1, true);
  new_builder.SetVariableValue(AtomicString("--x"), value2, true);
  new_builder.SetHasVariableDeclaration();
  old_style = old_builder.TakeStyle();
  new_style = new_builder.TakeStyle();
  EXPECT_TRUE(new_style->HasVariableDeclaration());
  EXPECT_FALSE(new_style->HasVariableReference());
  EXPECT_EQ(ComputedStyle::Difference::kIndependentInherited,
            ComputedStyle::ComputeDifference(old_style, new_style));

  old_builder = CreateComputedStyleBuilder();
  new_builder = CreateComputedStyleBuilder();

  // New styles with variable reference don't force style recalc
  old_builder.SetVariableValue(AtomicString("--x"), value1, true);
  new_builder.SetVariableValue(AtomicString("--x"), value2, true);
  new_builder.SetHasVariableDeclaration();
  new_builder.SetHasVariableReference();
  old_style = old_builder.TakeStyle();
  new_style = new_builder.TakeStyle();
  EXPECT_TRUE(new_style->HasVariableDeclaration());
  EXPECT_TRUE(new_style->HasVariableReference());
  EXPECT_EQ(ComputedStyle::Difference::kIndependentInherited,
            ComputedStyle::ComputeDifference(old_style, new_style));
}

TEST_F(ComputedStyleTest, CustomPropertiesInheritance_StyleRecalc) {
  css_test_helpers::RegisterProperty(GetDocument(), "--x", "<length>", "0px",
                                     true);

  ComputedStyleBuilder old_builder = CreateComputedStyleBuilder();
  ComputedStyleBuilder new_builder = CreateComputedStyleBuilder();

  using UnitType = CSSPrimitiveValue::UnitType;

  const auto* value1 = CSSNumericLiteralValue::Create(1.0, UnitType::kPixels);
  const auto* value2 = CSSNumericLiteralValue::Create(2.0, UnitType::kPixels);

  const ComputedStyle* old_style = old_builder.TakeStyle();
  const ComputedStyle* new_style = new_builder.TakeStyle();
  EXPECT_FALSE(old_style->HasVariableDeclaration());
  EXPECT_FALSE(old_style->HasVariableReference());
  EXPECT_FALSE(new_style->HasVariableReference());
  EXPECT_FALSE(new_style->HasVariableDeclaration());

  // Removed variable value
  // Old styles with variable reference force style recalc
  old_builder = CreateComputedStyleBuilder();
  old_builder.SetHasVariableReference();
  old_builder.SetVariableValue(AtomicString("--x"), value2, true);
  old_style = old_builder.TakeStyle();
  EXPECT_TRUE(old_style->HasVariableReference());
  EXPECT_EQ(ComputedStyle::Difference::kInherited,
            ComputedStyle::ComputeDifference(old_style, new_style));

  old_builder = CreateComputedStyleBuilder();
  new_builder = CreateComputedStyleBuilder();

  // New variable value
  // Old styles with variable declaration force style recalc
  old_builder.SetHasVariableDeclaration();
  new_builder.SetVariableValue(AtomicString("--x"), value2, true);
  old_style = old_builder.TakeStyle();
  new_style = new_builder.TakeStyle();
  EXPECT_TRUE(old_style->HasVariableDeclaration());
  EXPECT_EQ(ComputedStyle::Difference::kInherited,
            ComputedStyle::ComputeDifference(old_style, new_style));

  old_builder = CreateComputedStyleBuilder();
  new_builder = CreateComputedStyleBuilder();

  // Change variable value
  // Old styles with variable declaration force style recalc
  old_builder.SetVariableValue(AtomicString("--x"), value1, true);
  new_builder.SetVariableValue(AtomicString("--x"), value2, true);
  old_builder.SetHasVariableDeclaration();
  old_style = old_builder.TakeStyle();
  new_style = new_builder.TakeStyle();
  EXPECT_TRUE(old_style->HasVariableDeclaration());
  EXPECT_EQ(ComputedStyle::Difference::kInherited,
            ComputedStyle::ComputeDifference(old_style, new_style));

  old_builder = CreateComputedStyleBuilder();
  new_builder = CreateComputedStyleBuilder();

  // Change variable value
  // Old styles with variable reference force style recalc
  old_builder.SetVariableValue(AtomicString("--x"), value1, true);
  new_builder.SetVariableValue(AtomicString("--x"), value2, true);
  old_builder.SetHasVariableReference();
  old_style = old_builder.TakeStyle();
  new_style = new_builder.TakeStyle();
  EXPECT_TRUE(old_style->HasVariableReference());
  EXPECT_EQ(ComputedStyle::Difference::kInherited,
            ComputedStyle::ComputeDifference(old_style, new_style));
}

TEST_F(ComputedStyleTest, ApplyColorSchemeLightOnDark) {
  Document& document = GetDocument();
  const ComputedStyle& initial =
      document.GetStyleResolver().InitialStyleForElement();

  ColorSchemeHelper color_scheme_helper(document);
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kDark);
  StyleResolverState state(document, *document.documentElement(),
                           nullptr /* StyleRecalcContext */,
                           StyleRequest(&initial));

  state.CreateNewClonedStyle(initial);

  AtomicString property_name("color-scheme");
  CSSPropertyRef ref(&property_name, state.GetDocument());

  CSSValueList* dark_value = CSSValueList::CreateSpaceSeparated();
  dark_value->Append(*CSSIdentifierValue::Create(CSSValueID::kDark));

  CSSValueList* light_value = CSSValueList::CreateSpaceSeparated();
  light_value->Append(*CSSIdentifierValue::Create(CSSValueID::kLight));

  To<Longhand>(ref.GetProperty())
      .ApplyValue(state, *dark_value,
                  static_cast<CSSProperty::ValueModeFlags>(
                      CSSProperty::ValueMode::kNormal));
  EXPECT_EQ(mojom::blink::ColorScheme::kDark,
            state.StyleBuilder().UsedColorScheme());

  To<Longhand>(ref.GetProperty())
      .ApplyValue(state, *light_value,
                  static_cast<CSSProperty::ValueModeFlags>(
                      CSSProperty::ValueMode::kNormal));
  EXPECT_EQ(mojom::blink::ColorScheme::kLight,
            state.StyleBuilder().UsedColorScheme());
}

TEST_F(ComputedStyleTest, ApplyLightDarkColor) {
  using css_test_helpers::ParseDeclarationBlock;

  Document& document = GetDocument();
  const ComputedStyle& initial =
      document.GetStyleResolver().InitialStyleForElement();

  ColorSchemeHelper color_scheme_helper(document);
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kDark);
  StyleResolverState state(document, *document.documentElement(),
                           nullptr /* StyleRecalcContext */,
                           StyleRequest(&initial));

  state.CreateNewClonedStyle(initial);

  CSSValueList* dark_value = CSSValueList::CreateSpaceSeparated();
  dark_value->Append(*CSSIdentifierValue::Create(CSSValueID::kDark));

  CSSValueList* light_value = CSSValueList::CreateSpaceSeparated();
  light_value->Append(*CSSIdentifierValue::Create(CSSValueID::kLight));

  auto* color_declaration = ParseDeclarationBlock(
      "color:light-dark(black, white)", CSSParserMode::kUASheetMode);
  auto* dark_declaration = ParseDeclarationBlock("color-scheme:dark");
  auto* light_declaration = ParseDeclarationBlock("color-scheme:light");

  StyleCascade cascade1(state);
  cascade1.MutableMatchResult().BeginAddingAuthorRulesForTreeScope(document);
  cascade1.MutableMatchResult().AddMatchedProperties(
      color_declaration, /*env_bindings=*/nullptr,
      {.origin = CascadeOrigin::kAuthor});
  cascade1.MutableMatchResult().AddMatchedProperties(
      dark_declaration, /*env_bindings=*/nullptr,
      {.origin = CascadeOrigin::kAuthor});
  cascade1.Apply();
  const ComputedStyle* style = state.StyleBuilder().CloneStyle();
  EXPECT_EQ(Color::kWhite, style->VisitedDependentColor(GetCSSPropertyColor()));

  StyleCascade cascade2(state);
  cascade2.MutableMatchResult().BeginAddingAuthorRulesForTreeScope(document);
  cascade2.MutableMatchResult().AddMatchedProperties(
      color_declaration, /*env_bindings=*/nullptr,
      {.origin = CascadeOrigin::kAuthor});
  cascade2.MutableMatchResult().AddMatchedProperties(
      light_declaration, /*env_bindings=*/nullptr,
      {.origin = CascadeOrigin::kAuthor});
  cascade2.Apply();
  style = state.StyleBuilder().CloneStyle();
  EXPECT_EQ(Color::kBlack, style->VisitedDependentColor(GetCSSPropertyColor()));
}

TEST_F(ComputedStyleTest, ApplyLightDarkBackgroundImage) {
  using css_test_helpers::ParseDeclarationBlock;

  Document& document = GetDocument();
  const ComputedStyle& initial =
      document.GetStyleResolver().InitialStyleForElement();

  ColorSchemeHelper color_scheme_helper(document);
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kDark);
  StyleResolverState state(document, *document.documentElement(),
                           nullptr /* StyleRecalcContext */,
                           StyleRequest(&initial));

  state.CreateNewClonedStyle(initial);

  auto* bgimage_declaration = ParseDeclarationBlock(
      "background-image:light-dark(none, url(dummy.png))", kUASheetMode);
  auto* dark_declaration = ParseDeclarationBlock("color-scheme:dark");
  auto* light_declaration = ParseDeclarationBlock("color-scheme:light");

  StyleCascade cascade1(state);
  cascade1.MutableMatchResult().BeginAddingAuthorRulesForTreeScope(document);
  cascade1.MutableMatchResult().AddMatchedProperties(
      bgimage_declaration, /*env_bindings=*/nullptr,
      {.origin = CascadeOrigin::kAuthor});
  cascade1.MutableMatchResult().AddMatchedProperties(
      dark_declaration, /*env_bindings=*/nullptr,
      {.origin = CascadeOrigin::kAuthor});
  cascade1.Apply();
  EXPECT_TRUE(state.TakeStyle()->HasBackgroundImage());

  state.CreateNewClonedStyle(initial);

  StyleCascade cascade2(state);
  cascade2.MutableMatchResult().BeginAddingAuthorRulesForTreeScope(document);
  cascade2.MutableMatchResult().AddMatchedProperties(
      bgimage_declaration, /*env_bindings=*/nullptr,
      {.origin = CascadeOrigin::kAuthor});
  cascade2.MutableMatchResult().AddMatchedProperties(
      light_declaration, /*env_bindings=*/nullptr,
      {.origin = CascadeOrigin::kAuthor});
  cascade2.Apply();
  // 'none' in light-dark() computes to image(transparent), which is a
  // transparent background image.
  // https://drafts.csswg.org/css-color-5/#valdef-light-dark-none
  EXPECT_TRUE(state.TakeStyle()->HasBackgroundImage());
}

TEST_F(ComputedStyleTest, StrokeWidthZoomAndCalc) {
  Document& document = GetDocument();
  const ComputedStyle& initial =
      document.GetStyleResolver().InitialStyleForElement();

  StyleResolverState state(document, *document.documentElement(),
                           nullptr /* StyleRecalcContext */,
                           StyleRequest(&initial));

  state.CreateNewClonedStyle(initial);
  state.StyleBuilder().SetEffectiveZoom(1.5);

  auto* calc_value = CSSMathFunctionValue::Create(
      CSSMathExpressionNumericLiteral::Create(CSSNumericLiteralValue::Create(
          10, CSSPrimitiveValue::UnitType::kNumber)));

  GetCSSPropertyStrokeWidth().ApplyValue(
      state, *calc_value,
      static_cast<CSSProperty::ValueModeFlags>(
          CSSProperty::ValueMode::kNormal));
  const ComputedStyle* style = state.TakeStyle();
  auto* computed_value =
      GetCSSPropertyStrokeWidth().CSSValueFromComputedStyleInternal(
          *style, nullptr /* layout_object */, false /* allow_visited_style */,
          CSSValuePhase::kComputedValue);
  ASSERT_TRUE(computed_value);
  ASSERT_EQ("calc(10px)", computed_value->CssText());
}

TEST_F(ComputedStyleTest, InitialVariableNamesEmpty) {
  const ComputedStyle* style = InitialComputedStyle();
  EXPECT_TRUE(style->GetVariableNames().empty());
}

TEST_F(ComputedStyleTest, InitialVariableNames) {
  using css_test_helpers::CreateLengthRegistration;

  PropertyRegistry* registry = MakeGarbageCollected<PropertyRegistry>();
  registry->RegisterProperty(AtomicString("--x"),
                             *CreateLengthRegistration("--x", 1));
  registry->RegisterProperty(AtomicString("--y"),
                             *CreateLengthRegistration("--y", 2));

  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  builder.SetInitialData(
      MakeGarbageCollected<StyleInitialData>(GetDocument(), *registry));
  const ComputedStyle* style = builder.TakeStyle();

  EXPECT_EQ(2u, style->GetVariableNames().size());
  EXPECT_TRUE(style->GetVariableNames().Contains("--x"));
  EXPECT_TRUE(style->GetVariableNames().Contains("--y"));
}

TEST_F(ComputedStyleTest, InheritedVariableNames) {
  using css_test_helpers::CreateVariableData;

  const bool inherited = true;
  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  builder.SetVariableData(AtomicString("--a"), CreateVariableData("foo"),
                          inherited);
  builder.SetVariableData(AtomicString("--b"), CreateVariableData("bar"),
                          inherited);
  const ComputedStyle* style = builder.TakeStyle();

  EXPECT_EQ(2u, style->GetVariableNames().size());
  EXPECT_TRUE(style->GetVariableNames().Contains("--a"));
  EXPECT_TRUE(style->GetVariableNames().Contains("--b"));
}

TEST_F(ComputedStyleTest, PrivateVariablesNotEnumerated) {
  const AtomicString name = PropertyRegistry::AllocatePrivatePropertyName();
  CSSVariableData* data = css_test_helpers::CreateVariableData("green");
  const CSSValue* value = CSSIdentifierValue::Create(CSSValueID::kGreen);
  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  builder.SetVariableData(name, data, /*is_inherited_property=*/true);
  builder.SetVariableValue(name, value, /*is_inherited_property=*/true);
  builder.SetVariableData(AtomicString("--public"), data,
                          /*is_inherited_property=*/true);
  const ComputedStyle* style = builder.TakeStyle();

  EXPECT_EQ(data, style->GetVariableData(name));
  EXPECT_EQ(value, style->InheritedPrivateVariables().GetValue(name).value_or(
                       nullptr));
  EXPECT_FALSE(style->InheritedVariables().GetData(name).has_value());
  EXPECT_FALSE(style->InheritedVariables().GetValue(name).has_value());
  ASSERT_EQ(1u, style->GetVariableNamesCount());
  EXPECT_EQ(AtomicString("--public"), style->GetVariableNames()[0]);
}

TEST_F(ComputedStyleTest, NonInheritedVariableNames) {
  using css_test_helpers::CreateVariableData;

  const bool inherited = true;
  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  builder.SetVariableData(AtomicString("--a"), CreateVariableData("foo"),
                          !inherited);
  builder.SetVariableData(AtomicString("--b"), CreateVariableData("bar"),
                          !inherited);
  const ComputedStyle* style = builder.TakeStyle();

  EXPECT_EQ(2u, style->GetVariableNames().size());
  EXPECT_TRUE(style->GetVariableNames().Contains("--a"));
  EXPECT_TRUE(style->GetVariableNames().Contains("--b"));
}

TEST_F(ComputedStyleTest, InheritedAndNonInheritedVariableNames) {
  using css_test_helpers::CreateVariableData;

  const bool inherited = true;
  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  builder.SetVariableData(AtomicString("--a"), CreateVariableData("foo"),
                          inherited);
  builder.SetVariableData(AtomicString("--b"), CreateVariableData("bar"),
                          inherited);
  builder.SetVariableData(AtomicString("--d"), CreateVariableData("foz"),
                          !inherited);
  builder.SetVariableData(AtomicString("--c"), CreateVariableData("baz"),
                          !inherited);
  const ComputedStyle* style = builder.TakeStyle();

  EXPECT_EQ(4u, style->GetVariableNames().size());
  EXPECT_TRUE(style->GetVariableNames().Contains("--a"));
  EXPECT_TRUE(style->GetVariableNames().Contains("--b"));
  EXPECT_TRUE(style->GetVariableNames().Contains("--c"));
  EXPECT_TRUE(style->GetVariableNames().Contains("--d"));
}

TEST_F(ComputedStyleTest, InitialAndInheritedAndNonInheritedVariableNames) {
  using css_test_helpers::CreateLengthRegistration;
  using css_test_helpers::CreateVariableData;

  PropertyRegistry* registry = MakeGarbageCollected<PropertyRegistry>();
  registry->RegisterProperty(AtomicString("--b"),
                             *CreateLengthRegistration("--b", 1));
  registry->RegisterProperty(AtomicString("--e"),
                             *CreateLengthRegistration("--e", 2));

  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  builder.SetInitialData(
      MakeGarbageCollected<StyleInitialData>(GetDocument(), *registry));

  const bool inherited = true;
  builder.SetVariableData(AtomicString("--a"), CreateVariableData("foo"),
                          inherited);
  builder.SetVariableData(AtomicString("--b"), CreateVariableData("bar"),
                          inherited);
  builder.SetVariableData(AtomicString("--d"), CreateVariableData("foz"),
                          !inherited);
  builder.SetVariableData(AtomicString("--c"), CreateVariableData("baz"),
                          !inherited);
  const ComputedStyle* style = builder.TakeStyle();

  EXPECT_EQ(5u, style->GetVariableNames().size());
  EXPECT_TRUE(style->GetVariableNames().Contains("--a"));
  EXPECT_TRUE(style->GetVariableNames().Contains("--b"));
  EXPECT_TRUE(style->GetVariableNames().Contains("--c"));
  EXPECT_TRUE(style->GetVariableNames().Contains("--d"));
  EXPECT_TRUE(style->GetVariableNames().Contains("--e"));
}

TEST_F(ComputedStyleTest, GetVariableNamesCount_Invalidation) {
  const ComputedStyle* style = InitialComputedStyle();
  EXPECT_EQ(style->GetVariableNamesCount(), 0u);

  auto* data = css_test_helpers::CreateVariableData("foo");
  ComputedStyleBuilder builder(*style);
  builder.SetVariableData(AtomicString("--x"), data, false);
  style = builder.TakeStyle();
  EXPECT_EQ(style->GetVariableNamesCount(), 1u);

  builder = ComputedStyleBuilder(*style);
  builder.SetVariableData(AtomicString("--y"), data, false);
  style = builder.TakeStyle();
  EXPECT_EQ(style->GetVariableNamesCount(), 2u);

  builder = ComputedStyleBuilder(*style);
  builder.SetVariableData(AtomicString("--z"), data, true);
  style = builder.TakeStyle();
  EXPECT_EQ(style->GetVariableNamesCount(), 3u);
}

TEST_F(ComputedStyleTest, GetVariableNames_Invalidation) {
  const ComputedStyle* style;

  auto* data = css_test_helpers::CreateVariableData("foo");
  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  builder.SetVariableData(AtomicString("--x"), data, false);
  style = builder.TakeStyle();
  EXPECT_EQ(style->GetVariableNames().size(), 1u);
  EXPECT_TRUE(style->GetVariableNames().Contains("--x"));

  builder = ComputedStyleBuilder(*style);
  builder.SetVariableData(AtomicString("--y"), data, false);
  style = builder.TakeStyle();
  EXPECT_EQ(style->GetVariableNames().size(), 2u);
  EXPECT_TRUE(style->GetVariableNames().Contains("--x"));
  EXPECT_TRUE(style->GetVariableNames().Contains("--y"));

  builder = ComputedStyleBuilder(*style);
  builder.SetVariableData(AtomicString("--z"), data, true);
  style = builder.TakeStyle();
  EXPECT_EQ(style->GetVariableNames().size(), 3u);
  EXPECT_TRUE(style->GetVariableNames().Contains("--x"));
  EXPECT_TRUE(style->GetVariableNames().Contains("--y"));
  EXPECT_TRUE(style->GetVariableNames().Contains("--z"));
}

TEST_F(ComputedStyleTest, GetVariableNamesWithInitialData_Invalidation) {
  using css_test_helpers::CreateLengthRegistration;

  const ComputedStyle* style;

  {
    ComputedStyleBuilder builder = CreateComputedStyleBuilder();
    PropertyRegistry* registry = MakeGarbageCollected<PropertyRegistry>();
    registry->RegisterProperty(AtomicString("--x"),
                               *CreateLengthRegistration("--x", 1));
    builder.SetInitialData(
        MakeGarbageCollected<StyleInitialData>(GetDocument(), *registry));
    style = builder.TakeStyle();
  }
  EXPECT_EQ(style->GetVariableNames().size(), 1u);
  EXPECT_TRUE(style->GetVariableNames().Contains("--x"));

  // Not set StyleInitialData to something else.
  {
    ComputedStyleBuilder builder(*style);
    PropertyRegistry* registry = MakeGarbageCollected<PropertyRegistry>();
    registry->RegisterProperty(AtomicString("--y"),
                               *CreateLengthRegistration("--y", 2));
    registry->RegisterProperty(AtomicString("--z"),
                               *CreateLengthRegistration("--z", 3));
    builder.SetInitialData(
        MakeGarbageCollected<StyleInitialData>(GetDocument(), *registry));
    style = builder.TakeStyle();
  }
  EXPECT_EQ(style->GetVariableNames().size(), 2u);
  EXPECT_TRUE(style->GetVariableNames().Contains("--y"));
  EXPECT_TRUE(style->GetVariableNames().Contains("--z"));
}

TEST_F(ComputedStyleTest, BorderWidthZoom) {
  Document& document = GetDocument();
  document.body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      div {
        border-top-style: solid;
        column-rule-style: solid;
        outline-style: solid;
        border-top-width: var(--x);
        column-rule-width: var(--x);
        outline-width: var(--x);
        zoom: 2;
      }
      #thin { --x: thin; }
      #medium { --x: medium; }
      #thick { --x: thick; }
    </style>
    <div id="thin"></div>
    <div id="medium"></div>
    <div id="thick"></div>
  )HTML");
  document.View()->UpdateAllLifecyclePhasesForTest();

  const struct {
    const ComputedStyle* style;
    double expected_px;
    STACK_ALLOCATED();
  } tests[] = {
      {document.getElementById(AtomicString("thin"))->GetComputedStyle(), 1.0},
      {document.getElementById(AtomicString("medium"))->GetComputedStyle(),
       3.0},
      {document.getElementById(AtomicString("thick"))->GetComputedStyle(), 5.0},
  };

  for (const auto& test : tests) {
    for (const Longhand* property :
         {static_cast<const Longhand*>(&GetCSSPropertyBorderTopWidth()),
          static_cast<const Longhand*>(&GetCSSPropertyOutlineWidth()),
          static_cast<const Longhand*>(&GetCSSPropertyColumnRuleWidth())}) {
      const Longhand& longhand = To<Longhand>(*property);
      auto* computed_value = longhand.CSSValueFromComputedStyleInternal(
          *test.style, nullptr /* layout_object */,
          false /* allow_visited_style */, CSSValuePhase::kComputedValue);
      AtomicString prop_name = longhand.GetCSSPropertyName().ToAtomicString();
      ASSERT_TRUE(computed_value) << prop_name;
      const CSSNumericLiteralValue* numeric_value = nullptr;
      if (property == &GetCSSPropertyColumnRuleWidth()) {
        auto* list = DynamicTo<CSSValueList>(computed_value);
        ASSERT_TRUE(list);
        ASSERT_EQ(list->length(), 1);
        numeric_value = DynamicTo<CSSNumericLiteralValue>(list->First());
      } else {
        numeric_value = DynamicTo<CSSNumericLiteralValue>(computed_value);
      }
      ASSERT_TRUE(numeric_value) << prop_name;
      EXPECT_TRUE(numeric_value->IsPx()) << prop_name;
      EXPECT_EQ(test.expected_px, numeric_value->DoubleValue()) << prop_name;
    }
  }
}

TEST_F(ComputedStyleTest, BorderWidthConversion) {
  // Tests that Border, Outline and Column Rule Widths
  // are converted as expected.

  Document& document = GetDocument();
  document.body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      div {
        border-top-style: solid;
        column-rule-style: solid;
        outline-style: solid;
        border-top-width: var(--x);
        column-rule-width: var(--x);
        outline-width: var(--x);
      }
      #t1 { --x: 0px; }
      #t2 { --x: 0.1px; }
      #t3 { --x: 0.5px; }
      #t4 { --x: 0.9px; }
      #t5 { --x: 1.0px; }
      #t6 { --x: 3.0px; }
      #t7 { --x: 3.3px; }
      #t8 { --x: 3.5px; }
      #t9 { --x: 3.9px; }
      #t10 { --x: 3.999px; }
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
    <div id="t10"></div>
  )HTML");
  document.View()->UpdateAllLifecyclePhasesForTest();

  const struct {
    const ComputedStyle* style;
    double expected_px;
    STACK_ALLOCATED();
  } tests[] = {
      {document.getElementById(AtomicString("t1"))->GetComputedStyle(), 0.0},
      {document.getElementById(AtomicString("t2"))->GetComputedStyle(), 1.0},
      {document.getElementById(AtomicString("t3"))->GetComputedStyle(), 1.0},
      {document.getElementById(AtomicString("t4"))->GetComputedStyle(), 1.0},
      {document.getElementById(AtomicString("t5"))->GetComputedStyle(), 1.0},
      {document.getElementById(AtomicString("t6"))->GetComputedStyle(), 3.0},
      {document.getElementById(AtomicString("t7"))->GetComputedStyle(), 3.0},
      {document.getElementById(AtomicString("t8"))->GetComputedStyle(), 3.0},
      {document.getElementById(AtomicString("t9"))->GetComputedStyle(), 3.0},
      {document.getElementById(AtomicString("t10"))->GetComputedStyle(), 3.0},
  };

  for (const auto& test : tests) {
    for (const Longhand* longhand :
         {static_cast<const Longhand*>(&GetCSSPropertyBorderTopWidth()),
          static_cast<const Longhand*>(&GetCSSPropertyOutlineWidth()),
          static_cast<const Longhand*>(&GetCSSPropertyColumnRuleWidth())}) {
      auto* computed_value = longhand->CSSValueFromComputedStyleInternal(
          *test.style, nullptr /* layout_object */,
          false /* allow_visited_style */, CSSValuePhase::kComputedValue);
      ASSERT_NE(computed_value, nullptr);
      const CSSNumericLiteralValue* numeric_value = nullptr;
      if (longhand == &GetCSSPropertyColumnRuleWidth()) {
        auto* list = DynamicTo<CSSValueList>(computed_value);
        ASSERT_TRUE(list);
        ASSERT_EQ(list->length(), 1);
        numeric_value = DynamicTo<CSSNumericLiteralValue>(list->First());
      } else {
        numeric_value = DynamicTo<CSSNumericLiteralValue>(computed_value);
      }
      ASSERT_NE(numeric_value, nullptr);
      EXPECT_TRUE(numeric_value->IsPx());
      EXPECT_DOUBLE_EQ(test.expected_px, numeric_value->DoubleValue());
    }
  }
}

TEST_F(ComputedStyleTest, BorderWidthConversionWithZoom) {
  // Tests that Border Widths
  // are converted as expected when Zoom is applied.

  Document& document = GetDocument();
  document.body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      div {
        border-top-style: solid;
        border-top-width: var(--x);
        zoom: 2;
      }
      #t1 { --x: thin; }
      #t2 { --x: medium; }
      #t3 { --x: thick; }
      #t4 { --x: 0px; }
      #t5 { --x: 0.1px; }
      #t6 { --x: 0.5px; }
      #t7 { --x: 0.9px; }
      #t8 { --x: 1.0px; }
      #t9 { --x: 1.5px; }
      #t10 { --x: 3.0px; }
      #t11 { --x: 3.3px; }
      #t12 { --x: 3.5px; }
      #t13 { --x: 3.9px; }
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
    <div id="t10"></div>
    <div id="t11"></div>
    <div id="t12"></div>
    <div id="t13"></div>
  )HTML");
  document.View()->UpdateAllLifecyclePhasesForTest();

  const struct {
    const ComputedStyle* style;
    int expected_px;
    STACK_ALLOCATED();
  } tests[] = {
      {document.getElementById(AtomicString("t1"))->GetComputedStyle(), 2},
      {document.getElementById(AtomicString("t2"))->GetComputedStyle(), 6},
      {document.getElementById(AtomicString("t3"))->GetComputedStyle(), 10},
      {document.getElementById(AtomicString("t4"))->GetComputedStyle(), 0},
      {document.getElementById(AtomicString("t5"))->GetComputedStyle(), 1},
      {document.getElementById(AtomicString("t6"))->GetComputedStyle(), 1},
      {document.getElementById(AtomicString("t7"))->GetComputedStyle(), 1},
      {document.getElementById(AtomicString("t8"))->GetComputedStyle(), 2},
      {document.getElementById(AtomicString("t9"))->GetComputedStyle(), 3},
      {document.getElementById(AtomicString("t10"))->GetComputedStyle(), 6},
      {document.getElementById(AtomicString("t11"))->GetComputedStyle(), 6},
      {document.getElementById(AtomicString("t12"))->GetComputedStyle(), 7},
      {document.getElementById(AtomicString("t13"))->GetComputedStyle(), 7},
  };

  for (const auto& test : tests) {
    auto width = test.style->BorderTopWidth();
    EXPECT_EQ(test.expected_px, width);
  }
}

TEST_F(ComputedStyleTest,
       TextDecorationEqualDoesNotRequireRecomputeInkOverflow) {
  using css_test_helpers::ParseDeclarationBlock;

  Document& document = GetDocument();
  document.body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      div {
        text-decoration: underline solid green 5px;
        text-underline-offset: 2px;
        text-underline-position: under;
      }
    </style>
    <div id="style"></div>
    <div id="clone"></div>
    <div id="other" style="text-decoration-color: blue;"></div>
  )HTML",
                                                   ASSERT_NO_EXCEPTION);
  document.View()->UpdateAllLifecyclePhasesForTest();

  const ComputedStyle* style =
      document.getElementById(AtomicString("style"))->GetComputedStyle();
  const ComputedStyle* clone =
      document.getElementById(AtomicString("clone"))->GetComputedStyle();
  const ComputedStyle* other =
      document.getElementById(AtomicString("other"))->GetComputedStyle();

  EXPECT_EQ(TextDecorationLine::kUnderline, style->TextDecorationsInEffect());

  StyleDifference diff1 = style->VisualInvalidationDiff(GetDocument(), *clone);
  EXPECT_FALSE(diff1.needs_recompute_visual_overflow);

  // Different color, should not invalidate.
  StyleDifference diff2 = style->VisualInvalidationDiff(GetDocument(), *other);
  EXPECT_FALSE(diff2.needs_recompute_visual_overflow);
}

TEST_F(ComputedStyleTest, TextDecorationNotEqualRequiresRecomputeInkOverflow) {
  using css_test_helpers::ParseDeclarationBlock;

  ScopedCSSTextDecorationInsetForTest text_decoration_inset(true);

  Document& document = GetDocument();
  document.body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      div {
        text-decoration: underline solid green 5px;
        text-underline-offset: 2px;
        text-underline-position: under;
      }
    </style>
    <div id="style"></div>
    <div id="wavy" style="text-decoration-style: wavy;"></div>
    <div id="overline" style="text-decoration-line: overline;"></div>
    <div id="thickness" style="text-decoration-thickness: 3px;"></div>
    <div id="offset" style="text-underline-offset: 4px;"></div>
    <div id="position" style="text-underline-position: left;"></div>
    <div id="inset" style="text-decoration-inset: 6px;"></div>
  )HTML",
                                                   ASSERT_NO_EXCEPTION);
  document.View()->UpdateAllLifecyclePhasesForTest();

  const ComputedStyle* style =
      document.getElementById(AtomicString("style"))->GetComputedStyle();
  const ComputedStyle* wavy =
      document.getElementById(AtomicString("wavy"))->GetComputedStyle();
  const ComputedStyle* overline =
      document.getElementById(AtomicString("overline"))->GetComputedStyle();
  const ComputedStyle* thickness =
      document.getElementById(AtomicString("thickness"))->GetComputedStyle();
  const ComputedStyle* offset =
      document.getElementById(AtomicString("offset"))->GetComputedStyle();
  const ComputedStyle* position =
      document.getElementById(AtomicString("position"))->GetComputedStyle();
  const ComputedStyle* inset =
      document.getElementById(AtomicString("inset"))->GetComputedStyle();

  // Change decoration style
  StyleDifference diff_decoration_style =
      style->VisualInvalidationDiff(GetDocument(), *wavy);
  EXPECT_TRUE(diff_decoration_style.needs_recompute_visual_overflow);

  // Change decoration line
  StyleDifference diff_decoration_line =
      style->VisualInvalidationDiff(GetDocument(), *overline);
  EXPECT_TRUE(diff_decoration_line.needs_recompute_visual_overflow);

  // Change decoration thickness
  StyleDifference diff_decoration_thickness =
      style->VisualInvalidationDiff(GetDocument(), *thickness);
  EXPECT_TRUE(diff_decoration_thickness.needs_recompute_visual_overflow);

  // Change underline offset
  StyleDifference diff_underline_offset =
      style->VisualInvalidationDiff(GetDocument(), *offset);
  EXPECT_TRUE(diff_underline_offset.needs_recompute_visual_overflow);

  // Change underline position
  StyleDifference diff_underline_position =
      style->VisualInvalidationDiff(GetDocument(), *position);
  EXPECT_TRUE(diff_underline_position.needs_recompute_visual_overflow);

  // Change text-decoration-inset
  StyleDifference diff_inset =
      style->VisualInvalidationDiff(GetDocument(), *inset);
  EXPECT_TRUE(diff_inset.needs_recompute_visual_overflow);
}

// Verify that cloned ComputedStyle is independent from source, i.e.
// copy-on-write works as expected.
TEST_F(ComputedStyleTest, ClonedStyleAnimationsAreIndependent) {
  ComputedStyleBuilder builder = CreateComputedStyleBuilder();

  auto& animations = builder.AccessAnimations();
  animations.DelayStartList().clear();
  animations.DelayStartList().push_back(CSSAnimationData::InitialDelayStart());
  const ComputedStyle* style = builder.TakeStyle();
  EXPECT_EQ(1u, style->Animations()->DelayStartList().size());

  builder = ComputedStyleBuilder(*style);
  auto& cloned_style_animations = builder.AccessAnimations();
  EXPECT_EQ(1u, cloned_style_animations.DelayStartList().size());
  cloned_style_animations.DelayStartList().push_back(
      CSSAnimationData::InitialDelayStart());
  const ComputedStyle* cloned_style = builder.TakeStyle();

  EXPECT_EQ(2u, cloned_style->Animations()->DelayStartList().size());
  EXPECT_EQ(1u, style->Animations()->DelayStartList().size());
}

TEST_F(ComputedStyleTest, ClonedStyleTransitionsAreIndependent) {
  ComputedStyleBuilder builder = CreateComputedStyleBuilder();

  auto& transitions = builder.AccessTransitions();
  transitions.PropertyList().clear();
  transitions.PropertyList().push_back(CSSTransitionData::InitialProperty());
  const ComputedStyle* style = builder.TakeStyle();
  EXPECT_EQ(1u, style->Transitions()->PropertyList().size());

  builder = ComputedStyleBuilder(*style);
  auto& cloned_style_transitions = builder.AccessTransitions();
  EXPECT_EQ(1u, cloned_style_transitions.PropertyList().size());
  cloned_style_transitions.PropertyList().push_back(
      CSSTransitionData::InitialProperty());
  const ComputedStyle* cloned_style = builder.TakeStyle();

  EXPECT_EQ(2u, cloned_style->Transitions()->PropertyList().size());
  EXPECT_EQ(1u, style->Transitions()->PropertyList().size());
}

TEST_F(ComputedStyleTest, ApplyInitialAnimationNameAndTransitionProperty) {
  Document& document = GetDocument();
  const ComputedStyle& initial =
      document.GetStyleResolver().InitialStyleForElement();

  StyleResolverState state(document, *document.documentElement(),
                           nullptr /* StyleRecalcContext */,
                           StyleRequest(&initial));

  state.CreateNewClonedStyle(initial);
  EXPECT_FALSE(state.StyleBuilder().Animations());
  EXPECT_FALSE(state.StyleBuilder().Transitions());

  GetCSSPropertyAnimationName().ApplyInitial(state);
  GetCSSPropertyTransitionProperty().ApplyInitial(state);
  EXPECT_FALSE(state.StyleBuilder().Animations());
  EXPECT_FALSE(state.StyleBuilder().Transitions());
}

#define TEST_STYLE_VALUE_NO_DIFF(field_name)                       \
  {                                                                \
    ComputedStyleBuilder builder1 = CreateComputedStyleBuilder();  \
    ComputedStyleBuilder builder2 = CreateComputedStyleBuilder();  \
    builder1.Set##field_name(                                      \
        ComputedStyleInitialValues::Initial##field_name());        \
    builder2.Set##field_name(                                      \
        ComputedStyleInitialValues::Initial##field_name());        \
    const ComputedStyle* style1 = builder1.TakeStyle();            \
    const ComputedStyle* style2 = builder2.TakeStyle();            \
    auto diff = style1->VisualInvalidationDiff(document, *style2); \
    EXPECT_FALSE(diff.HasDifference());                            \
  }

TEST_F(ComputedStyleTest, SvgStrokeStyleShouldCompareValue) {
  Document& document = GetDocument();
  TEST_STYLE_VALUE_NO_DIFF(StrokeOpacity);
  TEST_STYLE_VALUE_NO_DIFF(StrokeMiterLimit);
  TEST_STYLE_VALUE_NO_DIFF(StrokeWidth);
  TEST_STYLE_VALUE_NO_DIFF(StrokeDashOffset);
  TEST_STYLE_VALUE_NO_DIFF(StrokeDashArray);

  TEST_STYLE_VALUE_NO_DIFF(StrokePaint);
  TEST_STYLE_VALUE_NO_DIFF(InternalVisitedStrokePaint);
}

TEST_F(ComputedStyleTest, SvgMiscStyleShouldCompareValue) {
  Document& document = GetDocument();
  TEST_STYLE_VALUE_NO_DIFF(FloodColor);
  TEST_STYLE_VALUE_NO_DIFF(FloodOpacity);
  TEST_STYLE_VALUE_NO_DIFF(LightingColor);
  TEST_STYLE_VALUE_NO_DIFF(BaselineShift);
}

TEST_F(ComputedStyleTest, ShouldApplyAnyContainment) {
  Document& document = GetDocument();

  auto* html = document.documentElement();
  auto* body = document.body();
  ASSERT_TRUE(html);
  ASSERT_TRUE(body);

  std::vector display_types = {CSSValueID::kInline,
                               CSSValueID::kBlock,
                               CSSValueID::kListItem,
                               CSSValueID::kInlineBlock,
                               CSSValueID::kTable,
                               CSSValueID::kInlineTable,
                               CSSValueID::kTableRowGroup,
                               CSSValueID::kTableHeaderGroup,
                               CSSValueID::kTableFooterGroup,
                               CSSValueID::kTableRow,
                               CSSValueID::kTableColumnGroup,
                               CSSValueID::kTableColumn,
                               CSSValueID::kTableCell,
                               CSSValueID::kTableCaption,
                               CSSValueID::kWebkitBox,
                               CSSValueID::kWebkitInlineBox,
                               CSSValueID::kFlex,
                               CSSValueID::kInlineFlex,
                               CSSValueID::kGrid,
                               CSSValueID::kInlineGrid,
                               CSSValueID::kContents,
                               CSSValueID::kFlowRoot,
                               CSSValueID::kNone,
                               CSSValueID::kMath};
  for (auto contain :
       {CSSValueID::kNone, CSSValueID::kLayout, CSSValueID::kPaint,
        CSSValueID::kSize, CSSValueID::kStyle}) {
    html->SetInlineStyleProperty(CSSPropertyID::kContain,
                                 GetCSSValueNameAs<String>(contain));
    body->SetInlineStyleProperty(CSSPropertyID::kContain,
                                 GetCSSValueNameAs<String>(contain));
    for (auto html_display : display_types) {
      html->SetInlineStyleProperty(CSSPropertyID::kDisplay, html_display);
      for (auto body_display : display_types) {
        body->SetInlineStyleProperty(CSSPropertyID::kDisplay, body_display);
        document.View()->UpdateAllLifecyclePhasesForTest();

        if (!html->GetLayoutObject()) {
          EXPECT_TRUE(!html->GetComputedStyle());
          continue;
        }
        EXPECT_EQ(
            html->GetLayoutObject()->ShouldApplyAnyContainment(),
            html->GetLayoutObject()->Style().ShouldApplyAnyContainment(*html))
            << "html contain:" << GetCSSValueName(contain)
            << " display:" << GetCSSValueName(html_display);
        if (!body->GetLayoutObject()) {
          if (const auto* body_style = body->GetComputedStyle()) {
            EXPECT_EQ(body_style->Display(), EDisplay::kContents);
            EXPECT_EQ(body_style->ShouldApplyAnyContainment(*body),
                      contain == CSSValueID::kStyle);
          }
          continue;
        }
        EXPECT_EQ(
            body->GetLayoutObject()->ShouldApplyAnyContainment(),
            body->GetLayoutObject()->Style().ShouldApplyAnyContainment(*body))
            << "body contain:" << GetCSSValueName(contain)
            << " display:" << GetCSSValueName(body_display);
      }
    }
  }
}

#if DCHECK_IS_ON()

TEST_F(ComputedStyleTest, DebugDiffFields) {
  using DebugField = ComputedStyleBase::DebugField;

  ComputedStyleBuilder builder1 = CreateComputedStyleBuilder();
  ComputedStyleBuilder builder2 = CreateComputedStyleBuilder();

  builder1.SetWidth(Length(100.0, Length::kFixed));
  builder2.SetWidth(Length(200.0, Length::kFixed));

  const ComputedStyle* style1 = builder1.TakeStyle();
  const ComputedStyle* style2 = builder2.TakeStyle();

  EXPECT_EQ(0u, style1->DebugDiffFields(*style1).size());
  EXPECT_EQ(0u, style2->DebugDiffFields(*style2).size());

  EXPECT_EQ(1u, style1->DebugDiffFields(*style2).size());

  // The extra quotes are unfortunate, but comes from operator<< on String.
  EXPECT_EQ(DebugField::width_, style1->DebugDiffFields(*style2)[0].field);
  EXPECT_EQ("\"Length(Fixed, 100)\"",
            style1->DebugDiffFields(*style2)[0].actual);
  EXPECT_EQ("\"Length(Fixed, 200)\"",
            style1->DebugDiffFields(*style2)[0].correct);

  EXPECT_EQ("width_",
            ComputedStyleBase::DebugFieldToString(DebugField::width_));
}

TEST_F(ComputedStyleTest, DerivedDebugDiff) {
  using DebugField = ComputedStyleBase::DebugField;

  ComputedStyleBuilder builder1 = CreateComputedStyleBuilder();
  ComputedStyleBuilder builder2 = CreateComputedStyleBuilder();

  builder1.SetForcesStackingContext(true);

  const ComputedStyle* style1 = builder1.TakeStyle();
  const ComputedStyle* style2 = builder2.TakeStyle();

  ASSERT_EQ(2u, style1->DebugDiffFields(*style2).size());

  EXPECT_EQ(DebugField::forces_stacking_context_,
            style1->DebugDiffFields(*style2)[1].field);
  EXPECT_EQ("1", style1->DebugDiffFields(*style2)[1].actual);
  EXPECT_EQ("0", style1->DebugDiffFields(*style2)[1].correct);

  EXPECT_EQ(DebugField::is_stacking_context_without_containment_,
            style1->DebugDiffFields(*style2)[0].field);
  EXPECT_EQ("true", style1->DebugDiffFields(*style2)[0].actual);
  EXPECT_EQ("false", style1->DebugDiffFields(*style2)[0].correct);
}

TEST_F(ComputedStyleTest, DerivedDebugDiffLazy) {
  ComputedStyleBuilder builder1 = CreateComputedStyleBuilder();
  ComputedStyleBuilder builder2 = CreateComputedStyleBuilder();

  const ComputedStyle* style1 = builder1.TakeStyle();
  const ComputedStyle* style2 = builder2.TakeStyle();

  // Trigger lazy-evaluation of the field on *one* of the styles.
  EXPECT_FALSE(style1->IsStackingContextWithoutContainment());

  // We should not detect a difference, because ComputedStyle(Base) should
  // evaluate the field automatically when needed.
  EXPECT_EQ(0u, style1->DebugDiffFields(*style2).size());
}

#endif  // #if DCHECK_IS_ON()

TEST_F(ComputedStyleTest, LogicalScrollPaddingUtils) {
  ComputedStyleBuilder builder = CreateComputedStyleBuilder();

  Length left = Length::Fixed(1.0f);
  Length right = Length::Fixed(2.0f);
  Length top = Length::Fixed(3.0f);
  Length bottom = Length::Fixed(4.0f);

  builder.SetScrollPaddingLeft(left);
  builder.SetScrollPaddingRight(right);
  builder.SetScrollPaddingTop(top);
  builder.SetScrollPaddingBottom(bottom);

  // ltr

  builder.SetDirection(TextDirection::kLtr);
  builder.SetWritingMode(WritingMode::kHorizontalTb);
  const ComputedStyle* style = builder.TakeStyle();
  EXPECT_EQ(left, style->ScrollPaddingInlineStart());
  EXPECT_EQ(right, style->ScrollPaddingInlineEnd());
  EXPECT_EQ(top, style->ScrollPaddingBlockStart());
  EXPECT_EQ(bottom, style->ScrollPaddingBlockEnd());

  builder = ComputedStyleBuilder(*style);
  builder.SetDirection(TextDirection::kLtr);
  builder.SetWritingMode(WritingMode::kVerticalLr);
  style = builder.TakeStyle();
  EXPECT_EQ(top, style->ScrollPaddingInlineStart());
  EXPECT_EQ(bottom, style->ScrollPaddingInlineEnd());
  EXPECT_EQ(left, style->ScrollPaddingBlockStart());
  EXPECT_EQ(right, style->ScrollPaddingBlockEnd());

  builder = ComputedStyleBuilder(*style);
  builder.SetDirection(TextDirection::kLtr);
  builder.SetWritingMode(WritingMode::kVerticalRl);
  style = builder.TakeStyle();
  EXPECT_EQ(top, style->ScrollPaddingInlineStart());
  EXPECT_EQ(bottom, style->ScrollPaddingInlineEnd());
  EXPECT_EQ(right, style->ScrollPaddingBlockStart());
  EXPECT_EQ(left, style->ScrollPaddingBlockEnd());

  // rtl

  builder = ComputedStyleBuilder(*style);
  builder.SetDirection(TextDirection::kRtl);
  builder.SetWritingMode(WritingMode::kHorizontalTb);
  style = builder.TakeStyle();
  EXPECT_EQ(right, style->ScrollPaddingInlineStart());
  EXPECT_EQ(left, style->ScrollPaddingInlineEnd());
  EXPECT_EQ(top, style->ScrollPaddingBlockStart());
  EXPECT_EQ(bottom, style->ScrollPaddingBlockEnd());

  builder = ComputedStyleBuilder(*style);
  builder.SetDirection(TextDirection::kRtl);
  builder.SetWritingMode(WritingMode::kVerticalLr);
  style = builder.TakeStyle();
  EXPECT_EQ(bottom, style->ScrollPaddingInlineStart());
  EXPECT_EQ(top, style->ScrollPaddingInlineEnd());
  EXPECT_EQ(left, style->ScrollPaddingBlockStart());
  EXPECT_EQ(right, style->ScrollPaddingBlockEnd());

  builder = ComputedStyleBuilder(*style);
  builder.SetDirection(TextDirection::kRtl);
  builder.SetWritingMode(WritingMode::kVerticalRl);
  style = builder.TakeStyle();
  EXPECT_EQ(bottom, style->ScrollPaddingInlineStart());
  EXPECT_EQ(top, style->ScrollPaddingInlineEnd());
  EXPECT_EQ(right, style->ScrollPaddingBlockStart());
  EXPECT_EQ(left, style->ScrollPaddingBlockEnd());
}

TEST_F(ComputedStyleTest, BasicBuilder) {
  const ComputedStyle* original = InitialComputedStyle();

  Length left = Length::Fixed(1.0f);
  Length right = Length::Fixed(2.0f);

  ComputedStyleBuilder builder(*original);
  builder.SetScrollPaddingLeft(left);
  builder.SetScrollPaddingRight(right);

  const ComputedStyle* style = builder.TakeStyle();

  EXPECT_NE(left, original->ScrollPaddingLeft());
  EXPECT_NE(right, original->ScrollPaddingRight());

  EXPECT_EQ(left, style->ScrollPaddingLeft());
  EXPECT_EQ(right, style->ScrollPaddingRight());
}

TEST_F(ComputedStyleTest, MoveBuilder) {
  Length one = Length::Fixed(1.0f);

  ComputedStyleBuilder builder1(*InitialComputedStyle());
  builder1.SetScrollPaddingLeft(one);

  ComputedStyleBuilder builder2(std::move(builder1));

  const ComputedStyle* style2 = builder2.TakeStyle();
  ASSERT_TRUE(style2);
  EXPECT_EQ(one, style2->ScrollPaddingLeft());
}

TEST_F(ComputedStyleTest, MoveAssignBuilder) {
  Length one = Length::Fixed(1.0f);

  ComputedStyleBuilder builder1(*InitialComputedStyle());
  builder1.SetScrollPaddingLeft(one);

  ComputedStyleBuilder builder2(*InitialComputedStyle());
  builder2 = std::move(builder1);

  const ComputedStyle* style2 = builder2.TakeStyle();
  ASSERT_TRUE(style2);
  EXPECT_EQ(one, style2->ScrollPaddingLeft());
}

TEST_F(ComputedStyleTest, ScrollTimelineNameNoDiff) {
  ComputedStyleBuilder builder1(*InitialComputedStyle());
  ComputedStyleBuilder builder2(*InitialComputedStyle());

  HeapVector<Member<const ScopedCSSName>> names1;
  names1.push_back(
      MakeGarbageCollected<ScopedCSSName>(AtomicString("test"), nullptr));
  HeapVector<Member<const ScopedCSSName>> names2;
  names2.push_back(
      MakeGarbageCollected<ScopedCSSName>(AtomicString("test"), nullptr));

  builder1.SetScrollTimelineName(
      MakeGarbageCollected<ScopedCSSNameList>(std::move(names1)));
  builder2.SetScrollTimelineName(
      MakeGarbageCollected<ScopedCSSNameList>(std::move(names2)));

  const ComputedStyle* style1 = builder1.TakeStyle();
  const ComputedStyle* style2 = builder2.TakeStyle();

  EXPECT_EQ(ComputedStyle::Difference::kEqual,
            ComputedStyle::ComputeDifference(style1, style2));
}

TEST_F(ComputedStyleTest, ScrollTimelineAxisNoDiff) {
  ComputedStyleBuilder builder1(*InitialComputedStyle());
  ComputedStyleBuilder builder2(*InitialComputedStyle());

  builder1.SetScrollTimelineAxis(Vector<TimelineAxis>(1u, TimelineAxis::kY));
  builder2.SetScrollTimelineAxis(Vector<TimelineAxis>(1u, TimelineAxis::kY));

  const ComputedStyle* style1 = builder1.TakeStyle();
  const ComputedStyle* style2 = builder2.TakeStyle();

  EXPECT_EQ(ComputedStyle::Difference::kEqual,
            ComputedStyle::ComputeDifference(style1, style2));
}

TEST_F(ComputedStyleTest, ViewTimelineNameNoDiff) {
  ComputedStyleBuilder builder1(*InitialComputedStyle());
  ComputedStyleBuilder builder2(*InitialComputedStyle());

  HeapVector<Member<const ScopedCSSName>> names1;
  names1.push_back(
      MakeGarbageCollected<ScopedCSSName>(AtomicString("test"), nullptr));
  HeapVector<Member<const ScopedCSSName>> names2;
  names2.push_back(
      MakeGarbageCollected<ScopedCSSName>(AtomicString("test"), nullptr));

  builder1.SetViewTimelineName(
      MakeGarbageCollected<ScopedCSSNameList>(std::move(names1)));
  builder2.SetViewTimelineName(
      MakeGarbageCollected<ScopedCSSNameList>(std::move(names2)));

  const ComputedStyle* style1 = builder1.TakeStyle();
  const ComputedStyle* style2 = builder2.TakeStyle();

  EXPECT_EQ(ComputedStyle::Difference::kEqual,
            ComputedStyle::ComputeDifference(style1, style2));
}

TEST_F(ComputedStyleTest, ViewTimelineAxisNoDiff) {
  ComputedStyleBuilder builder1(*InitialComputedStyle());
  ComputedStyleBuilder builder2(*InitialComputedStyle());

  builder1.SetViewTimelineAxis(Vector<TimelineAxis>(1u, TimelineAxis::kY));
  builder2.SetViewTimelineAxis(Vector<TimelineAxis>(1u, TimelineAxis::kY));

  const ComputedStyle* style1 = builder1.TakeStyle();
  const ComputedStyle* style2 = builder2.TakeStyle();

  EXPECT_EQ(ComputedStyle::Difference::kEqual,
            ComputedStyle::ComputeDifference(style1, style2));
}

TEST_F(ComputedStyleTest, ViewTimelineInsetNoDiff) {
  ComputedStyleBuilder builder1(*InitialComputedStyle());
  ComputedStyleBuilder builder2(*InitialComputedStyle());

  builder1.SetViewTimelineInset(Vector<TimelineInset>(
      1u, TimelineInset(Length::Fixed(1.0f), Length::Fixed(1.0f))));
  builder2.SetViewTimelineInset(Vector<TimelineInset>(
      1u, TimelineInset(Length::Fixed(1.0f), Length::Fixed(1.0f))));

  const ComputedStyle* style1 = builder1.TakeStyle();
  const ComputedStyle* style2 = builder2.TakeStyle();

  EXPECT_EQ(ComputedStyle::Difference::kEqual,
            ComputedStyle::ComputeDifference(style1, style2));
}

TEST_F(ComputedStyleTest, ContainerNameNoDiff) {
  ComputedStyleBuilder builder1(*InitialComputedStyle());
  ComputedStyleBuilder builder2(*InitialComputedStyle());

  builder1.SetContainerName(Vector<AtomicString>({AtomicString("test")}));
  builder1.SetContainerType(kContainerTypeSize);
  builder2.SetContainerName(Vector<AtomicString>({AtomicString("test")}));
  builder2.SetContainerType(kContainerTypeSize);

  const ComputedStyle* style1 = builder1.TakeStyle();
  const ComputedStyle* style2 = builder2.TakeStyle();

  EXPECT_EQ(ComputedStyle::Difference::kEqual,
            ComputedStyle::ComputeDifference(style1, style2));
}

TEST_F(ComputedStyleTest, BackgroundRepeat) {
  Document& document = GetDocument();
  const ComputedStyle& initial =
      document.GetStyleResolver().InitialStyleForElement();

  StyleResolverState state(document, *document.documentElement(),
                           nullptr /* StyleRecalcContext */,
                           StyleRequest(&initial));

  state.CreateNewClonedStyle(initial);

  auto* repeat_style_value = MakeGarbageCollected<CSSRepeatStyleValue>(
      CSSIdentifierValue::Create(CSSValueID::kRepeatX));

  GetCSSPropertyBackgroundRepeat().ApplyValue(
      state, *repeat_style_value,
      static_cast<CSSProperty::ValueModeFlags>(
          CSSProperty::ValueMode::kNormal));
  const ComputedStyle* style = state.TakeStyle();
  auto* computed_value =
      GetCSSPropertyBackgroundRepeat().CSSValueFromComputedStyleInternal(
          *style, nullptr /* layout_object */, false /* allow_visited_style */,
          CSSValuePhase::kComputedValue);
  ASSERT_TRUE(computed_value);
  ASSERT_EQ("repeat-x", computed_value->CssText());
}

TEST_F(ComputedStyleTest, MaskRepeat) {
  Document& document = GetDocument();
  const ComputedStyle& initial =
      document.GetStyleResolver().InitialStyleForElement();

  StyleResolverState state(document, *document.documentElement(),
                           nullptr /* StyleRecalcContext */,
                           StyleRequest(&initial));

  state.CreateNewClonedStyle(initial);

  auto* repeat_style_value = MakeGarbageCollected<CSSRepeatStyleValue>(
      CSSIdentifierValue::Create(CSSValueID::kRepeatY));

  GetCSSPropertyMaskRepeat().ApplyValue(
      state, *repeat_style_value,
      static_cast<CSSProperty::ValueModeFlags>(
          CSSProperty::ValueMode::kNormal));
  const ComputedStyle* style = state.TakeStyle();
  auto* computed_value =
      GetCSSPropertyMaskRepeat().CSSValueFromComputedStyleInternal(
          *style, nullptr /* layout_object */, false /* allow_visited_style */,
          CSSValuePhase::kComputedValue);
  ASSERT_TRUE(computed_value);
  ASSERT_EQ("repeat-y", computed_value->CssText());
}

TEST_F(ComputedStyleTest, MaskMode) {
  Document& document = GetDocument();
  const ComputedStyle& initial =
      document.GetStyleResolver().InitialStyleForElement();

  StyleResolverState state(document, *document.documentElement(),
                           nullptr /* StyleRecalcContext */,
                           StyleRequest(&initial));

  state.CreateNewClonedStyle(initial);

  auto* mode_style_value = CSSIdentifierValue::Create(CSSValueID::kAlpha);

  GetCSSPropertyMaskMode().ApplyValue(state, *mode_style_value,
                                      static_cast<CSSProperty::ValueModeFlags>(
                                          CSSProperty::ValueMode::kNormal));
  const ComputedStyle* style = state.TakeStyle();
  auto* computed_value =
      GetCSSPropertyMaskMode().CSSValueFromComputedStyleInternal(
          *style, nullptr /* layout_object */, false /* allow_visited_style */,
          CSSValuePhase::kComputedValue);
  ASSERT_TRUE(computed_value);
  ASSERT_EQ("alpha", computed_value->CssText());
}

TEST_F(ComputedStyleTest, DynamicRangeLimitMixStandardToConstrainedHigh) {
  const DynamicRangeLimit limit(/*standard_mix=*/0.3f,
                                /*constrained_high_mix=*/0.7f);
  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  builder.SetDynamicRangeLimit(limit);
  auto* dynamic_range_limit_mix_value =
      GetCSSPropertyDynamicRangeLimit().CSSValueFromComputedStyleInternal(
          *builder.TakeStyle(), nullptr /* layout_object */,
          false /* allow_visited_style */, CSSValuePhase::kComputedValue);
  ASSERT_NE(dynamic_range_limit_mix_value, nullptr);

  EXPECT_EQ(dynamic_range_limit_mix_value->CssText(),
            "dynamic-range-limit-mix(standard 30%, constrained 70%)");

  Document& document = GetDocument();
  const ComputedStyle& initial =
      document.GetStyleResolver().InitialStyleForElement();

  StyleResolverState state(document, *document.documentElement(),
                           nullptr /* StyleRecalcContext */,
                           StyleRequest(&initial));

  state.CreateNewClonedStyle(initial);

  GetCSSPropertyDynamicRangeLimit().ApplyValue(
      state, *dynamic_range_limit_mix_value,
      static_cast<CSSProperty::ValueModeFlags>(
          CSSProperty::ValueMode::kNormal));

  const DynamicRangeLimit converted_limit =
      state.TakeStyle()->GetDynamicRangeLimit();
  EXPECT_FLOAT_EQ(converted_limit.standard_mix, limit.standard_mix);
  EXPECT_FLOAT_EQ(converted_limit.constrained_high_mix,
                  limit.constrained_high_mix);
}

TEST_F(ComputedStyleTest, DynamicRangeLimitMixStandardToHigh) {
  const DynamicRangeLimit limit(/*standard_mix=*/0.4f,
                                /*constrained_high_mix=*/0.f);
  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  builder.SetDynamicRangeLimit(limit);
  auto* dynamic_range_limit_mix_value =
      GetCSSPropertyDynamicRangeLimit().CSSValueFromComputedStyleInternal(
          *builder.TakeStyle(), nullptr /* layout_object */,
          false /* allow_visited_style */, CSSValuePhase::kComputedValue);
  ASSERT_NE(dynamic_range_limit_mix_value, nullptr);

  EXPECT_EQ(dynamic_range_limit_mix_value->CssText(),
            "dynamic-range-limit-mix(standard 40%, no-limit 60%)");

  Document& document = GetDocument();
  const ComputedStyle& initial =
      document.GetStyleResolver().InitialStyleForElement();

  StyleResolverState state(document, *document.documentElement(),
                           nullptr /* StyleRecalcContext */,
                           StyleRequest(&initial));

  state.CreateNewClonedStyle(initial);

  GetCSSPropertyDynamicRangeLimit().ApplyValue(
      state, *dynamic_range_limit_mix_value,
      static_cast<CSSProperty::ValueModeFlags>(
          CSSProperty::ValueMode::kNormal));

  const DynamicRangeLimit converted_limit =
      state.TakeStyle()->GetDynamicRangeLimit();
  EXPECT_FLOAT_EQ(converted_limit.standard_mix, limit.standard_mix);
  EXPECT_FLOAT_EQ(converted_limit.constrained_high_mix,
                  limit.constrained_high_mix);
}

TEST_F(ComputedStyleTest, DynamicRangeLimitMixConstrainedHighToHigh) {
  const DynamicRangeLimit limit(/*standard_mix=*/0.f,
                                /*constrained_high_mix=*/0.55f);
  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  builder.SetDynamicRangeLimit(limit);
  auto* dynamic_range_limit_mix_value =
      GetCSSPropertyDynamicRangeLimit().CSSValueFromComputedStyleInternal(
          *builder.TakeStyle(), nullptr /* layout_object */,
          false /* allow_visited_style */, CSSValuePhase::kComputedValue);
  ASSERT_NE(dynamic_range_limit_mix_value, nullptr);

  EXPECT_EQ(dynamic_range_limit_mix_value->CssText(),
            "dynamic-range-limit-mix(constrained 55%, no-limit 45%)");

  Document& document = GetDocument();
  const ComputedStyle& initial =
      document.GetStyleResolver().InitialStyleForElement();

  StyleResolverState state(document, *document.documentElement(),
                           nullptr /* StyleRecalcContext */,
                           StyleRequest(&initial));

  state.CreateNewClonedStyle(initial);

  GetCSSPropertyDynamicRangeLimit().ApplyValue(
      state, *dynamic_range_limit_mix_value,
      static_cast<CSSProperty::ValueModeFlags>(
          CSSProperty::ValueMode::kNormal));

  const DynamicRangeLimit converted_limit =
      state.TakeStyle()->GetDynamicRangeLimit();
  EXPECT_FLOAT_EQ(converted_limit.standard_mix, limit.standard_mix);
  EXPECT_FLOAT_EQ(converted_limit.constrained_high_mix,
                  limit.constrained_high_mix);
}

TEST_F(ComputedStyleTest, DynamicRangeLimitMixAllThree) {
  const DynamicRangeLimit limit(/*standard_mix=*/0.2f,
                                /*constrained_high_mix=*/0.6f);
  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  builder.SetDynamicRangeLimit(limit);
  auto* dynamic_range_limit_mix_value =
      GetCSSPropertyDynamicRangeLimit().CSSValueFromComputedStyleInternal(
          *builder.TakeStyle(), nullptr /* layout_object */,
          false /* allow_visited_style */, CSSValuePhase::kComputedValue);
  ASSERT_NE(dynamic_range_limit_mix_value, nullptr);

  EXPECT_EQ(
      dynamic_range_limit_mix_value->CssText(),
      "dynamic-range-limit-mix(standard 20%, constrained 60%, no-limit 20%)");

  Document& document = GetDocument();
  const ComputedStyle& initial =
      document.GetStyleResolver().InitialStyleForElement();

  StyleResolverState state(document, *document.documentElement(),
                           nullptr /* StyleRecalcContext */,
                           StyleRequest(&initial));

  state.CreateNewClonedStyle(initial);

  GetCSSPropertyDynamicRangeLimit().ApplyValue(
      state, *dynamic_range_limit_mix_value,
      static_cast<CSSProperty::ValueModeFlags>(
          CSSProperty::ValueMode::kNormal));

  const DynamicRangeLimit converted_limit =
      state.TakeStyle()->GetDynamicRangeLimit();
  EXPECT_FLOAT_EQ(converted_limit.standard_mix, limit.standard_mix);
  EXPECT_FLOAT_EQ(converted_limit.constrained_high_mix,
                  limit.constrained_high_mix);
}

TEST_F(ComputedStyleTest, ZoomInheritance) {
  Document& document = GetDocument();
  document.body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id="target" style="line-height: revert; zoom: 2;">Hello, world!</div>
  )HTML");
  document.View()->UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(true) << "Test passes if it doesn't hit a DCHECK.";
}

TEST_F(ComputedStyleTest, ColorSchemeFlagsIsNormal) {
  Document& document = GetDocument();
  ColorSchemeHelper color_scheme_helper(document);
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kLight);

  document.body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id="normal" style="color-scheme: normal"></div>
    <div id="light" style="color-scheme: light"></div>
    <div id="dark" style="color-scheme: dark"></div>
  )HTML");
  document.View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(GetDocument()
                  .getElementById(AtomicString("normal"))
                  ->ComputedStyleRef()
                  .ColorSchemeFlagsIsNormal());
  EXPECT_FALSE(GetDocument()
                   .getElementById(AtomicString("light"))
                   ->ComputedStyleRef()
                   .ColorSchemeFlagsIsNormal());
  EXPECT_FALSE(GetDocument()
                   .getElementById(AtomicString("dark"))
                   ->ComputedStyleRef()
                   .ColorSchemeFlagsIsNormal());
}

TEST_F(ComputedStyleTest, ColorSchemeFlagsIsNormal_WithMeta) {
  Document& document = GetDocument();
  ColorSchemeHelper color_scheme_helper(document);
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kLight);

  document.body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <meta name="color-scheme" content="light">
    <div id="normal" style="color-scheme: normal"></div>
    <div id="light" style="color-scheme: light"></div>
    <div id="dark" style="color-scheme: dark"></div>
  )HTML");
  document.View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(GetDocument()
                   .getElementById(AtomicString("normal"))
                   ->ComputedStyleRef()
                   .ColorSchemeFlagsIsNormal());
  EXPECT_FALSE(GetDocument()
                   .getElementById(AtomicString("light"))
                   ->ComputedStyleRef()
                   .ColorSchemeFlagsIsNormal());
  EXPECT_FALSE(GetDocument()
                   .getElementById(AtomicString("dark"))
                   ->ComputedStyleRef()
                   .ColorSchemeFlagsIsNormal());
}

TEST_F(ComputedStyleTest, BottomRelativeToSafeAreaInset) {
  Document& document = GetDocument();
  document.body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id="f1" style="bottom: 5px"></div>
    <div id="f2" style="bottom: calc(5px + 5px)"></div>
    <div id="f3" style="bottom: env(safe-area-inset-top)"></div>
    <div id="f4" style="bottom: calc(env(safe-area-inset-top))"></div>
    <div id="f5" style="bottom: calc(env(safe-area-inset-bottom) * 2)"></div>
    <div id="f5" style="bottom: calc(env(safe-area-inset-bottom) + 2)"></div>
    <div id="f6" style="bottom: calc(-env(safe-area-inset-bottom))"></div>
    <div id="f7" style="bottom: calc(env( safe-area-inset-bottom ,3px )*11px+ 22px+ 33px)"></div>
    <div id="f8" style="bottom: calc(env( safe-area-inset-bottom, 2px)+ env(-foo) )"></div>
    <div id="f9" style="bottom: calc(env( safe-area-inset-bottom, 2px)+ var(-foo) )"></div>
    <div id="f10" style="--foo:env(safe-area-inset-bottom,2px); bottom: calc(var(--foo) - 2px)"></div>
    <div id="f11" style="--foo:1px; bottom: calc(var(--foo) - 1px + 4 * env(safe-area-inset-bottom))"></div>
    <div id="f12" style="--foo:3; bottom: calc(var(--foo) * env(safe-area-inset-bottom))"></div>

    <div id="t1" style="bottom: env(safe-area-inset-bottom)"></div>
    <div id="t2" style="bottom: env( safe-area-inset-bottom )"></div>
    <div id="t3" style="bottom: env(safe-area-inset-bottom,0px)"></div>
    <div id="t4" style="bottom:   env(  safe-area-inset-bottom , 2px )"></div>

    <div id="t5" style="bottom: calc(env(safe-area-inset-bottom))"></div>
    <div id="t6" style="bottom:  calc( env( safe-area-inset-bottom ) )"></div>
    <div id="t7" style="bottom: calc(env(safe-area-inset-bottom,2px))"></div>
    <div id="t8" style="bottom: calc( env( safe-area-inset-bottom, 2px ) )"></div>
    <div id="t9" style="bottom: calc(1px - env(safe-area-inset-bottom, 2px))"></div>
    <div id="t10" style="bottom: calc( env(safe-area-inset-bottom, 1px ) + 999px )"></div>
    <div id="t11" style="bottom: calc( env(safe-area-inset-bottom ,3px) + 999px)"></div>
    <div id="t12" style="bottom: calc(11px - 22em + env( safe-area-inset-bottom, 3px) + 35ch + 3cqw)"></div>
    <div id="t13" style="bottom: calc(env(safe-area-inset-bottom) + env(safe-area-max-inset-bottom))"></div>
    <div id="t14" style="bottom: calc(env(safe-area-inset-bottom, 2px) - env(safe-area-max-inset-bottom, 1px))"></div>

    <div id="t15" style="--foo:1px; bottom: calc(env(safe-area-inset-bottom, 2px) - var(--foo))"></div>
    <div id="t16" style="--foo: 1px;  bottom: calc(env(safe-area-inset-bottom,3px) - var( --foo ) - var(--foo))"></div>
    <div id="t17" style="--foo:1px; bottom: calc(env(safe-area-inset-bottom, 3px) + var(--foo) + 1px - 2em + 3cqw)"></div>
    <div id="t18" style="--foo:1px; bottom: calc(var(--foo) - 1px + 2em + env(safe-area-inset-bottom) + env(safe-area-max-inset-bottom))"></div>
    <div id="t19" style="--foo:1px; bottom: calc(env(safe-area-inset-bottom) + env(safe-area-max-inset-bottom) + var(--foo)  - 1px +  2cqw)"></div>

  )HTML");
  document.View()->UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(StyleForElement("f1").IsBottomRelativeToSafeAreaInset());
  EXPECT_FALSE(StyleForElement("f2").IsBottomRelativeToSafeAreaInset());
  EXPECT_FALSE(StyleForElement("f3").IsBottomRelativeToSafeAreaInset());
  EXPECT_FALSE(StyleForElement("f4").IsBottomRelativeToSafeAreaInset());
  EXPECT_FALSE(StyleForElement("f5").IsBottomRelativeToSafeAreaInset());
  EXPECT_FALSE(StyleForElement("f6").IsBottomRelativeToSafeAreaInset());
  EXPECT_FALSE(StyleForElement("f7").IsBottomRelativeToSafeAreaInset());
  EXPECT_FALSE(StyleForElement("f8").IsBottomRelativeToSafeAreaInset());
  EXPECT_FALSE(StyleForElement("f9").IsBottomRelativeToSafeAreaInset());
  EXPECT_FALSE(StyleForElement("f10").IsBottomRelativeToSafeAreaInset());
  EXPECT_FALSE(StyleForElement("f11").IsBottomRelativeToSafeAreaInset());
  EXPECT_FALSE(StyleForElement("f12").IsBottomRelativeToSafeAreaInset());

  EXPECT_TRUE(StyleForElement("t1").IsBottomRelativeToSafeAreaInset());
  EXPECT_TRUE(StyleForElement("t2").IsBottomRelativeToSafeAreaInset());
  EXPECT_TRUE(StyleForElement("t3").IsBottomRelativeToSafeAreaInset());
  EXPECT_TRUE(StyleForElement("t4").IsBottomRelativeToSafeAreaInset());
  EXPECT_TRUE(StyleForElement("t5").IsBottomRelativeToSafeAreaInset());
  EXPECT_TRUE(StyleForElement("t6").IsBottomRelativeToSafeAreaInset());
  EXPECT_TRUE(StyleForElement("t7").IsBottomRelativeToSafeAreaInset());
  EXPECT_TRUE(StyleForElement("t8").IsBottomRelativeToSafeAreaInset());
  EXPECT_TRUE(StyleForElement("t9").IsBottomRelativeToSafeAreaInset());
  EXPECT_TRUE(StyleForElement("t10").IsBottomRelativeToSafeAreaInset());
  EXPECT_TRUE(StyleForElement("t11").IsBottomRelativeToSafeAreaInset());
  EXPECT_TRUE(StyleForElement("t12").IsBottomRelativeToSafeAreaInset());
  EXPECT_TRUE(StyleForElement("t13").IsBottomRelativeToSafeAreaInset());
  EXPECT_TRUE(StyleForElement("t14").IsBottomRelativeToSafeAreaInset());
  EXPECT_TRUE(StyleForElement("t15").IsBottomRelativeToSafeAreaInset());
  EXPECT_TRUE(StyleForElement("t16").IsBottomRelativeToSafeAreaInset());
  EXPECT_TRUE(StyleForElement("t17").IsBottomRelativeToSafeAreaInset());
  EXPECT_TRUE(StyleForElement("t18").IsBottomRelativeToSafeAreaInset());
  EXPECT_TRUE(StyleForElement("t19").IsBottomRelativeToSafeAreaInset());
}

TEST_F(ComputedStyleTest, HasEnvSafeAreaInsetBottom) {
  Document& document = GetDocument();
  document.body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id="f1" style="bottom: 5px"></div>
    <div id="f2" style="bottom: calc(5px + 5px)"></div>
    <div id="f3" style="bottom: env(safe-area-inset-top)"></div>
    <div id="f4" style="bottom: calc(env(safe-area-inset-top))"></div>
    <div id="f5" style="padding: env(safe-area-inset-left)"></div>
    <div id="f6" style="padding-bottom: env(safe-area-inset-top)"></div>
    <div id="f7" style="margin-bottom: env(safe-area-inset-top)"></div>
    <div id="f8" style="height: calc(env(safe-area-inset-top) + 30px)"></div>

    <div id="t1" style="bottom: env(safe-area-inset-bottom)"></div>
    <div id="t2" style="bottom: calc(env(safe-area-inset-bottom))"></div>
    <div id="t3" style="padding: env(safe-area-inset-bottom)"></div>
    <div id="t4" style="padding-bottom: env(safe-area-inset-bottom)"></div>
    <div id="t5" style="margin-bottom: env(safe-area-inset-bottom)"></div>
    <div id="t6" style="height: calc(env(safe-area-inset-bottom) + 30px)"></div>
  )HTML");
  document.View()->UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(StyleForElement("f1").HasEnvSafeAreaInsetBottom());
  EXPECT_FALSE(StyleForElement("f2").HasEnvSafeAreaInsetBottom());
  EXPECT_FALSE(StyleForElement("f3").HasEnvSafeAreaInsetBottom());
  EXPECT_FALSE(StyleForElement("f4").HasEnvSafeAreaInsetBottom());
  EXPECT_FALSE(StyleForElement("f5").HasEnvSafeAreaInsetBottom());
  EXPECT_FALSE(StyleForElement("f6").HasEnvSafeAreaInsetBottom());
  EXPECT_FALSE(StyleForElement("f7").HasEnvSafeAreaInsetBottom());
  EXPECT_FALSE(StyleForElement("f8").HasEnvSafeAreaInsetBottom());

  EXPECT_TRUE(StyleForElement("t1").HasEnvSafeAreaInsetBottom());
  EXPECT_TRUE(StyleForElement("t2").HasEnvSafeAreaInsetBottom());
  EXPECT_TRUE(StyleForElement("t3").HasEnvSafeAreaInsetBottom());
  EXPECT_TRUE(StyleForElement("t4").HasEnvSafeAreaInsetBottom());
  EXPECT_TRUE(StyleForElement("t5").HasEnvSafeAreaInsetBottom());
  EXPECT_TRUE(StyleForElement("t6").HasEnvSafeAreaInsetBottom());
}

TEST_F(ComputedStyleTest, CursorInheritance) {
  Document& document = GetDocument();
  document.body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #parent {
        cursor: pointer;
      }
      #child-no-inherit {
        cursor: pointer;
      }
      #outer {
      cursor: initial;
    }
    </style>
    <div id="parent">
      <div id="child-no-inherit"></div>
      <div id="child-inherit"></div>
    </div>
    <div id="outer"></div>
  )HTML");
  document.View()->UpdateAllLifecyclePhasesForTest();

  const auto& parent = StyleForElement("parent");
  EXPECT_EQ(parent.Cursor(), ECursor::kPointer);
  EXPECT_FALSE(parent.CursorIsInherited());

  const auto& child_no_inherit = StyleForElement("child-no-inherit");
  EXPECT_EQ(child_no_inherit.Cursor(), ECursor::kPointer);
  EXPECT_FALSE(child_no_inherit.CursorIsInherited());

  const auto& child_inherit = StyleForElement("child-inherit");
  EXPECT_EQ(child_inherit.Cursor(), ECursor::kPointer);
  EXPECT_TRUE(child_inherit.CursorIsInherited());

  const auto& outer = StyleForElement("outer");
  EXPECT_EQ(outer.Cursor(), ECursor::kAuto);
  EXPECT_FALSE(outer.CursorIsInherited());
}

TEST_F(ComputedStyleTest, HasGapRule) {
  Document& document = GetDocument();
  document.body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      #multi-col {
        columns: 4;
        column-rule-style: solid;
        row-rule-style: solid;
      }
      #grid {
        display: grid;
        grid-template: repeat(3, 1fr) / repeat(2, 1fr);
        column-rule-style: solid;
        row-rule-style: solid;
      }
      #flex {
        display: flex;
        column-rule-style: solid;
        row-rule-style: solid;
      }
      #grid-lanes {
        display: grid-lanes;
        column-rule-style: solid;
        row-rule-style: solid;
      }
      #no-rule {
        column-rule-style: solid;
        row-rule-style: solid;
      }
    </style>
    <div id="multi-col"></div>
    <div id="grid"></div>
    <div id="flex"></div>
    <div id="grid-lanes"></div>
    <div id="no-rule"></div>
  )HTML");
  document.View()->UpdateAllLifecyclePhasesForTest();

  const auto& multi_col = StyleForElement("multi-col");
  EXPECT_TRUE(multi_col.HasColumnRule());
  EXPECT_TRUE(multi_col.HasRowRule());

  const auto& grid = StyleForElement("grid");
  EXPECT_TRUE(grid.HasColumnRule());
  EXPECT_TRUE(grid.HasRowRule());

  const auto& flex = StyleForElement("flex");
  EXPECT_TRUE(flex.HasColumnRule());
  EXPECT_TRUE(flex.HasRowRule());

  const auto& grid_lanes = StyleForElement("grid-lanes");
  EXPECT_TRUE(grid_lanes.HasColumnRule());
  EXPECT_TRUE(grid_lanes.HasRowRule());

  const auto& no_rule = StyleForElement("no-rule");
  EXPECT_FALSE(no_rule.HasColumnRule());
  EXPECT_FALSE(no_rule.HasRowRule());
}

TEST_F(ComputedStyleTest, SingleAxisScrollContainers) {
  ScopedSingleAxisScrollContainersForTest enabled(true);
  EXPECT_FALSE(ComputedStyle::IsOverflowValueScrollable(EOverflow::kVisible));
  EXPECT_FALSE(ComputedStyle::IsOverflowValueScrollable(EOverflow::kClip));
  EXPECT_TRUE(ComputedStyle::IsOverflowValueScrollable(EOverflow::kScroll));

  // Horizontal writing mode.
  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  builder.SetOverflowX(EOverflow::kClip);
  builder.SetOverflowY(EOverflow::kScroll);
  const auto* horizontal = builder.TakeStyle();

  EXPECT_TRUE(horizontal->IsScrollContainer());
  EXPECT_FALSE(horizontal->IsOverflowValueScrollableInline());
  EXPECT_TRUE(horizontal->IsOverflowValueScrollableBlock());

  // Vertical writing mode.
  builder = CreateComputedStyleBuilder();
  builder.SetWritingMode(WritingMode::kVerticalRl);
  builder.SetOverflowX(EOverflow::kClip);
  builder.SetOverflowY(EOverflow::kScroll);
  const auto* vertical = builder.TakeStyle();

  EXPECT_TRUE(vertical->IsOverflowValueScrollableInline());
  EXPECT_FALSE(vertical->IsOverflowValueScrollableBlock());
}

TEST_F(ComputedStyleTest, SingleAxisIsOverflowVisibleOrClip) {
  ScopedSingleAxisScrollContainersForTest enabled_scoped(true);

  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  builder.SetOverflowX(EOverflow::kVisible);
  builder.SetOverflowY(EOverflow::kVisible);
  EXPECT_TRUE(builder.TakeStyle()->IsOverflowVisibleOrClip());

  builder = CreateComputedStyleBuilder();
  builder.SetOverflowX(EOverflow::kClip);
  builder.SetOverflowY(EOverflow::kClip);
  EXPECT_TRUE(builder.TakeStyle()->IsOverflowVisibleOrClip());

  builder = CreateComputedStyleBuilder();
  builder.SetOverflowX(EOverflow::kVisible);
  builder.SetOverflowY(EOverflow::kClip);
  EXPECT_TRUE(builder.TakeStyle()->IsOverflowVisibleOrClip());

  builder = CreateComputedStyleBuilder();
  builder.SetOverflowX(EOverflow::kVisible);
  builder.SetOverflowY(EOverflow::kScroll);
  EXPECT_FALSE(builder.TakeStyle()->IsOverflowVisibleOrClip());

  builder = CreateComputedStyleBuilder();
  builder.SetOverflowX(EOverflow::kScroll);
  builder.SetOverflowY(EOverflow::kVisible);
  EXPECT_FALSE(builder.TakeStyle()->IsOverflowVisibleOrClip());

  builder = CreateComputedStyleBuilder();
  builder.SetOverflowX(EOverflow::kScroll);
  builder.SetOverflowY(EOverflow::kScroll);
  EXPECT_FALSE(builder.TakeStyle()->IsOverflowVisibleOrClip());
}

// TODO(crbug.com/40127672): Remove this test with the
// CSSTextTransformGeorgianUppercase kill switch once rollback is no longer
// needed.
TEST_F(ComputedStyleTest, ApplyTextTransformGeorgianUppercaseFeature) {
  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  builder.SetTextTransform(ETextTransform::kUppercase);
  const ComputedStyle* style = builder.TakeStyle();

  for (bool enabled : {false, true}) {
    SCOPED_TRACE(enabled);
    ScopedCSSTextTransformGeorgianUppercaseForTest scoped_feature(enabled);
    // Rollback also lowercases Mtavruli capitals already present in the input.
    EXPECT_EQ(String(enabled ? u"\u1C90\u1CBD" : u"\u10D0\u10FD"),
              style->ApplyTextTransform(String(u"\u10D0\u1CBD")));
  }
}

TEST_F(ComputedStyleTest, ApplyTextTransformUpdateOffsetMap) {
  using Entry = TextOffsetMap::Entry;

  // When we chain together multiple 'text-transform' keywords, each might
  // independently change the length of the resulting text.
  // For example, in 'text-transform: uppercase full-size-kana':
  // - 'uppercase' turns "a" into "A" keeping the length 1, but the German "ß"
  //   (length 1) becomes "SS" (length 2).
  // - 'full-size-kana' turns U+3041 (Hiragana small a, length 1) into U+3042
  //   (Hiragana a, length 1), however U+1B132 (Hiragana small ko, length 2)
  //   becomes U+3053 (Hiragana ko, length 1).
  // The offset map must correctly track these combined length changes.

  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  builder.SetTextTransform(ETextTransform::kUppercase |
                           ETextTransform::kFullSizeKana);
  const ComputedStyle* style = builder.TakeStyle();

  // Neither keyword changes the length.
  {
    TextOffsetMap offset_map;
    String result =
        style->ApplyTextTransform(String(u"a\u3041"), ' ', &offset_map);
    EXPECT_EQ(String(u"A\u3042"), result);
    EXPECT_TRUE(offset_map.IsEmpty());
  }

  // Only 'uppercase' changes the length.
  {
    TextOffsetMap offset_map;
    String result =
        style->ApplyTextTransform(String(u"\u00DF\u3041"), ' ', &offset_map);
    EXPECT_EQ(String(u"SS\u3042"), result);
    EXPECT_EQ(offset_map.Entries(), Vector<Entry>({{1, 2}}));
  }

  // Only 'full-size-kana' changes the length.
  {
    TextOffsetMap offset_map;
    String result =
        style->ApplyTextTransform(String(u"a\xD82C\xDD32"), ' ', &offset_map);
    EXPECT_EQ(String(u"A\u3053"), result);
    EXPECT_EQ(offset_map.Entries(), Vector<Entry>({{3, 2}}));
  }

  // Both keywords change the length.
  {
    TextOffsetMap offset_map;
    String result = style->ApplyTextTransform(String(u"\u00DF\xD82C\xDD32"),
                                              ' ', &offset_map);
    EXPECT_EQ(String(u"SS\u3053"), result);
    EXPECT_EQ(offset_map.Entries(), Vector<Entry>({{1, 2}, {3, 3}}));
  }
}

TEST_F(ComputedStyleTest, ResolvedCaretTextColorAuto) {
  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  builder.SetCaretColor(StyleCaretColor(
      StyleAutoColor(StyleColor(Color::kBlack)), StyleAutoColor::AutoColor()));
  const ComputedStyle* style = builder.TakeStyle();

  EXPECT_FALSE(style->ResolvedCaretTextColor().has_value());
}

TEST_F(ComputedStyleTest, ResolvedCaretTextColorNonAuto) {
  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  const Color red = Color::FromRGB(255, 0, 0);
  builder.SetCaretColor(
      StyleCaretColor(StyleAutoColor(StyleColor(Color::kBlack)),
                      StyleAutoColor(StyleColor(red))));
  const ComputedStyle* style = builder.TakeStyle();

  std::optional<Color> resolved = style->ResolvedCaretTextColor();
  ASSERT_TRUE(resolved.has_value());
  EXPECT_EQ(*resolved, red);
}

TEST_F(ComputedStyleTest, ResolvedCaretTextColorCurrentcolor) {
  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  // The element's `color` is green; the caret-color second value is
  // currentcolor — ResolvedCaretTextColor() must resolve to green.
  const Color green = Color::FromRGB(0, 128, 0);
  builder.SetColor(StyleColor(green));
  builder.SetCaretColor(
      StyleCaretColor(StyleAutoColor(StyleColor(Color::kBlack)),
                      StyleAutoColor(StyleColor::CurrentColor())));
  const ComputedStyle* style = builder.TakeStyle();

  std::optional<Color> resolved = style->ResolvedCaretTextColor();
  ASSERT_TRUE(resolved.has_value());
  EXPECT_EQ(*resolved, green);
}

TEST_F(ComputedStyleTest, MaxContentSizingInheritance) {
  Document& document = GetDocument();
  document.body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id="parent" style="max-content-sizing: shrink-to-fit;">
      <div id="child1">
        <div id="grandchild1"></div>
      </div>
      <div id="child2" style="max-content-sizing: auto;">
        <div id="grandchild2"></div>
      </div>
    </div>
  )HTML");
  document.View()->UpdateAllLifecyclePhasesForTest();

  auto* parent = GetElementById("parent")->GetComputedStyle();
  auto* child1 = GetElementById("child1")->GetComputedStyle();
  auto* grandchild1 = GetElementById("grandchild1")->GetComputedStyle();
  auto* child2 = GetElementById("child2")->GetComputedStyle();
  auto* grandchild2 = GetElementById("grandchild2")->GetComputedStyle();
  ASSERT_TRUE(parent);
  ASSERT_TRUE(child1);
  ASSERT_TRUE(grandchild1);
  ASSERT_TRUE(child2);
  ASSERT_TRUE(grandchild2);

  EXPECT_EQ(parent->MaxContentSizing(), EMaxContentSizing::kShrinkToFit);
  EXPECT_TRUE(parent->IsInShrinkToFitSubtree());

  EXPECT_EQ(child1->MaxContentSizing(), EMaxContentSizing::kAuto);
  EXPECT_TRUE(child1->IsInShrinkToFitSubtree());

  EXPECT_EQ(grandchild1->MaxContentSizing(), EMaxContentSizing::kAuto);
  EXPECT_TRUE(grandchild1->IsInShrinkToFitSubtree());

  EXPECT_EQ(child2->MaxContentSizing(), EMaxContentSizing::kAuto);
  EXPECT_FALSE(child2->IsInShrinkToFitSubtree());

  EXPECT_EQ(grandchild2->MaxContentSizing(), EMaxContentSizing::kAuto);
  EXPECT_FALSE(grandchild2->IsInShrinkToFitSubtree());
}

TEST_F(ComputedStyleTest, OutlineVisuallyEqualIndependentOfVisitedState) {
  const Color unvisited_color = Color::FromRGB(255, 0, 0);
  const Color visited_color = Color::FromRGB(0, 0, 255);

  auto make_style = [&](EInsideLink inside_link, const StyleColor& outline) {
    ComputedStyleBuilder builder = CreateComputedStyleBuilder();
    builder.SetInsideLink(inside_link);
    builder.SetColor(StyleColor(unvisited_color));
    builder.SetInternalVisitedColor(StyleColor(visited_color));
    builder.SetOutlineStyle(EBorderStyle::kSolid);
    builder.SetOutlineWidth(2);
    builder.SetOutlineColor(outline);
    builder.SetInternalVisitedOutlineColor(StyleColor(visited_color));
    return builder.TakeStyle();
  };

  // Toggling unvisited outline-color between currentcolor and visited_color
  // must produce identical OutlineVisuallyEqual() and StyleDifference for
  // visited and unvisited links.
  const ComputedStyle* unvisited_current = make_style(
      EInsideLink::kInsideUnvisitedLink, StyleColor::CurrentColor());
  const ComputedStyle* unvisited_explicit = make_style(
      EInsideLink::kInsideUnvisitedLink, StyleColor(visited_color));
  const ComputedStyle* visited_current =
      make_style(EInsideLink::kInsideVisitedLink, StyleColor::CurrentColor());
  const ComputedStyle* visited_explicit =
      make_style(EInsideLink::kInsideVisitedLink, StyleColor(visited_color));

  EXPECT_FALSE(unvisited_current->OutlineVisuallyEqual(*unvisited_explicit));
  EXPECT_FALSE(visited_current->OutlineVisuallyEqual(*visited_explicit));

  StyleDifference unvisited_diff = unvisited_current->VisualInvalidationDiff(
      GetDocument(), *unvisited_explicit);
  StyleDifference visited_diff =
      visited_current->VisualInvalidationDiff(GetDocument(), *visited_explicit);
  EXPECT_TRUE(unvisited_diff.NeedsNormalPaintInvalidation());
  EXPECT_TRUE(visited_diff.NeedsNormalPaintInvalidation());
  EXPECT_EQ(unvisited_diff.needs_recompute_visual_overflow,
            visited_diff.needs_recompute_visual_overflow);
  EXPECT_TRUE(visited_diff.needs_recompute_visual_overflow);
}

TEST_F(ComputedStyleTest, BorderVisuallyEqualIndependentOfVisitedState) {
  const Color unvisited_color = Color::FromRGB(255, 0, 0);
  const Color visited_color = Color::FromRGB(0, 0, 255);

  auto make_style = [&](EInsideLink inside_link, const StyleColor& border) {
    ComputedStyleBuilder builder = CreateComputedStyleBuilder();
    builder.SetInsideLink(inside_link);
    builder.SetColor(StyleColor(unvisited_color));
    builder.SetInternalVisitedColor(StyleColor(visited_color));
    builder.SetBorderTopStyle(EBorderStyle::kSolid);
    builder.SetBorderTopWidth(2);
    builder.SetBorderTopColor(border);
    builder.SetInternalVisitedBorderTopColor(StyleColor(visited_color));
    return builder.TakeStyle();
  };

  // Toggling unvisited border-top-color between currentcolor and visited_color
  // must produce identical BorderVisuallyEqual() and paint invalidation for
  // visited and unvisited links.
  const ComputedStyle* unvisited_current = make_style(
      EInsideLink::kInsideUnvisitedLink, StyleColor::CurrentColor());
  const ComputedStyle* unvisited_explicit = make_style(
      EInsideLink::kInsideUnvisitedLink, StyleColor(visited_color));
  const ComputedStyle* visited_current =
      make_style(EInsideLink::kInsideVisitedLink, StyleColor::CurrentColor());
  const ComputedStyle* visited_explicit =
      make_style(EInsideLink::kInsideVisitedLink, StyleColor(visited_color));

  EXPECT_FALSE(unvisited_current->BorderVisuallyEqual(*unvisited_explicit));
  EXPECT_FALSE(visited_current->BorderVisuallyEqual(*visited_explicit));

  StyleDifference unvisited_diff = unvisited_current->VisualInvalidationDiff(
      GetDocument(), *unvisited_explicit);
  StyleDifference visited_diff =
      visited_current->VisualInvalidationDiff(GetDocument(), *visited_explicit);
  EXPECT_TRUE(unvisited_diff.NeedsNormalPaintInvalidation());
  EXPECT_TRUE(visited_diff.NeedsNormalPaintInvalidation());
}

TEST_F(ComputedStyleTest, BorderShapeRelevantSideFailoverRecomputesVisualOverflow) {
  ScopedCSSBorderShapeForTest scoped_border_shape(true);
  Document& document = GetDocument();
  document.body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id="occluder" style="
      position: absolute;
      left: 10px;
      top: 100px;
      width: 10px;
      height: 10px;
      border-shape: circle(5px at 50% 50%);
      border-top: 0px hidden transparent;
      border-left: 500px solid red;
      box-sizing: border-box;
    "></div>
  )HTML");
  document.View()->UpdateAllLifecyclePhasesForTest();

  Element* occluder = GetElementById("occluder");
  ASSERT_TRUE(occluder);
  const auto* box = To<LayoutBox>(occluder->GetLayoutObject());
  ASSERT_TRUE(box);

  const ComputedStyle* old_style = occluder->GetComputedStyle();
  ASSERT_TRUE(old_style);
  EXPECT_TRUE(old_style->HasBorderShape());
  const PhysicalRect initial_overflow = box->VisualOverflowRect();
  EXPECT_EQ(initial_overflow.Width(), LayoutUnit(500));
  EXPECT_LT(initial_overflow.Height(), LayoutUnit(100));

  // Changing border-top-style from hidden to none leaves all four used border
  // widths unchanged, so layout is not dirtied, but border-shape's relevant
  // side fails over to border-left (500px). Visual overflow must be recomputed.
  occluder->SetInlineStyleProperty(CSSPropertyID::kBorderTopStyle,
                                   CSSValueID::kNone);
  document.View()->UpdateAllLifecyclePhasesForTest();

  const ComputedStyle* new_style = occluder->GetComputedStyle();
  ASSERT_TRUE(new_style);
  StyleDifference diff =
      old_style->VisualInvalidationDiff(document, *new_style);
  EXPECT_TRUE(diff.needs_recompute_visual_overflow);

  const PhysicalRect updated_overflow = box->VisualOverflowRect();
  EXPECT_GE(updated_overflow.Width(), initial_overflow.Width());
  EXPECT_GT(updated_overflow.Height(), LayoutUnit(400));
}

TEST_F(ComputedStyleTest, ComputedLineHeightAsFixedCachedOnly) {
  Document& document = GetDocument();
  document.body()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <div id="normal" style="font-family: serif; font-size: 10px"></div>
    <div id="explicit"
         style="font-family: monospace; font-size: 10px; line-height: 150%">
    </div>
  )HTML");
  document.View()->UpdateAllLifecyclePhasesForTest();

  const ComputedStyle& normal_style = StyleForElement("normal");
  EXPECT_EQ(normal_style.GetFont()->PrimaryFont(FontDataLookup::kCachedOnly),
            nullptr);
  EXPECT_EQ(normal_style.ComputedLineHeightAsFixedIfFontCached(), std::nullopt);
  EXPECT_EQ(normal_style.GetFont()->PrimaryFont(FontDataLookup::kCachedOnly),
            nullptr);

  const LayoutUnit loaded_line_height =
      normal_style.ComputedLineHeightAsFixed();
  EXPECT_NE(normal_style.GetFont()->PrimaryFont(FontDataLookup::kCachedOnly),
            nullptr);
  EXPECT_EQ(normal_style.ComputedLineHeightAsFixedIfFontCached(),
            loaded_line_height);

  const ComputedStyle& explicit_style = StyleForElement("explicit");
  EXPECT_EQ(explicit_style.GetFont()->PrimaryFont(FontDataLookup::kCachedOnly),
            nullptr);
  EXPECT_EQ(explicit_style.ComputedLineHeightAsFixedIfFontCached(),
            LayoutUnit(15));
  EXPECT_EQ(explicit_style.GetFont()->PrimaryFont(FontDataLookup::kCachedOnly),
            nullptr);
}

}  // namespace blink
