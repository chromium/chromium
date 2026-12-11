// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/csspaint/nativepaint/background_color_paint_definition.h"

#include "base/memory/scoped_refptr.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/platform/scheduler/test/renderer_scheduler_test_support.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_optional_effect_timing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_cssnumericvalue_double.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_cssnumericvalue_string_unrestricteddouble.h"
#include "third_party/blink/renderer/core/animation/compositor_animation_color_curve.h"
#include "third_party/blink/renderer/core/animation/document_timeline.h"
#include "third_party/blink/renderer/core/animation/element_animations.h"
#include "third_party/blink/renderer/core/animation/inert_effect.h"
#include "third_party/blink/renderer/core/animation/keyframe_effect.h"
#include "third_party/blink/renderer/core/animation/keyframe_effect_model.h"
#include "third_party/blink/renderer/core/animation/pending_animations.h"
#include "third_party/blink/renderer/core/animation/string_keyframe.h"
#include "third_party/blink/renderer/core/animation/timing.h"
#include "third_party/blink/renderer/core/css/background_color_paint_image_generator.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver.h"
#include "third_party/blink/renderer/core/dom/dom_token_list.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/execution_context/agent.h"
#include "third_party/blink/renderer/core/execution_context/security_context.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/testing/color_scheme_helper.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_forbidden_scope.h"
#include "third_party/blink/renderer/platform/graphics/bitmap_image.h"
#include "third_party/blink/renderer/platform/graphics/color.h"
#include "third_party/blink/renderer/platform/graphics/platform_paint_worklet_layer_painter.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"

namespace blink {

#define EXPECT_COLORS_EQ(c1, c2)           \
  EXPECT_FLOAT_EQ(c1.Red(), c2.Red());     \
  EXPECT_FLOAT_EQ(c1.Green(), c2.Green()); \
  EXPECT_FLOAT_EQ(c1.Blue(), c2.Blue());   \
  EXPECT_FLOAT_EQ(c1.Alpha(), c2.Alpha())

// TODO(kevers): Deprecate in favor of a setting to enable generators for
// testing. Currently, the generator requires a compositor thread.
class FakeBackgroundColorPaintImageGenerator
    : public BackgroundColorPaintImageGenerator {
 public:
  FakeBackgroundColorPaintImageGenerator() = default;

  scoped_refptr<Image> Paint(const gfx::SizeF& container_size,
                             const Node* node) override {
    LayoutObject* layout_object = node->GetLayoutObject();
    layout_object->GetMutableForPainting().FirstFragment().EnsureId();
    ElementAnimations* element_animations =
        To<Element>(node)->GetElementAnimations();
    DeferredCompositingData* deferred_compositing_data =
        element_animations->GetBackgroundColorDeferredCompositingData();
    if (!deferred_compositing_data ||
        !deferred_compositing_data->GetAnimationCurve()) {
      return nullptr;
    }
    return BitmapImage::CreateForTesting();
  }

  Animation* GetAnimationIfCompositable(const Element* element) override {
    return BackgroundColorPaintDefinition::GetAnimationIfCompositable(element);
  }

  void Shutdown() override {}
};

class BackgroundColorPaintDefinitionTest : public RenderingTest {
 public:
  BackgroundColorPaintDefinitionTest() = default;
  ~BackgroundColorPaintDefinitionTest() override = default;

  void SetUp() override {
    EnableCompositing();
    RenderingTest::SetUp();
    FakeBackgroundColorPaintImageGenerator* generator =
        MakeGarbageCollected<FakeBackgroundColorPaintImageGenerator>();
    GetDocument().GetFrame()->SetBackgroundColorPaintImageGeneratorForTesting(
        generator);
  }

  Color SampleForTest(const Vector<Color>& animated_colors,
                      const Vector<double>& offsets,
                      const Color& main_thread_value,
                      const CompositorPaintWorkletJob::AnimatedPropertyValues&
                          property_values) {
    BackgroundColorPaintDefinition* definition =
        MakeGarbageCollected<BackgroundColorPaintDefinition>(
            BackgroundColorPaintDefinition::KeyForTest());
    return definition->SampleForTest(animated_colors, offsets,
                                     main_thread_value, property_values);
  }

  Animation* GetAnimation(Element* element) {
    ElementAnimations* element_animations = element->GetElementAnimations();
    for (auto& entry : element_animations->Animations()) {
      if (entry.key->CalculateAnimationPlayState() ==
          V8AnimationPlayState::Enum::kIdle) {
        continue;
      }
      return entry.key;
    }
    return nullptr;
  }

  scoped_refptr<CompositorAnimationColorCurve> ColorCurve(
      Animation* animation) {
    Element* element = To<KeyframeEffect>(animation->effect())->EffectTarget();
    ElementAnimations* element_animations = element->GetElementAnimations();
    DeferredCompositingData* deferred_compositing_data =
        element_animations->GetBackgroundColorDeferredCompositingData();
    scoped_refptr<CompositorAnimationCurve> curve =
        deferred_compositing_data->GetAnimationCurve();
    if (!curve) {
      return nullptr;
    }
    return base::WrapRefCounted(
        static_cast<CompositorAnimationColorCurve*>(curve.get()));
  }

  Color CurrentColor(Element* element) {
    const ComputedStyle* style = element->GetComputedStyle();
    return style->VisitedDependentColor(GetCSSPropertyColor());
  }

 private:
  Persistent<FakeBackgroundColorPaintImageGenerator> paint_image_generator_;
};

// Test the case where there is a background-color animation with two simple
// keyframes that will not fall back to main.
TEST_F(BackgroundColorPaintDefinitionTest, SimpleBGColorAnimationNotFallback) {
  SetBodyInnerHTML(R"HTML(
    <div id ="target" style="width: 100px; height: 100px">
    </div>
  )HTML");

  Timing timing;
  timing.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(30);

  CSSPropertyID property_id = CSSPropertyID::kBackgroundColor;
  Persistent<StringKeyframe> start_keyframe =
      MakeGarbageCollected<StringKeyframe>();
  start_keyframe->SetCSSPropertyValue(
      property_id, "red", SecureContextMode::kInsecureContext, nullptr);
  Persistent<StringKeyframe> end_keyframe =
      MakeGarbageCollected<StringKeyframe>();
  end_keyframe->SetCSSPropertyValue(
      property_id, "green", SecureContextMode::kInsecureContext, nullptr);

  StringKeyframeVector keyframes;
  keyframes.push_back(start_keyframe);
  keyframes.push_back(end_keyframe);

  auto* model = MakeGarbageCollected<StringKeyframeEffectModel>(keyframes);
  model->SetComposite(EffectModel::kCompositeReplace);

  Element* element = GetElementById("target");
  NonThrowableExceptionState exception_state;
  DocumentTimeline* timeline =
      MakeGarbageCollected<DocumentTimeline>(&GetDocument());
  Animation* animation = Animation::Create(
      MakeGarbageCollected<KeyframeEffect>(element, model, timing), timeline,
      exception_state);
  UpdateAllLifecyclePhasesForTest();
  animation->play();

  EXPECT_TRUE(element->GetElementAnimations());
  EXPECT_EQ(element->GetElementAnimations()->Animations().size(), 1u);
  EXPECT_EQ(element->GetElementAnimations()->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNeedsRepaint);

  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(element->GetElementAnimations()->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kComposited);
}

TEST_F(BackgroundColorPaintDefinitionTest, FallbackWithPixelMovingFilter) {
  SetBodyInnerHTML(R"HTML(
    <div id="grandparent">
      <div id="parent">
        <div id ="target" style="width: 100px; height: 100px">
        </div>
      </div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(GetPage().DoesComposite());

  Timing timing;
  timing.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(30);

  CSSPropertyID property_id = CSSPropertyID::kBackgroundColor;
  Persistent<StringKeyframe> start_keyframe =
      MakeGarbageCollected<StringKeyframe>();
  start_keyframe->SetCSSPropertyValue(
      property_id, "red", SecureContextMode::kInsecureContext, nullptr);
  Persistent<StringKeyframe> end_keyframe =
      MakeGarbageCollected<StringKeyframe>();
  end_keyframe->SetCSSPropertyValue(
      property_id, "green", SecureContextMode::kInsecureContext, nullptr);

  StringKeyframeVector keyframes;
  keyframes.push_back(start_keyframe);
  keyframes.push_back(end_keyframe);

  auto* model = MakeGarbageCollected<StringKeyframeEffectModel>(keyframes);
  model->SetComposite(EffectModel::kCompositeReplace);

  Element* element = GetElementById("target");
  NonThrowableExceptionState exception_state;
  DocumentTimeline* timeline =
      MakeGarbageCollected<DocumentTimeline>(&GetDocument());
  Animation* animation = Animation::Create(
      MakeGarbageCollected<KeyframeEffect>(element, model, timing), timeline,
      exception_state);
  UpdateAllLifecyclePhasesForTest();
  animation->play();

  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_EQ(BackgroundColorPaintDefinition::GetAnimationIfCompositable(element),
            animation);

  element->SetNeedsAnimationStyleRecalc();
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_TRUE(element->ComputedStyleRef().HasCurrentBackgroundColorAnimation());
  ElementAnimations* element_animations = element->GetElementAnimations();
  EXPECT_TRUE(element_animations);
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNeedsRepaint);

  // Run paint.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kComposited);

  Element* parent = GetElementById("parent");
  CSSStyleDeclaration* inline_style = parent->style();

  // The contrast filter is compatible with compositing the background color
  // as it does not affect the damage rect.
  inline_style->setProperty(
      parent->GetExecutionContext(),
      CSSPropertyName(CSSPropertyID::kFilter).ToAtomicString(),
      "contrast(200%)", "", ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(BackgroundColorPaintDefinition::GetAnimationIfCompositable(element),
            animation);
  element_animations = element->GetElementAnimations();
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kComposited);

  // The blur filter is incompatible with compositing the background color since
  // the damage rect must expand to accommodate the filter.
  inline_style->setProperty(
      parent->GetExecutionContext(),
      CSSPropertyName(CSSPropertyID::kFilter).ToAtomicString(), "blur(5px)", "",
      ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(BackgroundColorPaintDefinition::GetAnimationIfCompositable(element),
            nullptr);
  element_animations = element->GetElementAnimations();
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNotComposited);
  EXPECT_FALSE(animation->HasActiveAnimationsOnCompositor());

  // Reset.
  inline_style->setProperty(
      parent->GetExecutionContext(),
      CSSPropertyName(CSSPropertyID::kFilter).ToAtomicString(), "none", "",
      ASSERT_NO_EXCEPTION);
  animation->cancel();
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNoAnimation);
  animation->play();
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNeedsRepaint);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(BackgroundColorPaintDefinition::GetAnimationIfCompositable(element),
            animation);
  element_animations = element->GetElementAnimations();
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kComposited);
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());

  // Add blur to grandparent.
  Element* grandparent = GetElementById("grandparent");
  inline_style = grandparent->style();
  inline_style->setProperty(
      parent->GetExecutionContext(),
      CSSPropertyName(CSSPropertyID::kFilter).ToAtomicString(), "blur(5px)", "",
      ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(BackgroundColorPaintDefinition::GetAnimationIfCompositable(element),
            nullptr);
  element_animations = element->GetElementAnimations();
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNotComposited);
  EXPECT_FALSE(animation->HasActiveAnimationsOnCompositor());
}

// Test the case when there is no animation attached to the element.
TEST_F(BackgroundColorPaintDefinitionTest, FallbackToMainNoAnimation) {
  SetBodyInnerHTML(R"HTML(
    <div id ="target" style="width: 100px; height: 100px">
    </div>
  )HTML");
  Element* element = GetElementById("target");
  EXPECT_FALSE(element->GetElementAnimations());
}

// Test the case where the composite mode is not replace.
TEST_F(BackgroundColorPaintDefinitionTest, FallbackToMainCompositeAccumulate) {
  SetBodyInnerHTML(R"HTML(
    <div id ="target" style="width: 100px; height: 100px">
    </div>
  )HTML");

  Timing timing;
  timing.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(30);

  CSSPropertyID property_id = CSSPropertyID::kBackgroundColor;
  Persistent<StringKeyframe> start_keyframe =
      MakeGarbageCollected<StringKeyframe>();
  start_keyframe->SetCSSPropertyValue(
      property_id, "red", SecureContextMode::kInsecureContext, nullptr);
  Persistent<StringKeyframe> end_keyframe =
      MakeGarbageCollected<StringKeyframe>();
  end_keyframe->SetCSSPropertyValue(
      property_id, "green", SecureContextMode::kInsecureContext, nullptr);

  StringKeyframeVector keyframes;
  keyframes.push_back(start_keyframe);
  keyframes.push_back(end_keyframe);

  auto* model = MakeGarbageCollected<StringKeyframeEffectModel>(keyframes);
  model->SetComposite(EffectModel::kCompositeAccumulate);

  Element* element = GetElementById("target");
  NonThrowableExceptionState exception_state;
  DocumentTimeline* timeline =
      MakeGarbageCollected<DocumentTimeline>(&GetDocument());
  Animation* animation = Animation::Create(
      MakeGarbageCollected<KeyframeEffect>(element, model, timing), timeline,
      exception_state);
  UpdateAllLifecyclePhasesForTest();
  animation->play();

  EXPECT_TRUE(element->GetElementAnimations());
  EXPECT_EQ(element->GetElementAnimations()->Animations().size(), 1u);
  EXPECT_EQ(element->GetElementAnimations()->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNeedsRepaint);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(element->GetElementAnimations()->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNotComposited);
}

TEST_F(BackgroundColorPaintDefinitionTest, MultipleAnimationsFallback) {
  SetBodyInnerHTML(R"HTML(
    <div id ="target" style="width: 100px; height: 100px">
    </div>
  )HTML");

  Timing timing;
  timing.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(30);

  CSSPropertyID property_id = CSSPropertyID::kBackgroundColor;
  Persistent<StringKeyframe> start_keyframe =
      MakeGarbageCollected<StringKeyframe>();
  start_keyframe->SetCSSPropertyValue(
      property_id, "red", SecureContextMode::kInsecureContext, nullptr);
  Persistent<StringKeyframe> end_keyframe =
      MakeGarbageCollected<StringKeyframe>();
  end_keyframe->SetCSSPropertyValue(
      property_id, "green", SecureContextMode::kInsecureContext, nullptr);

  StringKeyframeVector keyframes;
  keyframes.push_back(start_keyframe);
  keyframes.push_back(end_keyframe);
  auto* model1 = MakeGarbageCollected<StringKeyframeEffectModel>(keyframes);

  Element* element = GetElementById("target");
  NonThrowableExceptionState exception_state;
  DocumentTimeline* timeline =
      MakeGarbageCollected<DocumentTimeline>(&GetDocument());
  Animation* animation1 = Animation::Create(
      MakeGarbageCollected<KeyframeEffect>(element, model1, timing), timeline,
      exception_state);

  start_keyframe->SetCSSPropertyValue(
      property_id, "blue", SecureContextMode::kInsecureContext, nullptr);
  end_keyframe->SetCSSPropertyValue(
      property_id, "yellow", SecureContextMode::kInsecureContext, nullptr);
  keyframes.clear();
  keyframes.push_back(start_keyframe);
  keyframes.push_back(end_keyframe);
  auto* model2 = MakeGarbageCollected<StringKeyframeEffectModel>(keyframes);
  Animation* animation2 = Animation::Create(
      MakeGarbageCollected<KeyframeEffect>(element, model2, timing), timeline,
      exception_state);
  UpdateAllLifecyclePhasesForTest();
  animation1->play();
  animation2->play();

  // Two active background-color animations, fall back to main.
  EXPECT_TRUE(element->GetElementAnimations());
  EXPECT_EQ(element->GetElementAnimations()->Animations().size(), 2u);
  EXPECT_EQ(element->GetElementAnimations()->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNotComposited);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(element->GetElementAnimations()->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNotComposited);
}

TEST_F(BackgroundColorPaintDefinitionTest, FallbackToMainForcedDarkMode) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes fade-in {
        from { background-color: transparent; }
        to { background-color: #ffe; }
      }
      #target {
        height: 100px;
        width: 100px;
        animation: fade-in 1s forwards;
      }
    </style>
    <div id ="target">
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  Element* element = GetElementById("target");
  EXPECT_TRUE(element->GetElementAnimations());
  EXPECT_EQ(element->GetElementAnimations()->Animations().size(), 1u);
  EXPECT_EQ(element->GetElementAnimations()->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kComposited);
  EXPECT_TRUE(element->GetElementAnimations()
                  ->Animations()
                  .begin()
                  ->key->HasActiveAnimationsOnCompositor());

  GetDocument().GetSettings()->SetForceDarkModeEnabled(true);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(element->GetElementAnimations()->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNotComposited);
  EXPECT_FALSE(element->GetElementAnimations()
                   ->Animations()
                   .begin()
                   ->key->HasActiveAnimationsOnCompositor());
}

TEST_F(BackgroundColorPaintDefinitionTest, UpdateCurrentColor) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes text-reveal {
        from { background-color: currentcolor; }
        to { background-color: transparent; }
      }
      #target {
        height: 100px;
        width: 100px;
        color: yellow;
        animation: text-reveal 1s forwards;
      }
      #target.update {
        color: blue;
      }
    </style>
    <div id ="target">
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  Element* element = GetElementById("target");
  ElementAnimations* element_animations = element->GetElementAnimations();
  ASSERT_TRUE(element_animations);
  Animation* animation = GetAnimation(element);
  ASSERT_TRUE(animation);
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kComposited);
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());
  scoped_refptr<CompositorAnimationColorCurve> color_curve =
      ColorCurve(animation);
  ASSERT_TRUE(color_curve);
  EXPECT_EQ(color_curve->GetTypedKeyframe(0).value, Color(255, 255, 0));
  EXPECT_TRUE(color_curve->HasStyleDependency());
  element->classList().add({"update"}, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  color_curve = ColorCurve(GetAnimation(element));
  ASSERT_TRUE(color_curve);
  EXPECT_EQ(color_curve->GetTypedKeyframe(0).value, Color(0, 0, 255));
}

TEST_F(BackgroundColorPaintDefinitionTest, UpdateColorScheme) {
  ColorSchemeHelper color_scheme_helper(GetDocument());
  SetBodyInnerHTML(R"HTML(
    <style>
      :root {
        color-scheme: light dark;
      }
      @keyframes fade-background {
        from { background-color: Canvas; }
        to { background-color: transparent; }
      }
      #target {
        animation: fade-background 1s forwards;
      }
    </style>
    <div id ="target" style="width: 100px; height: 100px">
    </div>
  )HTML");
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kDark);
  UpdateAllLifecyclePhasesForTest();
  Element* element = GetElementById("target");
  ElementAnimations* element_animations = element->GetElementAnimations();
  ASSERT_TRUE(element_animations);
  Animation* animation = GetAnimation(element);
  ASSERT_TRUE(animation);
  EXPECT_EQ(element->GetElementAnimations()->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kComposited);
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());
  scoped_refptr<CompositorAnimationColorCurve> color_curve =
      ColorCurve(animation);
  ASSERT_TRUE(color_curve);
  // See StyleEngine::UpdateColorSchemeBackground
  ASSERT_EQ(color_curve->GetTypedKeyframe(0).value, Color(18, 18, 18));
  color_scheme_helper.SetPreferredColorScheme(
      mojom::blink::PreferredColorScheme::kLight);
  UpdateAllLifecyclePhasesForTest();
  color_curve = ColorCurve(GetAnimation(element));
  ASSERT_EQ(color_curve->GetTypedKeyframe(0).value, Color(255, 255, 255));
}

// Composite even with a complex color expression provided it evaluates to
// a simple color without dependencies on system colors or currentcolor.
TEST_F(BackgroundColorPaintDefinitionTest, CompositeColorMix) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes colorize {
        from { background-color: color-mix(in lch, plum, pink); }
        to { background-color: transparent; }
      }
      #target {
        animation: colorize 1s forwards;
        color: color-mix(in lch, plum, pink);
      }
    </style>
    <div id ="target" style="width: 100px; height: 100px">
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  Element* element = GetElementById("target");
  EXPECT_TRUE(element->GetElementAnimations());
  EXPECT_EQ(element->GetElementAnimations()->Animations().size(), 1u);
  EXPECT_EQ(element->GetElementAnimations()->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kComposited);
  Animation* animation = GetAnimation(element);
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());
  scoped_refptr<CompositorAnimationColorCurve> color_curve =
      ColorCurve(animation);
  EXPECT_FALSE(color_curve->HasStyleDependency());
  EXPECT_EQ(color_curve->GetTypedKeyframe(0).value, CurrentColor(element));
}

TEST_F(BackgroundColorPaintDefinitionTest, UnresolvedColorMix) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes colorize {
        from { background-color: color-mix(in srgb, currentcolor, red); }
        to { background-color: transparent; }
      }
      #target {
        animation: colorize 1s forwards;
        color: black;
      }
      #target.update {
        color: white;
      }
    }
    </style>
    <div id ="target" style="width: 100px; height: 100px">
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  Element* element = GetElementById("target");
  EXPECT_TRUE(element->GetElementAnimations());
  EXPECT_EQ(element->GetElementAnimations()->Animations().size(), 1u);
  EXPECT_EQ(element->GetElementAnimations()->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kComposited);
  Animation* animation = GetAnimation(element);
  ASSERT_TRUE(animation);
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());
  scoped_refptr<CompositorAnimationColorCurve> color_curve =
      ColorCurve(animation);
  ASSERT_TRUE(color_curve);
  EXPECT_TRUE(color_curve->HasStyleDependency());
  EXPECT_EQ(color_curve->GetTypedKeyframe(0).value.Rgb(), 0xFF800000);
  element->classList().add({"update"}, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  color_curve = ColorCurve(animation);
  EXPECT_EQ(color_curve->GetTypedKeyframe(0).value.Rgb(), 0xFFFF8080);
}

// Test that paint is invalidated in the case that a second background color
// animation is added.
TEST_F(BackgroundColorPaintDefinitionTest,
       TriggerRepaintCompositedToNonComposited) {
  SetBodyInnerHTML(R"HTML(
    <div id ="target" style="width: 100px; height: 100px">
    </div>
  )HTML");

  Timing timing;
  timing.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(30);

  CSSPropertyID property_id = CSSPropertyID::kBackgroundColor;
  Persistent<StringKeyframe> start_keyframe =
      MakeGarbageCollected<StringKeyframe>();
  start_keyframe->SetCSSPropertyValue(
      property_id, "red", SecureContextMode::kInsecureContext, nullptr);
  Persistent<StringKeyframe> end_keyframe =
      MakeGarbageCollected<StringKeyframe>();
  end_keyframe->SetCSSPropertyValue(
      property_id, "green", SecureContextMode::kInsecureContext, nullptr);

  StringKeyframeVector keyframes;
  keyframes.push_back(start_keyframe);
  keyframes.push_back(end_keyframe);
  auto* model1 = MakeGarbageCollected<StringKeyframeEffectModel>(keyframes);

  Element* element = GetElementById("target");
  StyleRecalcContext style_recalc_context;
  style_recalc_context.old_style = element->GetComputedStyle();
  const ComputedStyle* style = GetDocument().GetStyleResolver().ResolveStyle(
      element, style_recalc_context);
  EXPECT_FALSE(style->HasCurrentBackgroundColorAnimation());

  NonThrowableExceptionState exception_state;
  DocumentTimeline* timeline =
      MakeGarbageCollected<DocumentTimeline>(&GetDocument());
  Animation* animation1 = Animation::Create(
      MakeGarbageCollected<KeyframeEffect>(element, model1, timing), timeline,
      exception_state);
  animation1->play();
  ASSERT_TRUE(element->GetElementAnimations());
  EXPECT_EQ(element->GetElementAnimations()->Animations().size(), 1u);
  style = GetDocument().GetStyleResolver().ResolveStyle(element,
                                                        style_recalc_context);
  // Previously no background-color animation, now it has. This should trigger
  // a repaint, see ComputedStyle::UpdatePropertySpecificDifferences().
  EXPECT_TRUE(style->HasCurrentBackgroundColorAnimation());

  start_keyframe->SetCSSPropertyValue(
      property_id, "blue", SecureContextMode::kInsecureContext, nullptr);
  end_keyframe->SetCSSPropertyValue(
      property_id, "yellow", SecureContextMode::kInsecureContext, nullptr);
  keyframes.clear();
  keyframes.push_back(start_keyframe);
  keyframes.push_back(end_keyframe);
  auto* model2 = MakeGarbageCollected<StringKeyframeEffectModel>(keyframes);
  Animation* animation2 = Animation::Create(
      MakeGarbageCollected<KeyframeEffect>(element, model2, timing), timeline,
      exception_state);
  animation1->play();
  animation2->play();

  ASSERT_TRUE(element->GetElementAnimations());
  EXPECT_EQ(element->GetElementAnimations()->Animations().size(), 2u);
  GetDocument().View()->UpdateLifecycleToCompositingInputsClean(
      DocumentUpdateReason::kTest);
  EXPECT_TRUE(element->GetLayoutObject()->ShouldDoFullPaintInvalidation());
  EXPECT_TRUE(element->ComputedStyleRef().HasCurrentBackgroundColorAnimation());
}

// Test that paint is invalidated when an animation's keyframe is changed
TEST_F(BackgroundColorPaintDefinitionTest, TriggerRepaintChangedKeyframe) {
  SetBodyInnerHTML(R"HTML(
    <div id ="target" style="width: 100px; height: 100px">
    </div>
  )HTML");

  Timing timing;
  timing.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(30);

  CSSPropertyID property_id = CSSPropertyID::kBackgroundColor;
  Persistent<StringKeyframe> start_keyframe =
      MakeGarbageCollected<StringKeyframe>();
  start_keyframe->SetCSSPropertyValue(
      property_id, "red", SecureContextMode::kInsecureContext, nullptr);
  Persistent<StringKeyframe> end_keyframe =
      MakeGarbageCollected<StringKeyframe>();
  end_keyframe->SetCSSPropertyValue(
      property_id, "green", SecureContextMode::kInsecureContext, nullptr);

  StringKeyframeVector keyframes;
  keyframes.push_back(start_keyframe);
  keyframes.push_back(end_keyframe);
  auto* model = MakeGarbageCollected<StringKeyframeEffectModel>(keyframes);

  Element* element = GetElementById("target");
  StyleRecalcContext style_recalc_context;
  style_recalc_context.old_style = element->GetComputedStyle();
  const ComputedStyle* style = GetDocument().GetStyleResolver().ResolveStyle(
      element, style_recalc_context);
  EXPECT_FALSE(style->HasCurrentBackgroundColorAnimation());

  NonThrowableExceptionState exception_state;
  DocumentTimeline* timeline =
      MakeGarbageCollected<DocumentTimeline>(&GetDocument());
  Animation* animation = Animation::Create(
      MakeGarbageCollected<KeyframeEffect>(element, model, timing), timeline,
      exception_state);
  animation->play();
  ASSERT_TRUE(element->GetElementAnimations());
  EXPECT_EQ(element->GetElementAnimations()->Animations().size(), 1u);
  GetDocument().View()->UpdateLifecycleToCompositingInputsClean(
      DocumentUpdateReason::kTest);
  EXPECT_TRUE(element->GetLayoutObject()->ShouldDoFullPaintInvalidation());
  EXPECT_TRUE(element->ComputedStyleRef().HasCurrentBackgroundColorAnimation());
  UpdateAllLifecyclePhasesForTest();

  start_keyframe->SetCSSPropertyValue(
      property_id, "red", SecureContextMode::kInsecureContext, nullptr);
  end_keyframe->SetCSSPropertyValue(
      property_id, "yellow", SecureContextMode::kInsecureContext, nullptr);
  keyframes.clear();
  keyframes.push_back(start_keyframe);
  keyframes.push_back(end_keyframe);
  To<KeyframeEffect>(animation->effect())->SetKeyframes(keyframes);

  ASSERT_TRUE(element->GetElementAnimations());
  EXPECT_EQ(element->GetElementAnimations()->Animations().size(), 1u);
  GetDocument().View()->UpdateLifecycleToCompositingInputsClean(
      DocumentUpdateReason::kTest);
  EXPECT_TRUE(element->GetLayoutObject()->ShouldDoFullPaintInvalidation());
  EXPECT_TRUE(element->ComputedStyleRef().HasCurrentBackgroundColorAnimation());
}

// Test that an animation can be properly recovered as compositable after
// previously been non-composited and then cancelled.
TEST_F(BackgroundColorPaintDefinitionTest, NotStuckOnKNotComposited) {
  SetBodyInnerHTML(R"HTML(
    <div id ="target" style="width: 100px; height: 100px">
    </div>
  )HTML");

  // Animation setup: Create a non-compositable animation using keyframes with
  // a different property ineligible for being composited

  Timing timing;
  timing.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(1);

  CSSPropertyID property_id = CSSPropertyID::kBackgroundColor;
  CSSPropertyID nc_property_id = CSSPropertyID::kTop;  // Non-compositable
  Persistent<StringKeyframe> start_keyframe =
      MakeGarbageCollected<StringKeyframe>();
  start_keyframe->SetCSSPropertyValue(
      property_id, "red", SecureContextMode::kInsecureContext, nullptr);
  start_keyframe->SetCSSPropertyValue(
      nc_property_id, "0", SecureContextMode::kInsecureContext, nullptr);
  Persistent<StringKeyframe> end_keyframe =
      MakeGarbageCollected<StringKeyframe>();
  end_keyframe->SetCSSPropertyValue(
      property_id, "yellow", SecureContextMode::kInsecureContext, nullptr);
  end_keyframe->SetCSSPropertyValue(
      nc_property_id, "1", SecureContextMode::kInsecureContext, nullptr);

  StringKeyframeVector keyframes;
  keyframes.push_back(start_keyframe);
  keyframes.push_back(end_keyframe);
  auto* model = MakeGarbageCollected<StringKeyframeEffectModel>(keyframes);

  Element* element = GetElementById("target");
  StyleRecalcContext style_recalc_context;
  style_recalc_context.old_style = element->GetComputedStyle();
  const ComputedStyle* style = GetDocument().GetStyleResolver().ResolveStyle(
      element, style_recalc_context);
  EXPECT_FALSE(style->HasCurrentBackgroundColorAnimation());

  NonThrowableExceptionState exception_state;
  DocumentTimeline* timeline =
      MakeGarbageCollected<DocumentTimeline>(&GetDocument());
  Animation* animation = Animation::Create(
      MakeGarbageCollected<KeyframeEffect>(element, model, timing), timeline,
      exception_state);

  // Play the animation, check that it exists. At this point, it should have
  // been set compositor pending, and the composited paint status marked as
  // kNeedsRepaint

  animation->play();
  ASSERT_TRUE(element->GetElementAnimations());
  EXPECT_EQ(element->GetElementAnimations()->Animations().size(), 1u);
  EXPECT_EQ(element->GetElementAnimations()->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNeedsRepaint);

  // After running style and layout, the animation should still need a repaint
  // (as paint has not yet run). The owning element should have been marked
  // as needing paint invalidation

  GetDocument().View()->UpdateLifecycleToCompositingInputsClean(
      DocumentUpdateReason::kTest);
  EXPECT_TRUE(element->GetLayoutObject()->ShouldDoFullPaintInvalidation());
  EXPECT_TRUE(element->ComputedStyleRef().HasCurrentBackgroundColorAnimation());
  EXPECT_EQ(element->GetElementAnimations()->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNeedsRepaint);

  // Compositing decision occurs during paint. At this point, the animation
  // should be prevented from starting on cc, and marked kNotComposited

  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(element->GetElementAnimations()->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNotComposited);
  EXPECT_FALSE(animation->HasActiveAnimationsOnCompositor());

  // Cancel the animation. Because there is no animation on compositor, this
  // *won't* update the animation state or trigger a repaint

  animation->cancel();
  ASSERT_TRUE(element->GetElementAnimations());
  EXPECT_EQ(element->GetElementAnimations()->Animations().size(), 1u);

  // Update the keyframes of the now-cancelled animation to be values that would
  // pass the value filter, making the animation compositable, then play the
  // animation

  Persistent<StringKeyframe> start_keyframe_2 =
      MakeGarbageCollected<StringKeyframe>();
  start_keyframe_2->SetCSSPropertyValue(
      property_id, "red", SecureContextMode::kInsecureContext, nullptr);
  Persistent<StringKeyframe> end_keyframe_2 =
      MakeGarbageCollected<StringKeyframe>();
  end_keyframe_2->SetCSSPropertyValue(
      property_id, "yellow", SecureContextMode::kInsecureContext, nullptr);
  keyframes.clear();
  keyframes.push_back(start_keyframe_2);
  keyframes.push_back(end_keyframe_2);
  To<KeyframeEffect>(animation->effect())->SetKeyframes(keyframes);
  animation->play();

  ASSERT_TRUE(element->GetElementAnimations());
  EXPECT_EQ(element->GetElementAnimations()->Animations().size(), 1u);

  // Check that we're not stuck on kNotComposited or any other value. The paint
  // status should be kNeedsRepaint, and paint invalidation should
  // have been triggered, that way we can have a fresh compositing decision

  EXPECT_TRUE(element->GetLayoutObject()->ShouldDoFullPaintInvalidation());
  EXPECT_EQ(element->GetElementAnimations()->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNeedsRepaint);

  GetDocument().View()->UpdateLifecycleToCompositingInputsClean(
      DocumentUpdateReason::kTest);
  EXPECT_TRUE(element->ComputedStyleRef().HasCurrentBackgroundColorAnimation());

  // Run paint. The compositing decision should occur and correctly mark the
  // animation as composited.

  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());
  EXPECT_EQ(element->GetElementAnimations()->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kComposited);
}

// Test that an animation has its status properly set after updating the
// animation keyframes to a non-compositable property.
TEST_F(BackgroundColorPaintDefinitionTest, Rep) {
  SetBodyInnerHTML(R"HTML(
    <div id ="target" style="width: 100px; height: 100px">
    </div>
  )HTML");

  // Animation setup: Create a compositable bgcolor animation

  Timing timing;
  timing.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(1);

  CSSPropertyID property_id = CSSPropertyID::kBackgroundColor;
  Persistent<StringKeyframe> start_keyframe =
      MakeGarbageCollected<StringKeyframe>();
  start_keyframe->SetCSSPropertyValue(
      property_id, "red", SecureContextMode::kInsecureContext, nullptr);
  Persistent<StringKeyframe> end_keyframe =
      MakeGarbageCollected<StringKeyframe>();
  end_keyframe->SetCSSPropertyValue(
      property_id, "yellow", SecureContextMode::kInsecureContext, nullptr);

  StringKeyframeVector keyframes;
  keyframes.push_back(start_keyframe);
  keyframes.push_back(end_keyframe);
  auto* model = MakeGarbageCollected<StringKeyframeEffectModel>(keyframes);

  Element* element = GetElementById("target");
  StyleRecalcContext style_recalc_context;
  style_recalc_context.old_style = element->GetComputedStyle();
  const ComputedStyle* style = GetDocument().GetStyleResolver().ResolveStyle(
      element, style_recalc_context);
  EXPECT_FALSE(style->HasCurrentBackgroundColorAnimation());

  NonThrowableExceptionState exception_state;
  DocumentTimeline* timeline =
      MakeGarbageCollected<DocumentTimeline>(&GetDocument());
  Animation* animation = Animation::Create(
      MakeGarbageCollected<KeyframeEffect>(element, model, timing), timeline,
      exception_state);

  // Play the animation, check that it exists. At this point, it should have
  // been set compositor pending, and the composited paint status marked as
  // kNeedsRepaint

  animation->play();
  ASSERT_TRUE(element->GetElementAnimations());
  EXPECT_EQ(element->GetElementAnimations()->Animations().size(), 1u);
  EXPECT_EQ(element->GetElementAnimations()->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNeedsRepaint);

  // After running style and layout, the animation should still need a repaint
  // (as paint has not yet run). The owning element should have been marked
  // as needing paint invalidation

  GetDocument().View()->UpdateLifecycleToCompositingInputsClean(
      DocumentUpdateReason::kTest);
  EXPECT_TRUE(element->GetLayoutObject()->ShouldDoFullPaintInvalidation());
  EXPECT_TRUE(element->ComputedStyleRef().HasCurrentBackgroundColorAnimation());
  EXPECT_EQ(element->GetElementAnimations()->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNeedsRepaint);

  // Compositing decision occurs during paint. At this point, the animation
  // should have started on cc and marked composited

  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(element->GetElementAnimations()->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kComposited);
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());

  // Update the keyframes of the animation to be values that would pass the
  // value filter, making the animation compositable, then play the animation

  CSSPropertyID nc_property_id = CSSPropertyID::kTop;  // Non-compositable
  Persistent<StringKeyframe> start_keyframe_2 =
      MakeGarbageCollected<StringKeyframe>();
  start_keyframe_2->SetCSSPropertyValue(
      nc_property_id, "0", SecureContextMode::kInsecureContext, nullptr);
  Persistent<StringKeyframe> end_keyframe_2 =
      MakeGarbageCollected<StringKeyframe>();
  end_keyframe_2->SetCSSPropertyValue(
      nc_property_id, "20", SecureContextMode::kInsecureContext, nullptr);
  keyframes.clear();
  keyframes.push_back(start_keyframe_2);
  keyframes.push_back(end_keyframe_2);
  To<KeyframeEffect>(animation->effect())->SetKeyframes(keyframes);
  animation->play();

  ASSERT_TRUE(element->GetElementAnimations());
  EXPECT_EQ(element->GetElementAnimations()->Animations().size(), 1u);

  // Check that we're not stuck on kNotComposited or any other value. The paint
  // status should be kNoAnimation, and paint invalidation should
  // have been triggered.

  EXPECT_TRUE(element->GetLayoutObject()->ShouldDoFullPaintInvalidation());
  EXPECT_EQ(element->GetElementAnimations()->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNoAnimation);

  GetDocument().View()->UpdateLifecycleToCompositingInputsClean(
      DocumentUpdateReason::kTest);
  EXPECT_FALSE(
      element->ComputedStyleRef().HasCurrentBackgroundColorAnimation());

  // Run paint. No animations should be running on the compositor, and the
  // paint status should still be kNoAnimation.

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(animation->HasActiveAnimationsOnCompositor());
  EXPECT_EQ(element->GetElementAnimations()->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNoAnimation);
}

TEST_F(BackgroundColorPaintDefinitionTest, TriggerRepaintNewStartTime) {
  SetBodyInnerHTML("<div id=target></div>");

  Element* element = GetElementById("target");
  ASSERT_TRUE(element);

  Timing timing;
  timing.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(30);

  CSSPropertyID property_id = CSSPropertyID::kBackgroundColor;
  Persistent<StringKeyframe> start_keyframe =
      MakeGarbageCollected<StringKeyframe>();
  start_keyframe->SetCSSPropertyValue(
      property_id, "green", SecureContextMode::kInsecureContext, nullptr);
  Persistent<StringKeyframe> end_keyframe =
      MakeGarbageCollected<StringKeyframe>();
  end_keyframe->SetCSSPropertyValue(
      property_id, "green", SecureContextMode::kInsecureContext, nullptr);

  StringKeyframeVector keyframes;
  keyframes.push_back(start_keyframe);
  keyframes.push_back(end_keyframe);
  auto* model = MakeGarbageCollected<StringKeyframeEffectModel>(keyframes);
  auto* effect = MakeGarbageCollected<KeyframeEffect>(element, model, timing);

  auto* animation =
      Animation::Create(effect, &GetDocument().Timeline(), ASSERT_NO_EXCEPTION);

  animation->play();

  GetDocument().View()->UpdateLifecycleToCompositingInputsClean(
      DocumentUpdateReason::kTest);
  EXPECT_TRUE(element->GetLayoutObject()->ShouldDoFullPaintInvalidation());
  EXPECT_TRUE(element->ComputedStyleRef().HasCurrentBackgroundColorAnimation());
  UpdateAllLifecyclePhasesForTest();

  // Set compositor pending.
  animation->setStartTime(MakeGarbageCollected<V8CSSNumberish>(0.5),
                          ASSERT_NO_EXCEPTION);
  EXPECT_TRUE(animation->CompositorPending());
  GetDocument().View()->UpdateLifecycleToCompositingInputsClean(
      DocumentUpdateReason::kTest);
  EXPECT_TRUE(element->GetLayoutObject()->ShouldDoFullPaintInvalidation());
  EXPECT_TRUE(element->ComputedStyleRef().HasCurrentBackgroundColorAnimation());
  ASSERT_TRUE(element->GetLayoutObject());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(animation->CompositorPending());
}

// WHen the animated property value is empty use the main thread value.
// This condition occurs when when animation has not had a chance to tick
// on the compositor thread.
TEST_F(BackgroundColorPaintDefinitionTest, SampleWithNoPropertyValue) {
  Vector<Color> animated_colors = {Color(0, 255, 0), Color(255, 0, 0)};
  Color main_thread_value = Color::kBlack;
  Vector<double> offsets = {0, 1};
  CompositorPaintWorkletJob::AnimatedPropertyValues property_values;
  Color value = SampleForTest(animated_colors, offsets, main_thread_value,
                              property_values);
  EXPECT_EQ(value, main_thread_value);
}

// Sample when there is an property value, but it's value is empty. This
// condition occurs when the animation is not in effect. In this case,
// the main thread value is correct.
TEST_F(BackgroundColorPaintDefinitionTest, SampleWithEmptyPropertyValue) {
  Vector<Color> animated_colors = {Color(0, 255, 0), Color(255, 0, 0)};
  Color main_thread_value = Color::kBlack;
  Vector<double> offsets = {0, 1};
  CompositorPaintWorkletJob::AnimatedPropertyValues property_values;
  CompositorPaintWorkletInput::PropertyKey property_key(
      CompositorPaintWorkletInput::NativePropertyType::kBackgroundColor,
      CompositorElementId(1u));
  CompositorPaintWorkletInput::PropertyValue property_value;
  property_values.insert(std::make_pair(property_key, property_value));
  Color value = SampleForTest(animated_colors, offsets, main_thread_value,
                              property_values);
  EXPECT_EQ(value, main_thread_value);
}

// Sample with negative progress.
TEST_F(BackgroundColorPaintDefinitionTest, SampleWithNegativeProgress) {
  Vector<Color> animated_colors = {Color(0, 128, 0), Color(255, 0, 0)};
  Vector<double> offsets = {0, 1};
  Color main_thread_value = Color::kBlack;
  CompositorPaintWorkletJob::AnimatedPropertyValues property_values;
  CompositorPaintWorkletInput::PropertyKey property_key(
      CompositorPaintWorkletInput::NativePropertyType::kBackgroundColor,
      CompositorElementId(1u));
  CompositorPaintWorkletInput::PropertyValue property_value(-0.0f);
  property_values.insert(std::make_pair(property_key, property_value));
  Color value = SampleForTest(animated_colors, offsets, main_thread_value,
                              property_values);
  EXPECT_COLORS_EQ(value, Color(0, 128, 0));

  // Update the progress to -1, and resample.
  const auto& entry = property_values.begin();
  entry->second.float_value = -1;
  value = SampleForTest(animated_colors, offsets, main_thread_value,
                        property_values);
  EXPECT_COLORS_EQ(value, Color(0, 255, 0));
}

// Sample when the progress of the animation is > 1.
TEST_F(BackgroundColorPaintDefinitionTest, SampleWithLargerThanOneProgress) {
  Vector<Color> animated_colors = {Color(0, 255, 0), Color(128, 0, 0)};
  Vector<double> offsets = {0, 1};
  Color main_thread_value = Color::kBlack;
  CompositorPaintWorkletJob::AnimatedPropertyValues property_values;
  CompositorPaintWorkletInput::PropertyKey property_key(
      CompositorPaintWorkletInput::NativePropertyType::kBackgroundColor,
      CompositorElementId(1u));
  float progress = 1 + std::numeric_limits<float>::epsilon();
  CompositorPaintWorkletInput::PropertyValue property_value(progress);
  property_values.insert(std::make_pair(property_key, property_value));
  Color value = SampleForTest(animated_colors, offsets, main_thread_value,
                              property_values);
  EXPECT_COLORS_EQ(value, Color(128, 0, 0));

  // Update progress to 2, and resample.
  const auto& entry = property_values.begin();
  entry->second.float_value = 2;
  value = SampleForTest(animated_colors, offsets, main_thread_value,
                        property_values);
  EXPECT_COLORS_EQ(value, Color(255, 0, 0));
}

// Sample when largest offset < 1.
TEST_F(BackgroundColorPaintDefinitionTest, SamplewithCloseToOneOffset) {
  Vector<Color> animated_colors = {Color(0, 255, 0), Color(0, 255, 255),
                                   Color(255, 0, 0)};
  Vector<double> offsets = {0, 0.6, 0.99999};
  Color main_thread_value = Color::kBlack;
  CompositorPaintWorkletJob::AnimatedPropertyValues property_values;
  CompositorPaintWorkletInput::PropertyKey property_key(
      CompositorPaintWorkletInput::NativePropertyType::kBackgroundColor,
      CompositorElementId(1u));
  float progress = 1 - std::numeric_limits<float>::epsilon();
  CompositorPaintWorkletInput::PropertyValue property_value(progress);
  property_values.insert(std::make_pair(property_key, property_value));
  Color value = SampleForTest(animated_colors, offsets, main_thread_value,
                              property_values);
  EXPECT_COLORS_EQ(value, Color(255, 0, 0));
}

// Sample when keyframes have different color spaces.
TEST_F(BackgroundColorPaintDefinitionTest, SampleWithDifferingColorSpaces) {
  Vector<Color> animated_colors = {
      Color::FromColorSpace(Color::ColorSpace::kSRGBLegacy, 255, 0, 0, 1),
      Color::FromColorSpace(Color::ColorSpace::kSRGB, 0, 0.5, 0, 1),
  };
  Vector<double> offsets = {0, 1};
  Color main_thread_value = Color::kBlack;
  CompositorPaintWorkletJob::AnimatedPropertyValues property_values;
  CompositorPaintWorkletInput::PropertyKey property_key(
      CompositorPaintWorkletInput::NativePropertyType::kBackgroundColor,
      CompositorElementId(1u));
  float progress = 0.5f;
  CompositorPaintWorkletInput::PropertyValue property_value(progress);
  property_values.insert(std::make_pair(property_key, property_value));
  Color value = SampleForTest(animated_colors, offsets, main_thread_value,
                              property_values);

  // Interpolation is in OKlab color space and not RGB, which is why we
  // don't get Color(128, 64, 0), which would the result if interpolating in
  // legacy RGB.
  EXPECT_COLORS_EQ(value, Color(166, 105, 0));

  animated_colors = {
      Color::FromColorSpace(Color::ColorSpace::kSRGB, 0, 0.5, 0, 1),
      Color::FromColorSpace(Color::ColorSpace::kSRGBLegacy, 255, 0, 0, 1),
  };
  Color reversed_value = SampleForTest(animated_colors, offsets,
                                       main_thread_value, property_values);
  EXPECT_COLORS_EQ(value, reversed_value);
}

TEST_F(BackgroundColorPaintDefinitionTest, OffscreenToOnScreen) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes colorize {
        from { background-color: red }
        to { background-color: green; }
      }
      #target {
        animation: colorize 1s forwards;
        height: 100px;
        width: 100px;
      }
      #spacer {
        height: 5000px;
      }
    }
    </style>
    <div id = "spacer"></div>
    <div id ="target" style="width: 100px; height: 100px"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  Element* element = GetElementById("target");
  EXPECT_TRUE(element->GetElementAnimations());
  EXPECT_EQ(element->GetElementAnimations()->Animations().size(), 1u);
  EXPECT_EQ(element->GetElementAnimations()->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNeedsRepaint);
  Animation* animation =
      element->GetElementAnimations()->Animations().begin()->key;
  EXPECT_FALSE(animation->HasActiveAnimationsOnCompositor());

  GetElementById("spacer")->remove();
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(element->GetElementAnimations()->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kComposited);
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());
}

TEST_F(BackgroundColorPaintDefinitionTest, AnimationCurve) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes colorize {
        from { background-color: red; }
        to   { background-color: green; }
      }
      @keyframes colorize-2 {
        from { background-color: var(--color1); }
        to   { background-color: var(--color2); }
      }
      #target {
        animation: colorize 1s forwards;
        height: 100px;
        width: 100px;
        --color1: black;
        --color2: white;
        --color3: blue;
      }
      #target.update-1 {
        animation-name: colorize-2;
      }
      #target.update-2 {
        --color3: yellow;
      }
      #target.update-3 {
        --color1: maroon;
    }
    }
    </style>
    <div id ="target"></div>
  )HTML");

  // Initial animation has non-style-dependent keyframes.
  UpdateAllLifecyclePhasesForTest();
  Element* element = GetElementById("target");
  ElementAnimations* element_animations = element->GetElementAnimations();
  ASSERT_TRUE(element_animations);
  Animation* animation = GetAnimation(element);
  KeyframeEffect* original_effect = To<KeyframeEffect>(animation->effect());
  scoped_refptr<CompositorAnimationColorCurve> color_curve =
      ColorCurve(animation);
  ASSERT_TRUE(color_curve.get());
  EXPECT_FALSE(color_curve->HasStyleDependency());
  EXPECT_EQ(color_curve->GetTypedKeyframe(0).value, Color(255, 0, 0));
  EXPECT_EQ(color_curve->GetTypedKeyframe(1).value, Color(0, 128, 0));
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kComposited);
  // Reuse the same animation curve on next Paint call.
  animation->SetCompositorPending(
      Animation::CompositorPendingReason::kPendingRestart);
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNeedsRepaint);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kComposited);
  EXPECT_EQ(color_curve.get(), ColorCurve(animation).get());

  // Rinse repeat with style dependent keyframes.
  element->classList().add({"update-1"}, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  animation = GetAnimation(element);
  color_curve = ColorCurve(animation);
  ASSERT_TRUE(color_curve.get());
  EXPECT_TRUE(color_curve->HasStyleDependency());
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kComposited);
  EXPECT_EQ(color_curve->GetTypedKeyframe(0).value, Color::kBlack);
  EXPECT_EQ(color_curve->GetTypedKeyframe(1).value, Color::kWhite);
  // Keyframes resolve to the same values. Reuse the same animation curve on
  // next Paint call.
  element->classList().add({"update-2"}, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kComposited);
  EXPECT_EQ(color_curve.get(), ColorCurve(animation).get());
  // Next change affects a keyframe's value. A new animation curve is required.
  EXPECT_EQ(color_curve.get(), ColorCurve(animation).get());
  element->classList().add({"update-3"}, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kComposited);
  scoped_refptr<CompositorAnimationColorCurve> updated_color_curve =
      ColorCurve(animation);
  EXPECT_NE(color_curve.get(), updated_color_curve.get());
  EXPECT_EQ(color_curve->GetTypedKeyframe(0).value, Color::kBlack);
  EXPECT_EQ(color_curve->GetTypedKeyframe(1).value, Color::kWhite);
  EXPECT_EQ(updated_color_curve->GetTypedKeyframe(0).value, Color(128, 0, 0));
  EXPECT_EQ(updated_color_curve->GetTypedKeyframe(1).value, Color::kWhite);

  // Invalidate the keyframe effect.
  animation->setEffect(nullptr);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNoAnimation);

  // Reset to original effect.
  animation->setEffect(original_effect);
  UpdateAllLifecyclePhasesForTest();
  color_curve = ColorCurve(animation);
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kComposited);
  EXPECT_EQ(color_curve->GetTypedKeyframe(0).value, Color(255, 0, 0));
  EXPECT_EQ(color_curve->GetTypedKeyframe(1).value, Color(0, 128, 0));
}

TEST_F(BackgroundColorPaintDefinitionTest, EnforceCompositingDecision) {
  SetBodyInnerHTML(R"HTML(
    <style>
     @keyframes fade-bg {
       from { background-color: black; }
       to { background-color: transparent; }
     }
     #target {
      width: 100px;
      height: 100px;
      animation: fade-bg 1s forwards;
    }
    #ancestor {
      filter: blur(5px);
    }
    @keyframes blur-filter {
        to { filter: blur(0px); }
    }
    #ancestor.update {
      animation: blur-filter 1s forwards;
    }
    </style>
    <div id="ancestor">
      <div id="target"></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  Element* target = GetElementById("target");
  Element* ancestor = GetElementById("ancestor");
  ElementAnimations* element_animations = target->GetElementAnimations();
  // Not compositable due to a blur animation on a non-composited ancestor.
  Animation* fade_animation = GetAnimation(target);
  ASSERT_TRUE(fade_animation);
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNotComposited);
  EXPECT_TRUE(fade_animation->GetCompositingDecisionState().disposition &
              CompositorAnimations::kUnsupportedCSSProperty);
  EXPECT_FALSE(fade_animation->HasActiveAnimationsOnCompositor());

  ancestor->classList().add({"update"}, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();

  Animation* blur_animation = GetAnimation(ancestor);
  ASSERT_TRUE(blur_animation);

  // The blur is now in a composited layer and the background fade animation
  // could be composited. Nonetheless, until the animation is marked as
  // compositor pending, the decision sticks.
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNotComposited);
  EXPECT_TRUE(fade_animation->GetCompositingDecisionState().disposition &
              CompositorAnimations::kUnsupportedCSSProperty);
  EXPECT_FALSE(fade_animation->HasActiveAnimationsOnCompositor());

  fade_animation->SetCompositorPending(
      Animation::CompositorPendingReason::kPendingRestart);
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNeedsRepaint);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kComposited);
  EXPECT_EQ(fade_animation->GetCompositingDecisionState().disposition,
            CompositorAnimations::kNoFailure);
  EXPECT_TRUE(fade_animation->HasActiveAnimationsOnCompositor());

  // Once cancelled the fade animation can no longer be composited.
  // The background fade animation gets downgraded in the next Paint call.
  // Though a "no" decision is sticky, a "yes" decision is not.
  blur_animation->cancel();
  EXPECT_TRUE(fade_animation->HasActiveAnimationsOnCompositor());
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNotComposited);
  EXPECT_FALSE(fade_animation->HasActiveAnimationsOnCompositor());
}

TEST_F(BackgroundColorPaintDefinitionTest,
       DeferredKeyframeSnapshotUpdateAcrossStyleRecalcs) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes colorize {
        from { background-color: currentcolor; }
        to   { background-color: white; }
      }
      #target {
        animation: colorize 1s forwards;
        height: 100px;
        width: 100px;
        color: rgb(10, 20, 30);
      }
    </style>
    <div id="target"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  Element* element = GetElementById("target");
  ElementAnimations* element_animations = element->GetElementAnimations();
  ASSERT_TRUE(element_animations);
  DeferredCompositingData* deferred_compositing_data =
      element_animations->GetBackgroundColorDeferredCompositingData();
  ASSERT_TRUE(deferred_compositing_data);
  EXPECT_FALSE(deferred_compositing_data->NeedsKeyframeSnapshotUpdate());

  // First style recalc changes color without running paint. The keyframe
  // snapshot update should remain deferred until paint / curve retrieval.
  element->style()->setProperty(
      element->GetExecutionContext(),
      CSSPropertyName(CSSPropertyID::kColor).ToAtomicString(), "rgb(1, 2, 3)",
      "", ASSERT_NO_EXCEPTION);
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_TRUE(deferred_compositing_data->NeedsKeyframeSnapshotUpdate());

  // A subsequent style recalc for another property before paint must not
  // prematurely evaluate or clear the deferred keyframe snapshot update.
  element->style()->setProperty(
      element->GetExecutionContext(),
      CSSPropertyName(CSSPropertyID::kWidth).ToAtomicString(), "120px", "",
      ASSERT_NO_EXCEPTION);
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_TRUE(deferred_compositing_data->NeedsKeyframeSnapshotUpdate());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(deferred_compositing_data->NeedsKeyframeSnapshotUpdate());
  Animation* animation = GetAnimation(element);
  ASSERT_TRUE(animation);
  scoped_refptr<CompositorAnimationColorCurve> curve = ColorCurve(animation);
  ASSERT_TRUE(curve);
  EXPECT_EQ(curve->GetTypedKeyframe(0).value, Color(1, 2, 3));
}

TEST_F(BackgroundColorPaintDefinitionTest, FinishOffscreen) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes colorize {
        from { background-color: red; }
        to { background-color: green; }
      }
      #target {
        animation: colorize 1s forwards;
        height: 100px;
        width: 100px;
      }
      #spacer {
        height: 10000px;
      }
    </style>
    <div id="target"></div>
    <div id="spacer"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  Element* element = GetElementById("target");
  ElementAnimations* element_animations = element->GetElementAnimations();
  ASSERT_TRUE(element_animations);
  EXPECT_EQ(element_animations->Animations().size(), 1u);
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kComposited);
  Animation* animation = GetAnimation(element);
  ASSERT_TRUE(animation);
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());

  // Scroll the animation far off-screen and finish it.
  GetDocument().scrollingElement()->setScrollTop(10000);
  UpdateAllLifecyclePhasesForTest();
  animation->finish(ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNotComposited);
  EXPECT_FALSE(animation->HasActiveAnimationsOnCompositor());
}

TEST_F(BackgroundColorPaintDefinitionTest,
       DirtySlotDefersStartAndCompositesOnNextLifecycleUpdate) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes bgcolor {
        0% { background-color: rgb(0, 200, 0); }
        100% { background-color: rgb(200, 0, 0); }
      }
      .animate {
        animation: bgcolor 4s linear;
      }
    </style>
    <div id="host"></div>
    <div id="target" style="width: 100px; height: 100px;"></div>
  )HTML");

  Element* host = GetElementById("host");
  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes("<slot name='a'></slot>");
  host->SetInnerHTMLWithoutTrustedTypes("<div id='slotted' slot='a'></div>");
  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target");
  Element* slotted = GetElementById("slotted");
  ASSERT_TRUE(target);
  ASSERT_TRUE(slotted);

  // Start the animation and advance through style/layout only so the animation
  // is in kNeedsRepaint prior to [Pre]Paint.
  target->setAttribute(html_names::kClassAttr, AtomicString("animate"));
  GetDocument().View()->UpdateLifecycleToCompositingInputsClean(
      DocumentUpdateReason::kTest);

  ElementAnimations* element_animations = target->GetElementAnimations();
  ASSERT_TRUE(element_animations);
  Animation* animation = GetAnimation(target);
  ASSERT_TRUE(animation);
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNeedsRepaint);

  // Dirty an unrelated slot assignment before evaluating compositability /
  // PreCommit. The answer must be "no" (`kNotComposited`) for the current
  // document lifecycle without triggering lazy slot recalc, and a microtask
  // resets the status to `kNeedsRepaint` for the next lifecycle update.
  slotted->setAttribute(html_names::kSlotAttr, AtomicString("b"));

  EXPECT_FALSE(
      BackgroundColorPaintDefinition::GetAnimationIfCompositable(target));
  EXPECT_TRUE(GetDocument().IsSlotAssignmentDirty());
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNotComposited);

  GetDocument().GetPendingAnimations().Update(
      GetDocument().View()->GetPaintArtifactCompositor(),
      /*start_on_compositor=*/true);
  EXPECT_FALSE(animation->HasActiveAnimationsOnCompositor());

  // Running the microtask resets status to kNeedsRepaint and invalidates paint,
  // promoting the animation to the compositor on the next clean lifecycle pass.
  GetDocument().GetAgent().event_loop()->PerformMicrotaskCheckpoint();
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNeedsRepaint);
  EXPECT_TRUE(target->GetLayoutObject()->ShouldDoFullPaintInvalidation());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kComposited);
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());
}

TEST_F(BackgroundColorPaintDefinitionTest,
       DirtySlotDowngradesCompositedAnimationAndRecoversAfterMicrotask) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes bgcolor {
        0% { background-color: rgb(0, 200, 0); }
        100% { background-color: rgb(200, 0, 0); }
      }
      #target {
        width: 100px;
        height: 100px;
        animation: bgcolor 4s linear;
      }
    </style>
    <div id="host"></div>
    <div id="target"></div>
  )HTML");

  Element* host = GetElementById("host");
  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes("<slot name='a'></slot>");
  host->SetInnerHTMLWithoutTrustedTypes("<div id='slotted' slot='a'></div>");
  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target");
  Element* slotted = GetElementById("slotted");
  ElementAnimations* element_animations = target->GetElementAnimations();
  ASSERT_TRUE(element_animations);
  Animation* animation = GetAnimation(target);
  ASSERT_TRUE(animation);
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kComposited);
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());

  // Dirty an unrelated slot assignment while the animation is already running
  // on the compositor. Querying compositability marks status kNotComposited for
  // the current lifecycle and schedules a compositor downgrade + microtask.
  slotted->setAttribute(html_names::kSlotAttr, AtomicString("b"));

  EXPECT_FALSE(
      BackgroundColorPaintDefinition::GetAnimationIfCompositable(target));
  EXPECT_TRUE(GetDocument().IsSlotAssignmentDirty());
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNotComposited);
  EXPECT_TRUE(animation->CompositorPendingCancel());

  GetDocument().GetPendingAnimations().Update(
      GetDocument().View()->GetPaintArtifactCompositor(),
      /*start_on_compositor=*/true);
  EXPECT_FALSE(animation->HasActiveAnimationsOnCompositor());

  // Microtask resets to kNeedsRepaint and subsequent clean lifecycle pass
  // re-composites the animation.
  GetDocument().GetAgent().event_loop()->PerformMicrotaskCheckpoint();
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kNeedsRepaint);
  EXPECT_TRUE(target->GetLayoutObject()->ShouldDoFullPaintInvalidation());

  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(element_animations->CompositedBackgroundColorStatus(),
            ElementAnimations::CompositedPaintStatus::kComposited);
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());
}

TEST_F(BackgroundColorPaintDefinitionTest,
       ScriptForbiddenDuringValidationAndKeyframePopulation) {
  SetBodyInnerHTML(R"HTML(
    <div id="target" style="width: 100px; height: 100px;"></div>
  )HTML");
  Element* element = GetElementById("target");

  Timing timing;
  timing.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(30);

  StringKeyframeVector keyframes(2);
  keyframes[0] = MakeGarbageCollected<StringKeyframe>();
  keyframes[0]->SetCSSPropertyValue(CSSPropertyID::kBackgroundColor, "red",
                                    SecureContextMode::kInsecureContext,
                                    nullptr);
  keyframes[1] = MakeGarbageCollected<StringKeyframe>();
  keyframes[1]->SetCSSPropertyValue(CSSPropertyID::kBackgroundColor, "green",
                                    SecureContextMode::kInsecureContext,
                                    nullptr);

  auto* model = MakeGarbageCollected<StringKeyframeEffectModel>(keyframes);
  auto* effect = MakeGarbageCollected<KeyframeEffect>(element, model, timing);
  Animation* animation = GetDocument().Timeline().Play(effect);
  UpdateAllLifecyclePhasesForTest();

  static bool filter_called = false;
  filter_called = false;
  auto filter = [](const Element*, const CSSValue*,
                   const TypedInterpolationValue*) {
    filter_called = true;
    EXPECT_TRUE(ScriptForbiddenScope::IsScriptForbidden());
    return true;
  };

  EXPECT_FALSE(ScriptForbiddenScope::IsScriptForbidden());
  EXPECT_TRUE(NativeCssPaintDefinition::AnimationIsValidForPaintWorklets(
      animation, element, GetCSSPropertyBackgroundColor(), filter));
  EXPECT_TRUE(filter_called);
  EXPECT_FALSE(ScriptForbiddenScope::IsScriptForbidden());
}

}  // namespace blink
