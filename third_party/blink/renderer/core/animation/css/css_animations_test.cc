// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/animation/css/css_animations.h"

#include <algorithm>
#include <string>
#include <vector>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/test/gtest_util.h"
#include "cc/animation/animation.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/web/web_css_origin.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_timeline_range_offset.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_cssnumericvalue_double.h"
#include "third_party/blink/renderer/core/animation/animation.h"
#include "third_party/blink/renderer/core/animation/animation_test_helpers.h"
#include "third_party/blink/renderer/core/animation/css/compositor_keyframe_filter_operations.h"
#include "third_party/blink/renderer/core/animation/css/compositor_keyframe_transform.h"
#include "third_party/blink/renderer/core/animation/css/css_animation.h"
#include "third_party/blink/renderer/core/animation/css/css_animation_update.h"
#include "third_party/blink/renderer/core/animation/deferred_timeline.h"
#include "third_party/blink/renderer/core/animation/document_animations.h"
#include "third_party/blink/renderer/core/animation/document_timeline.h"
#include "third_party/blink/renderer/core/animation/element_animations.h"
#include "third_party/blink/renderer/core/animation/keyframe_effect.h"
#include "third_party/blink/renderer/core/animation/pending_animations.h"
#include "third_party/blink/renderer/core/animation/property_handle.h"
#include "third_party/blink/renderer/core/animation/timeline_trigger.h"
#include "third_party/blink/renderer/core/css/css_keyframes_rule.h"
#include "third_party/blink/renderer/core/css/css_numeric_literal_value.h"
#include "third_party/blink/renderer/core/css/css_property_equality.h"
#include "third_party/blink/renderer/core/css/css_style_sheet.h"
#include "third_party/blink/renderer/core/css/cssom/css_numeric_value.h"
#include "third_party/blink/renderer/core/css/parser/css_parser_context.h"
#include "third_party/blink/renderer/core/css/post_style_update_scope.h"
#include "third_party/blink/renderer/core/css/properties/computed_style_utils.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/css/style_recalc_context.h"
#include "third_party/blink/renderer/core/css/style_sheet_contents.h"
#include "third_party/blink/renderer/core/dom/dom_token_list.h"
#include "third_party/blink/renderer/core/dom/node_traversal.h"
#include "third_party/blink/renderer/core/dom/pseudo_element.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/html/html_div_element.h"
#include "third_party/blink/renderer/core/html/html_slot_element.h"
#include "third_party/blink/renderer/core/html/html_style_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/layout/layout_object_inlines.h"
#include "third_party/blink/renderer/core/layout/physical_box_fragment.h"
#include "third_party/blink/renderer/core/page/page_animator.h"
#include "third_party/blink/renderer/core/style/shape_clip_path_operation.h"
#include "third_party/blink/renderer/core/style/shape_offset_path_operation.h"
#include "third_party/blink/renderer/core/style/style_animated_sources.h"
#include "third_party/blink/renderer/core/style/style_highlight_data.h"
#include "third_party/blink/renderer/core/style/style_ray.h"
#include "third_party/blink/renderer/core/style/style_trigger_attachment.h"
#include "third_party/blink/renderer/core/testing/color_scheme_helper.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/platform/animation/compositor_animation.h"
#include "third_party/blink/renderer/platform/animation/compositor_animation_delegate.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/testing/paint_test_configurations.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/text/format.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"

namespace {

const double kTolerance = 1e-5;

const double kTimeToleranceMilliseconds = 0.1;
}

namespace blink {

class CSSAnimationsTest : public RenderingTest, public PaintTestConfigurations {
 public:
  CSSAnimationsTest()
      : RenderingTest(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    EnablePlatform();
    platform()->SetThreadedAnimationEnabled(true);
  }

  void SetUp() override {
    EnableCompositing();
    RenderingTest::SetUp();
    SetUpAnimationClockForTesting();
    // Advance timer to document time.
    AdvanceClock(
        base::Seconds(GetDocument().Timeline().ZeroTime().InSecondsF()));
  }

  void TearDown() override {
    platform()->RunUntilIdle();
    RenderingTest::TearDown();
  }

  base::TimeTicks TimelineTime() { return platform()->NowTicks(); }

  void StartAnimationOnCompositor(Animation* animation) {
    static_cast<CompositorAnimationDelegate*>(animation)
        ->NotifyAnimationStarted(TimelineTime().since_origin(),
                                 animation->CompositorGroup());
  }

  void AdvanceClockSeconds(double seconds) {
    PageTestBase::AdvanceClock(base::Seconds(seconds));
    platform()->RunUntilIdle();
    GetPage().Animator().ServiceScriptedAnimations(platform()->NowTicks());
  }

  double GetContrastFilterAmount(Element* element) {
    EXPECT_EQ(1u, element->GetComputedStyle()->Filter().size());
    const FilterOperation* filter =
        element->GetComputedStyle()->Filter().Operations()[0];
    EXPECT_EQ(FilterOperation::OperationType::kContrast, filter->GetType());
    return static_cast<const BasicComponentTransferFilterOperation*>(filter)
        ->Amount();
  }

  double GetSaturateFilterAmount(Element* element) {
    EXPECT_EQ(1u, element->GetComputedStyle()->Filter().size());
    const FilterOperation* filter =
        element->GetComputedStyle()->Filter().Operations()[0];
    EXPECT_EQ(FilterOperation::OperationType::kSaturate, filter->GetType());
    return static_cast<const BasicColorMatrixFilterOperation*>(filter)
        ->Amount();
  }

  void InvalidateCompositorKeyframesSnapshot(Animation* animation) {
    auto* keyframe_effect = DynamicTo<KeyframeEffect>(animation->effect());
    DCHECK(keyframe_effect);
    DCHECK(keyframe_effect->Model());
    keyframe_effect->Model()->InvalidateCompositorKeyframesSnapshot();
  }

  bool IsUseCounted(mojom::WebFeature feature) {
    return GetDocument().IsUseCounted(feature);
  }

  void ClearUseCounter(mojom::WebFeature feature) {
    GetDocument().ClearUseCounterForTesting(feature);
    DCHECK(!IsUseCounted(feature));
  }

  ScrollTimeline* GetScrollTimeline(Element* element, const char* name) const {
    ElementAnimations* element_animations = element->GetElementAnimations();
    if (!element_animations) {
      return nullptr;
    }
    CSSAnimations& css_animations = element_animations->CssAnimations();
    const CSSScrollTimelineMap& map =
        css_animations.timeline_data_.GetScrollTimelines();
    auto it = map.find(AtomicString(name));
    return it != map.end() ? it->value : nullptr;
  }

  DeferredTimeline* GetDeferredTimeline(Element* element,
                                        const char* name) const {
    ElementAnimations* element_animations = element->GetElementAnimations();
    if (!element_animations) {
      return nullptr;
    }
    CSSAnimations& css_animations = element_animations->CssAnimations();
    return css_animations.timeline_data_.GetDeferredTimelineMap().Find(
        element->GetDocument(), AtomicString(name));
  }

  bool HasDeferredTimeline(Element* element, const char* name) const {
    return GetDeferredTimeline(element, name) != nullptr;
  }

  DeferredTimeline& GetGlobalDeferredTimeline(const char* name) const {
    return GetDocument().GetDocumentAnimations().GetGlobalDeferredTimeline(
        AtomicString(name));
  }

 private:
  void SetUpAnimationClockForTesting() {
    GetPage().Animator().Clock().ResetTimeForTesting();
    GetDocument().Timeline().ResetForTesting();
  }
};

INSTANTIATE_PAINT_TEST_SUITE_P(CSSAnimationsTest);

// Verify that a composited animation is retargeted according to its composited
// time.
TEST_P(CSSAnimationsTest, RetargetedTransition) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #test { transition: filter linear 1s; }
      .contrast1 { filter: contrast(50%); }
      .contrast2 { filter: contrast(0%); }
    </style>
    <div id='test'>TEST</div>
  )HTML");
  Element* element = GetElementById("test");
  element->setAttribute(html_names::kClassAttr, AtomicString("contrast1"));
  UpdateAllLifecyclePhasesForTest();
  ElementAnimations* animations = element->GetElementAnimations();
  EXPECT_EQ(1u, animations->Animations().size());
  Animation* animation = (*animations->Animations().begin()).key;
  // Start animation on compositor and advance .8 seconds.
  StartAnimationOnCompositor(animation);
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());
  AdvanceClockSeconds(0.8);

  // Starting the second transition should retarget the active transition.
  element->setAttribute(html_names::kClassAttr, AtomicString("contrast2"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_NEAR(0.6, GetContrastFilterAmount(element), kTolerance);

  // As it has been retargeted, advancing halfway should go to 0.3.
  AdvanceClockSeconds(0.5);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_NEAR(0.3, GetContrastFilterAmount(element), kTolerance);
}

// Test that when an incompatible in progress compositor transition
// would be retargeted it does not incorrectly combine with a new
// transition target.
TEST_P(CSSAnimationsTest, IncompatibleRetargetedTransition) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #test { transition: filter 1s linear; }
      .saturate { filter: saturate(20%); }
      .contrast { filter: contrast(20%); }
    </style>
    <div id='test'>TEST</div>
  )HTML");
  Element* element = GetElementById("test");
  element->setAttribute(html_names::kClassAttr, AtomicString("saturate"));
  UpdateAllLifecyclePhasesForTest();
  ElementAnimations* animations = element->GetElementAnimations();
  EXPECT_EQ(1u, animations->Animations().size());
  Animation* animation = (*animations->Animations().begin()).key;

  // Start animation on compositor and advance partially.
  StartAnimationOnCompositor(animation);
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());
  AdvanceClockSeconds(0.003);

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FLOAT_EQ(1.0 * (1 - 0.003) + 0.2 * 0.003,
                  GetSaturateFilterAmount(element));

  // Now we start a contrast filter. Since it will try to combine with
  // the in progress saturate filter, and be incompatible, there should
  // be no transition and should immediately apply on the next frame.
  element->setAttribute(html_names::kClassAttr, AtomicString("contrast"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(0.2, GetContrastFilterAmount(element));
}

// Verifies that newly created/cancelled transitions are both taken into
// account when setting the flags. (The filter property is an
// arbitrarily chosen sample).
TEST_P(CSSAnimationsTest, AnimationFlags_Transitions) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #test {
        filter: contrast(20%);
        transition: filter 1s;
      }
      #test.contrast30 { filter: contrast(30%); }
      #test.unrelated { color: green; }
      #test.cancel { transition: none; }
    </style>
    <div id=test></div>
  )HTML");
  Element* element = GetElementById("test");
  EXPECT_FALSE(element->ComputedStyleRef().HasCurrentFilterAnimation());

  // Newly created transition:
  element->setAttribute(html_names::kClassAttr, AtomicString("contrast30"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(element->ComputedStyleRef().HasCurrentFilterAnimation());

  // Already running (and unmodified) transition:
  element->setAttribute(html_names::kClassAttr,
                        AtomicString("contrast30 unrelated"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(element->ComputedStyleRef().HasCurrentFilterAnimation());

  // Cancelled transition:
  element->setAttribute(html_names::kClassAttr, AtomicString("cancel"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(element->ComputedStyleRef().HasCurrentFilterAnimation());
}

// Verifies that newly created/updated CSS/JS animations are all taken into
// account when setting the flags. (The filter/opacity/transform properties are
// arbitrarily chosen samples).
TEST_P(CSSAnimationsTest, AnimationFlags_Animations) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes anim {
        from { opacity: 1; }
        to { opacity: 0; }
      }
      #test.animate { animation: anim 1s; }
      #test.newtiming { animation-duration: 2s; }
      #test.unrelated { color: green; }
      #test.cancel { animation: none; }
    </style>
    <div id=test></div>
  )HTML");
  Element* element = GetElementById("test");
  EXPECT_FALSE(element->ComputedStyleRef().HasCurrentOpacityAnimation());
  EXPECT_FALSE(element->ComputedStyleRef().HasCurrentTransformAnimation());

  // Newly created animation:
  element->setAttribute(html_names::kClassAttr, AtomicString("animate"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(element->ComputedStyleRef().HasCurrentOpacityAnimation());
  EXPECT_FALSE(element->ComputedStyleRef().HasCurrentTransformAnimation());

  // Already running (and unmodified) animation:
  element->setAttribute(html_names::kClassAttr,
                        AtomicString("animate unrelated"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(element->ComputedStyleRef().HasCurrentOpacityAnimation());
  EXPECT_FALSE(element->ComputedStyleRef().HasCurrentTransformAnimation());

  // Add a JS animation:
  auto* effect = animation_test_helpers::CreateSimpleKeyframeEffectForTest(
      element, CSSPropertyID::kTransform, "scale(1)", "scale(2)");
  GetDocument().Timeline().Play(effect);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(element->ComputedStyleRef().HasCurrentOpacityAnimation());
  EXPECT_TRUE(element->ComputedStyleRef().HasCurrentTransformAnimation());

  // Update CSS animation:
  element->setAttribute(html_names::kClassAttr,
                        AtomicString("animate newtiming"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(element->ComputedStyleRef().HasCurrentOpacityAnimation());
  EXPECT_TRUE(element->ComputedStyleRef().HasCurrentTransformAnimation());

  // Cancel CSS animation:
  element->setAttribute(html_names::kClassAttr, AtomicString("cancel"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(element->ComputedStyleRef().HasCurrentOpacityAnimation());
  EXPECT_TRUE(element->ComputedStyleRef().HasCurrentTransformAnimation());
}

// A backdrop-filter animation whose value can't change is still a current
// backdrop-filter animation, but it isn't a dynamic one, so it doesn't get a
// composited backdrop-filter effect, which would require render surfaces for
// the element and for its backdrop root.
TEST_P(CSSAnimationsTest, AnimationFlags_StaticBackdropFilter) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes from-none { from { backdrop-filter: none; } }
      @keyframes none-to-none {
        from { backdrop-filter: none; }
        to { backdrop-filter: none; }
      }
      @keyframes blur-to-blur {
        from { backdrop-filter: blur(5px); }
        to { backdrop-filter: blur(5px); }
      }
      @keyframes from-blur { from { backdrop-filter: blur(10px); } }
      #test.from-none { animation: from-none 1s; }
      #test.none-to-none { animation: none-to-none 1s; }
      #test.blur-to-blur { animation: blur-to-blur 1s; }
      #test.from-blur { animation: from-blur 1s; }
      #test.blur { backdrop-filter: blur(5px); }
    </style>
    <div id=test></div>
  )HTML");
  Element* element = GetElementById("test");
  enum class Result { kNoAnimation, kStatic, kDynamic };
  auto backdrop_filter_animation = [&](const char* classes) {
    element->setAttribute(html_names::kClassAttr, AtomicString(classes));
    UpdateAllLifecyclePhasesForTest();
    const ComputedStyle& style = element->ComputedStyleRef();
    if (!style.HasCurrentBackdropFilterAnimation()) {
      EXPECT_FALSE(style.HasCurrentDynamicBackdropFilterAnimation());
      return Result::kNoAnimation;
    }
    return style.HasCurrentDynamicBackdropFilterAnimation() ? Result::kDynamic
                                                            : Result::kStatic;
  };

  EXPECT_EQ(Result::kNoAnimation, backdrop_filter_animation(""));
  // New animations from `none` to the underlying value `none`.
  EXPECT_EQ(Result::kStatic, backdrop_filter_animation("from-none"));
  EXPECT_EQ(Result::kStatic, backdrop_filter_animation("none-to-none"));
  // An animation with the same value throughout, other than `none`.
  EXPECT_EQ(Result::kStatic, backdrop_filter_animation("blur-to-blur"));
  // An animation whose value changes.
  EXPECT_EQ(Result::kDynamic, backdrop_filter_animation("from-blur"));
  // A running animation from `none`, after the underlying value changes.
  EXPECT_EQ(Result::kStatic, backdrop_filter_animation("from-none"));
  EXPECT_EQ(Result::kDynamic, backdrop_filter_animation("from-none blur"));
  // A property found to be dynamic stays dynamic for the same keyframes, see
  // KeyframeEffectModelBase::PropertySpecificKeyframeGroup::StaticCheckResult.
  EXPECT_EQ(Result::kDynamic, backdrop_filter_animation("from-none"));

  {
    ScopedSkipCompositingStaticBackdropFilterAnimationForTest disabled(false);
    EXPECT_EQ(Result::kDynamic, backdrop_filter_animation("none-to-none"));
  }
}

// Per https://drafts.csswg.org/web-animations-1/#side-effects-section, an
// element with a current backdrop-filter animation acts as if it had
// `will-change: backdrop-filter`, which makes it a stacking context regardless
// of the animated values.
TEST_P(CSSAnimationsTest, NoneBackdropFilterAnimationIsStackingContext) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes none-to-none {
        from { backdrop-filter: none; }
        to { backdrop-filter: none; }
      }
      @keyframes from-none { from { backdrop-filter: none; } }
      #test.none-to-none { animation: none-to-none 1s; }
      #test.from-none { animation: from-none 1s; }
    </style>
    <div id=test></div>
  )HTML");
  Element* element = GetElementById("test");
  auto is_stacking_context = [&](const char* classes) {
    element->setAttribute(html_names::kClassAttr, AtomicString(classes));
    UpdateAllLifecyclePhasesForTest();
    return element->ComputedStyleRef().IsStackingContextWithoutContainment();
  };

  EXPECT_FALSE(is_stacking_context(""));
  EXPECT_TRUE(is_stacking_context("none-to-none"));
  EXPECT_FALSE(is_stacking_context(""));
  EXPECT_TRUE(is_stacking_context("from-none"));
}

// StyleRecalcContext::has_animating_ancestor disables the transition: all
// fast path for every descendant, so it must be set only while an ancestor
// actually animates, not for as long as its ElementAnimations object exists.
TEST_P(CSSAnimationsTest, AnimatingAncestorFlagFollowsRunningAnimations) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #ancestor { width: 100px; transition: width 1s linear; }
      #ancestor.wide { width: 200px; }
    </style>
    <div id="ancestor"><div id="child"></div></div>
  )HTML");
  Element* ancestor = GetElementById("ancestor");
  Element* child = GetElementById("child");
  EXPECT_FALSE(
      StyleRecalcContext::FromAncestors(*child).has_animating_ancestor);

  // A CSS transition on the ancestor.
  ancestor->setAttribute(html_names::kClassAttr, AtomicString("wide"));
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(ancestor->GetElementAnimations());
  EXPECT_TRUE(StyleRecalcContext::FromAncestors(*child).has_animating_ancestor);

  AdvanceClockSeconds(1.5);
  UpdateAllLifecyclePhasesForTest();
  // The finished transition's Animation still waits to be collected.
  EXPECT_TRUE(ancestor->GetElementAnimations());
  EXPECT_FALSE(
      StyleRecalcContext::FromAncestors(*child).has_animating_ancestor);

  // A script animation on the ancestor. A main-thread property, so that the
  // animation does not depend on a compositor start notification.
  Timing timing;
  timing.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(1);
  auto* effect = MakeGarbageCollected<KeyframeEffect>(
      ancestor,
      animation_test_helpers::CreateSimpleKeyframeEffectModelForTest(
          CSSPropertyID::kColor, "red", "blue"),
      timing);
  Animation* animation = GetDocument().Timeline().Play(effect);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(V8AnimationPlayState::Enum::kRunning,
            animation->CalculateAnimationPlayState());
  EXPECT_TRUE(StyleRecalcContext::FromAncestors(*child).has_animating_ancestor);

  AdvanceClockSeconds(2);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(V8AnimationPlayState::Enum::kFinished,
            animation->CalculateAnimationPlayState());
  EXPECT_TRUE(ancestor->GetElementAnimations());
  EXPECT_FALSE(
      StyleRecalcContext::FromAncestors(*child).has_animating_ancestor);
}

// A CSS animation that has finished is still named by the animation property,
// so CSSAnimations keeps its (finished) animation object around. That must not
// count as an active effect.
TEST_P(CSSAnimationsTest, AnimatingAncestorFlagClearsWhenCssAnimationEnds) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes color { from { color: red; } }
      #target { animation: color 100ms; color: lime; }
    </style>
    <div id="target"><div id="child"></div></div>
  )HTML");
  Element* child = GetElementById("child");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(StyleRecalcContext::FromAncestors(*child).has_animating_ancestor);

  AdvanceClockSeconds(1);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(
      StyleRecalcContext::FromAncestors(*child).has_animating_ancestor);

  // Nor does a later restyle of the ancestor bring it back.
  GetDocument().documentElement()->setAttribute(html_names::kStyleAttr,
                                                AtomicString("--x: 1"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(
      StyleRecalcContext::FromAncestors(*child).has_animating_ancestor);
}

// The animation is applied in the effect stack when its timing is updated at
// the start of the style update, before any style recalc that reads the flag,
// so an animation started since the last frame is already counted.
TEST_P(CSSAnimationsTest, AnimatingAncestorFlagSetForNewAnimationBeforeFrame) {
  SetBodyInnerHTML(R"HTML(
    <div id="ancestor"><div id="child"></div></div>
  )HTML");
  Element* ancestor = GetElementById("ancestor");
  Element* child = GetElementById("child");
  ASSERT_FALSE(
      StyleRecalcContext::FromAncestors(*child).has_animating_ancestor);

  Timing timing;
  timing.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(1);
  auto* effect = MakeGarbageCollected<KeyframeEffect>(
      ancestor,
      animation_test_helpers::CreateSimpleKeyframeEffectModelForTest(
          CSSPropertyID::kColor, "red", "blue"),
      timing);
  GetDocument().Timeline().Play(effect);
  // No frame has run; this is what getComputedStyle() would do.
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_TRUE(StyleRecalcContext::FromAncestors(*child).has_animating_ancestor);
}

// An animation that finished but fills forwards, or that is paused, still has
// an effect on the ancestor's style, so descendants keep seeing it.
TEST_P(CSSAnimationsTest, AnimatingAncestorFlagWhileEffectStillApplies) {
  SetBodyInnerHTML(R"HTML(
    <div id="ancestor"><div id="child"></div></div>
  )HTML");
  Element* ancestor = GetElementById("ancestor");
  Element* child = GetElementById("child");
  auto make_animation = [&](Timing::FillMode fill_mode) {
    Timing timing;
    timing.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(1);
    timing.fill_mode = fill_mode;
    auto* effect = MakeGarbageCollected<KeyframeEffect>(
        ancestor,
        animation_test_helpers::CreateSimpleKeyframeEffectModelForTest(
            CSSPropertyID::kColor, "red", "blue"),
        timing);
    return GetDocument().Timeline().Play(effect);
  };

  Animation* filling = make_animation(Timing::FillMode::FORWARDS);
  UpdateAllLifecyclePhasesForTest();
  AdvanceClockSeconds(2);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(V8AnimationPlayState::Enum::kFinished,
            filling->CalculateAnimationPlayState());
  EXPECT_TRUE(StyleRecalcContext::FromAncestors(*child).has_animating_ancestor);

  // Once it no longer fills, nothing applies.
  filling->cancel();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(
      StyleRecalcContext::FromAncestors(*child).has_animating_ancestor);

  Animation* paused = make_animation(Timing::FillMode::NONE);
  UpdateAllLifecyclePhasesForTest();
  paused->pause();
  UpdateAllLifecyclePhasesForTest();
  AdvanceClockSeconds(5);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(V8AnimationPlayState::Enum::kPaused,
            paused->CalculateAnimationPlayState());
  EXPECT_TRUE(StyleRecalcContext::FromAncestors(*child).has_animating_ancestor);

  // Playing it again to the end, then cancelling, both stop applying.
  paused->cancel();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(
      StyleRecalcContext::FromAncestors(*child).has_animating_ancestor);
}

// Before its start delay has elapsed an animation has no effect on the style,
// unless it fills backwards.
TEST_P(CSSAnimationsTest, AnimatingAncestorFlagFollowsStartDelay) {
  SetBodyInnerHTML(R"HTML(
    <div id="ancestor"><div id="child"></div></div>
  )HTML");
  // The first advance of the clock moves the document timeline to the platform
  // time; do that now so that the delays below are measured from the first
  // frame of each animation.
  AdvanceClockSeconds(1);
  UpdateAllLifecyclePhasesForTest();
  Element* ancestor = GetElementById("ancestor");
  Element* child = GetElementById("child");
  auto play = [&](Timing::FillMode fill_mode) {
    Timing timing;
    timing.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(1);
    timing.start_delay = Timing::Delay(ANIMATION_TIME_DELTA_FROM_SECONDS(2));
    timing.fill_mode = fill_mode;
    auto* effect = MakeGarbageCollected<KeyframeEffect>(
        ancestor,
        animation_test_helpers::CreateSimpleKeyframeEffectModelForTest(
            CSSPropertyID::kColor, "red", "blue"),
        timing);
    return GetDocument().Timeline().Play(effect);
  };

  Animation* delayed = play(Timing::FillMode::NONE);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(
      StyleRecalcContext::FromAncestors(*child).has_animating_ancestor);
  AdvanceClockSeconds(2.5);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(StyleRecalcContext::FromAncestors(*child).has_animating_ancestor);
  AdvanceClockSeconds(2);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(
      StyleRecalcContext::FromAncestors(*child).has_animating_ancestor);
  delayed->cancel();

  Animation* backfilled = play(Timing::FillMode::BACKWARDS);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(StyleRecalcContext::FromAncestors(*child).has_animating_ancestor);
  backfilled->cancel();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(
      StyleRecalcContext::FromAncestors(*child).has_animating_ancestor);
}

// Only the ancestors of an element count: any of them, across a shadow
// boundary too, but not the element itself and not its siblings.
TEST_P(CSSAnimationsTest, AnimatingAncestorFlagOnlyForAncestors) {
  SetBodyInnerHTML(R"HTML(
    <div id="grandparent">
      <div id="parent"><div id="child"></div></div>
      <div id="sibling"></div>
    </div>
    <div id="host"></div>
  )HTML");
  Element* grandparent = GetElementById("grandparent");
  Element* parent = GetElementById("parent");
  Element* child = GetElementById("child");
  Element* sibling = GetElementById("sibling");
  Element* host = GetElementById("host");
  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes("<div id='in_shadow'></div>");
  Element* in_shadow = shadow_root.getElementById(AtomicString("in_shadow"));
  UpdateAllLifecyclePhasesForTest();

  auto animate = [&](Element* element) {
    Timing timing;
    timing.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(1);
    auto* effect = MakeGarbageCollected<KeyframeEffect>(
        element,
        animation_test_helpers::CreateSimpleKeyframeEffectModelForTest(
            CSSPropertyID::kColor, "red", "blue"),
        timing);
    return GetDocument().Timeline().Play(effect);
  };
  auto flag = [](Element* element) {
    return StyleRecalcContext::FromAncestors(*element).has_animating_ancestor;
  };

  // Not the element itself, nor a sibling.
  Animation* on_child = animate(child);
  Animation* on_sibling = animate(sibling);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(flag(child));
  EXPECT_FALSE(flag(parent));
  EXPECT_FALSE(flag(in_shadow));
  on_child->cancel();
  on_sibling->cancel();

  // A grandparent counts for its descendants.
  Animation* on_grandparent = animate(grandparent);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(flag(parent));
  EXPECT_TRUE(flag(child));
  EXPECT_TRUE(flag(sibling));
  EXPECT_FALSE(flag(grandparent));
  EXPECT_FALSE(flag(in_shadow));
  on_grandparent->cancel();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(flag(child));

  // A shadow host counts for the content of its shadow tree.
  Animation* on_host = animate(host);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(flag(in_shadow));
  EXPECT_FALSE(flag(child));
  on_host->cancel();
}

namespace {

bool OpacityFlag(const ComputedStyle& style) {
  return style.HasCurrentOpacityAnimation();
}
bool TransformFlag(const ComputedStyle& style) {
  return style.HasCurrentTransformAnimation();
}
bool ScaleFlag(const ComputedStyle& style) {
  return style.HasCurrentScaleAnimation();
}
bool RotateFlag(const ComputedStyle& style) {
  return style.HasCurrentRotateAnimation();
}
bool TranslateFlag(const ComputedStyle& style) {
  return style.HasCurrentTranslateAnimation();
}
bool FilterFlag(const ComputedStyle& style) {
  return style.HasCurrentFilterAnimation();
}
bool BackdropFilterFlag(const ComputedStyle& style) {
  return style.HasCurrentBackdropFilterAnimation();
}
bool BackgroundColorFlag(const ComputedStyle& style) {
  return style.HasCurrentBackgroundColorAnimation();
}

bool CompositedOpacityFlag(const ComputedStyle& style) {
  return style.IsRunningOpacityAnimationOnCompositor();
}
bool CompositedTransformFlag(const ComputedStyle& style) {
  return style.IsRunningTransformAnimationOnCompositor();
}
bool CompositedScaleFlag(const ComputedStyle& style) {
  return style.IsRunningScaleAnimationOnCompositor();
}
bool CompositedRotateFlag(const ComputedStyle& style) {
  return style.IsRunningRotateAnimationOnCompositor();
}
bool CompositedTranslateFlag(const ComputedStyle& style) {
  return style.IsRunningTranslateAnimationOnCompositor();
}
bool CompositedFilterFlag(const ComputedStyle& style) {
  return style.IsRunningFilterAnimationOnCompositor();
}
bool CompositedBackdropFilterFlag(const ComputedStyle& style) {
  return style.IsRunningBackdropFilterAnimationOnCompositor();
}

using FlagFunction = bool (*)(const ComputedStyle&);

struct FlagData {
  const char* property;
  const char* before;
  const char* after;
  FlagFunction get_flag;
};

FlagData flag_data[] = {
    {"opacity", "0", "1", OpacityFlag},
    {"transform", "scale(1)", "scale(2)", TransformFlag},
    {"rotate", "10deg", "20deg", RotateFlag},
    {"scale", "1", "2", ScaleFlag},
    {"translate", "10px", "20px", TranslateFlag},
    {"filter", "contrast(10%)", "contrast(20%)", FilterFlag},
    {"backdrop-filter", "blur(10px)", "blur(20px)", BackdropFilterFlag},
    {"background-color", "red", "blue", BackgroundColorFlag},
};

FlagData compositor_flag_data[] = {
    {"opacity", "0", "1", CompositedOpacityFlag},
    {"transform", "scale(1)", "scale(2)", CompositedTransformFlag},
    {"scale", "1", "2", CompositedScaleFlag},
    {"rotate", "45deg", "90deg", CompositedRotateFlag},
    {"translate", "10px 0px", "10px 20px", CompositedTranslateFlag},
    {"filter", "contrast(10%)", "contrast(20%)", CompositedFilterFlag},
    {"backdrop-filter", "blur(10px)", "blur(20px)",
     CompositedBackdropFilterFlag},
};

String GenerateTransitionHTMLFrom(const FlagData& data) {
  const char* property = data.property;
  const char* before = data.before;
  const char* after = data.after;

  StringBuilder builder;
  builder.Append("<style>");
  FormatTo(builder, "#test {{ transition:{} 1s; }}", property);
  FormatTo(builder, "#test.before {{ {}:{}; }}", property, before);
  FormatTo(builder, "#test.after {{ {}:{}; }}", property, after);
  builder.Append("</style>");
  builder.Append("<div id=test class=before>Test</div>");
  return builder.ReleaseString();
}

String GenerateCSSAnimationHTMLFrom(const FlagData& data) {
  const char* property = data.property;
  const char* before = data.before;
  const char* after = data.after;

  StringBuilder builder;
  builder.Append("<style>");
  builder.Append("@keyframes anim {");
  FormatTo(builder, "from {{ {}:{}; }}", property, before);
  FormatTo(builder, "to {{ {}:{}; }}", property, after);
  builder.Append("}");
  builder.Append("#test.after { animation:anim 1s; }");
  builder.Append("</style>");
  builder.Append("<div id=test>Test</div>");
  return builder.ReleaseString();
}

}  // namespace

// Verify that HasCurrent*Animation flags are set for transitions.
TEST_P(CSSAnimationsTest, AllAnimationFlags_Transitions) {
  for (FlagData data : flag_data) {
    String html = GenerateTransitionHTMLFrom(data);
    SCOPED_TRACE(html);

    SetBodyInnerHTML(html);
    Element* element = GetElementById("test");
    ASSERT_TRUE(element);
    EXPECT_FALSE(data.get_flag(element->ComputedStyleRef()));

    element->setAttribute(html_names::kClassAttr, AtomicString("after"));
    UpdateAllLifecyclePhasesForTest();
    EXPECT_TRUE(data.get_flag(element->ComputedStyleRef()));
  }
}

// Verify that IsRunning*AnimationOnCompositor flags are set for transitions.
TEST_P(CSSAnimationsTest, AllAnimationFlags_Transitions_Compositor) {
  for (FlagData data : compositor_flag_data) {
    String html = GenerateTransitionHTMLFrom(data);
    SCOPED_TRACE(html);

    SetBodyInnerHTML(html);
    Element* element = GetElementById("test");
    ASSERT_TRUE(element);
    EXPECT_FALSE(data.get_flag(element->ComputedStyleRef()));

    element->setAttribute(html_names::kClassAttr, AtomicString("after"));
    UpdateAllLifecyclePhasesForTest();
    EXPECT_FALSE(data.get_flag(element->ComputedStyleRef()));

    ElementAnimations* animations = element->GetElementAnimations();
    ASSERT_EQ(1u, animations->Animations().size());
    Animation* animation = (*animations->Animations().begin()).key;
    StartAnimationOnCompositor(animation);
    AdvanceClockSeconds(0.1);
    UpdateAllLifecyclePhasesForTest();
    EXPECT_TRUE(data.get_flag(element->ComputedStyleRef()));
  }
}

// Verify that HasCurrent*Animation flags are set for CSS animations.
TEST_P(CSSAnimationsTest, AllAnimationFlags_CSSAnimations) {
  for (FlagData data : flag_data) {
    String html = GenerateCSSAnimationHTMLFrom(data);
    SCOPED_TRACE(html);

    SetBodyInnerHTML(html);
    Element* element = GetElementById("test");
    ASSERT_TRUE(element);
    EXPECT_FALSE(data.get_flag(element->ComputedStyleRef()));

    element->setAttribute(html_names::kClassAttr, AtomicString("after"));
    UpdateAllLifecyclePhasesForTest();
    EXPECT_TRUE(data.get_flag(element->ComputedStyleRef()));
  }
}

// Verify that IsRunning*AnimationOnCompositor flags are set for CSS animations.
TEST_P(CSSAnimationsTest, AllAnimationFlags_CSSAnimations_Compositor) {
  for (FlagData data : compositor_flag_data) {
    String html = GenerateCSSAnimationHTMLFrom(data);
    SCOPED_TRACE(html);

    SetBodyInnerHTML(html);
    Element* element = GetElementById("test");
    ASSERT_TRUE(element);
    EXPECT_FALSE(data.get_flag(element->ComputedStyleRef()));

    element->setAttribute(html_names::kClassAttr, AtomicString("after"));
    UpdateAllLifecyclePhasesForTest();
    EXPECT_FALSE(data.get_flag(element->ComputedStyleRef()));

    ElementAnimations* animations = element->GetElementAnimations();
    ASSERT_EQ(1u, animations->Animations().size());
    Animation* animation = (*animations->Animations().begin()).key;
    StartAnimationOnCompositor(animation);
    AdvanceClockSeconds(0.1);
    UpdateAllLifecyclePhasesForTest();
    EXPECT_TRUE(data.get_flag(element->ComputedStyleRef()));
  }
}

// Verify that HasCurrent*Animation flags are set for JS animations.
TEST_P(CSSAnimationsTest, AllAnimationFlags_JSAnimations) {
  for (FlagData data : flag_data) {
    SCOPED_TRACE(data.property);

    SetBodyInnerHTML("<div id=test>Test</div>");
    Element* element = GetElementById("test");
    ASSERT_TRUE(element);
    EXPECT_FALSE(data.get_flag(element->ComputedStyleRef()));

    CSSPropertyID property_id =
        CssPropertyID(GetDocument().GetExecutionContext(), data.property);
    ASSERT_TRUE(IsValidCSSPropertyID(property_id));
    auto* effect = animation_test_helpers::CreateSimpleKeyframeEffectForTest(
        element, property_id, data.before, data.after);
    GetDocument().Timeline().Play(effect);

    UpdateAllLifecyclePhasesForTest();
    EXPECT_TRUE(data.get_flag(element->ComputedStyleRef()));
  }
}

// Verify that IsRunning*AnimationOnCompositor flags are set for JS animations.
TEST_P(CSSAnimationsTest, AllAnimationFlags_JSAnimations_Compositor) {
  for (FlagData data : compositor_flag_data) {
    SCOPED_TRACE(data.property);

    SetBodyInnerHTML("<div id=test>Test</div>");
    Element* element = GetElementById("test");
    ASSERT_TRUE(element);
    EXPECT_FALSE(data.get_flag(element->ComputedStyleRef()));

    CSSPropertyID property_id =
        CssPropertyID(GetDocument().GetExecutionContext(), data.property);
    ASSERT_TRUE(IsValidCSSPropertyID(property_id));
    auto* effect = animation_test_helpers::CreateSimpleKeyframeEffectForTest(
        element, property_id, data.before, data.after);
    Animation* animation = GetDocument().Timeline().Play(effect);
    UpdateAllLifecyclePhasesForTest();
    EXPECT_FALSE(data.get_flag(element->ComputedStyleRef()));

    StartAnimationOnCompositor(animation);
    AdvanceClockSeconds(0.1);
    UpdateAllLifecyclePhasesForTest();
    EXPECT_TRUE(data.get_flag(element->ComputedStyleRef()));
  }
}

TEST_P(CSSAnimationsTest, CompositedAnimationUpdateCausesPaintInvalidation) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes anim {
        from { background-color: green; }
        to { background-color: red; }
      }
      #test { background-color: black; }
      #test.animate { animation: anim 1s; }
      #test.newtiming { animation-duration: 2s; }
      #test.unrelated { --unrelated:1; }
    </style>
    <div id=test>Test</div>
  )HTML");

  Element* element = GetElementById("test");
  LayoutObject* lo = element->GetLayoutObject();
  ASSERT_TRUE(element);

  // Not animating yet:
  EXPECT_FALSE(
      element->ComputedStyleRef().HasCurrentBackgroundColorAnimation());

  // Newly created CSS animation:
  element->classList().Add(AtomicString("animate"));
  GetDocument().View()->UpdateLifecycleToCompositingInputsClean(
      DocumentUpdateReason::kTest);
  EXPECT_TRUE(lo->ShouldDoFullPaintInvalidation());
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(element->ComputedStyleRef().HasCurrentBackgroundColorAnimation());
  // Do an unrelated change to clear the flag.
  element->classList().toggle(AtomicString("unrelated"), ASSERT_NO_EXCEPTION);
  GetDocument().View()->UpdateLifecycleToCompositingInputsClean(
      DocumentUpdateReason::kTest);
  EXPECT_FALSE(lo->ShouldDoFullPaintInvalidation());
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(element->ComputedStyleRef().HasCurrentBackgroundColorAnimation());

  // Updated CSS animation:
  element->classList().Add(AtomicString("newtiming"));
  GetDocument().View()->UpdateLifecycleToCompositingInputsClean(
      DocumentUpdateReason::kTest);
  EXPECT_TRUE(lo->ShouldDoFullPaintInvalidation());
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(element->ComputedStyleRef().HasCurrentBackgroundColorAnimation());

  // Do an unrelated change to clear the flag.
  element->classList().toggle(AtomicString("unrelated"), ASSERT_NO_EXCEPTION);
  GetDocument().View()->UpdateLifecycleToCompositingInputsClean(
      DocumentUpdateReason::kTest);
  EXPECT_FALSE(lo->ShouldDoFullPaintInvalidation());
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(element->ComputedStyleRef().HasCurrentBackgroundColorAnimation());

  // Modify the animation outside of a style resolve:
  ElementAnimations* animations = element->GetElementAnimations();
  ASSERT_EQ(1u, animations->Animations().size());
  Animation* animation = (*animations->Animations().begin()).key;
  animation->setStartTime(MakeGarbageCollected<V8CSSNumberish>(0.5),
                          ASSERT_NO_EXCEPTION);
  EXPECT_TRUE(animation->CompositorPending());
  GetDocument().View()->UpdateLifecycleToCompositingInputsClean(
      DocumentUpdateReason::kTest);
  EXPECT_TRUE(lo->ShouldDoFullPaintInvalidation());
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(element->ComputedStyleRef().HasCurrentBackgroundColorAnimation());
  EXPECT_FALSE(animation->CompositorPending());

  // Do an unrelated change to clear the flag.
  element->classList().toggle(AtomicString("unrelated"), ASSERT_NO_EXCEPTION);
  GetDocument().View()->UpdateLifecycleToCompositingInputsClean(
      DocumentUpdateReason::kTest);
  EXPECT_FALSE(lo->ShouldDoFullPaintInvalidation());
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(element->ComputedStyleRef().HasCurrentBackgroundColorAnimation());
}

TEST_P(CSSAnimationsTest, UpdateAnimationFlags_AnimatingElement) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes anim {
        from { transform: scale(1); }
        to { transform: scale(2); }
      }
      #test {
        animation: anim 1s linear;
      }
      #test::before {
        content: "A";
        /* Ensure that we don't early-out in StyleResolver::
           ApplyAnimatedStyle */
        animation: unknown 1s linear;
      }
    </style>
    <div id=test>Test</div>
  )HTML");

  Element* element = GetElementById("test");
  ASSERT_TRUE(element);

  Element* before = element->GetPseudoElement(kPseudoIdBefore);
  ASSERT_TRUE(before);

  // The originating element should be marked having a current transform
  // animation ...
  EXPECT_TRUE(element->ComputedStyleRef().HasCurrentTransformAnimation());

  // ... but the pseudo-element should not.
  EXPECT_FALSE(before->ComputedStyleRef().HasCurrentTransformAnimation());
}

// Properties stored as pointers must compare by value for transitions. Two
// resolves of the same declarations give distinct objects.
TEST_P(CSSAnimationsTest, PointerValuedPropertiesCompareByValue) {
  SetBodyInnerHTML(R"HTML(
    <style>
      div {
        scrollbar-color: red blue;
        quotes: "<" ">";
        marker-start: url(#m);
        marker-mid: url(#m);
        marker-end: url(#m);
        list-style-type: square;
        view-transition-name: vt;
        view-transition-class: cls;
        font-feature-settings: "liga" 0;
        font-variant-alternates: historical-forms;
      }
    </style>
    <div id="a"></div>
    <div id="b"></div>
  )HTML");
  const ComputedStyle& a = GetElementById("a")->ComputedStyleRef();
  const ComputedStyle& b = GetElementById("b")->ComputedStyleRef();
  ASSERT_TRUE(a.ScrollbarColor());
  EXPECT_NE(a.ScrollbarColor(), b.ScrollbarColor());
  for (CSSPropertyID id :
       {CSSPropertyID::kScrollbarColor, CSSPropertyID::kQuotes,
        CSSPropertyID::kMarkerStart, CSSPropertyID::kMarkerMid,
        CSSPropertyID::kMarkerEnd, CSSPropertyID::kListStyleType,
        CSSPropertyID::kViewTransitionName, CSSPropertyID::kViewTransitionClass,
        CSSPropertyID::kFontFeatureSettings,
        CSSPropertyID::kFontVariantAlternates}) {
    EXPECT_TRUE(CSSPropertyEquality::PropertiesEqual(
        PropertyHandle(CSSProperty::Get(id)), a, b))
        << CSSProperty::Get(id).GetPropertyNameString();
  }
}

// Values that are equal to the initial value must compare equal to it, also
// when they come from an author declaration.
TEST_P(CSSAnimationsTest, DeclaredInitialValuesCompareEqualToInitial) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #declared {
        list-style-type: disc;
        font: 16px sans-serif;  /* Sets font-feature-settings: normal. */
      }
      #initial { font-size: 16px; font-family: sans-serif; }
    </style>
    <div id="declared"></div>
    <div id="initial"></div>
  )HTML");
  const ComputedStyle& declared =
      GetElementById("declared")->ComputedStyleRef();
  const ComputedStyle& initial = GetElementById("initial")->ComputedStyleRef();
  for (CSSPropertyID id :
       {CSSPropertyID::kListStyleType, CSSPropertyID::kFontFeatureSettings}) {
    EXPECT_TRUE(CSSPropertyEquality::PropertiesEqual(
        PropertyHandle(CSSProperty::Get(id)), declared, initial))
        << CSSProperty::Get(id).GetPropertyNameString();
  }
}

TEST_P(CSSAnimationsTest, CSSTransitionBlockedByAnimationUseCounter) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes anim {
        from { z-index: 10; }
        to { z-index: 20; }
      }
      #test {
        z-index: 0;
        transition: z-index 100s steps(2, start);
      }
      #test.animate {
        animation: anim 100s steps(2, start);
      }
      #test.change {
        z-index: 100;
      }
    </style>
    <div id=test class=animate>Test</div>
  )HTML");

  Element* element = GetElementById("test");
  ASSERT_TRUE(element);

  // Verify that we see animation effects.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(15, element->ComputedStyleRef().ZIndex());
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSTransitionBlockedByAnimation));

  // Attempt to trigger transition. This should not work, because there's a
  // current animation on the same property.
  element->classList().Add(AtomicString("change"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(15, element->ComputedStyleRef().ZIndex());
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSTransitionBlockedByAnimation));

  // Remove animation and attempt to trigger transition at the same time.
  // Transition should still not trigger because of
  // |previous_active_interpolations_for_animations_|.
  ClearUseCounter(WebFeature::kCSSTransitionBlockedByAnimation);
  element->classList().Remove(AtomicString("animate"));
  element->classList().Remove(AtomicString("change"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(0, element->ComputedStyleRef().ZIndex());
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSTransitionBlockedByAnimation));

  // Finally trigger the transition.
  ClearUseCounter(WebFeature::kCSSTransitionBlockedByAnimation);
  element->classList().Add(AtomicString("change"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(50, element->ComputedStyleRef().ZIndex());
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSTransitionBlockedByAnimation));
}

// The following group of tests verify that composited CSS animations are
// well behaved when updated via the web-animations API. Verifies that changes
// are synced with the compositor.

class CSSAnimationsCompositorSyncTest : public CSSAnimationsTest {
 public:
  CSSAnimationsCompositorSyncTest() = default;
  explicit CSSAnimationsCompositorSyncTest(bool auto_start)
      : auto_start_(auto_start) {}

  void SetUp() override {
    CSSAnimationsTest::SetUp();
    CreateOpacityAnimation();
  }
  void TearDown() override {
    element_ = nullptr;
    CSSAnimationsTest::TearDown();
  }

  // Creates a composited animation for opacity, and advances to the midpoint
  // of the animation. Verifies that the state of the animation is in sync
  // between the main thread and compositor.
  void CreateOpacityAnimation() {
    SetBodyInnerHTML(R"HTML(
      <style>
        #test { transition: opacity linear 1s; }
        .fade { opacity: 0; }
      </style>
      <div id='test'>TEST</div>
    )HTML");

    element_ = GetElementById("test");
    UpdateAllLifecyclePhasesForTest();
    ElementAnimations* animations = element_->GetElementAnimations();
    EXPECT_FALSE(animations);

    element_->setAttribute(html_names::kClassAttr, AtomicString("fade"));
    UpdateAllLifecyclePhasesForTest();

    if (!auto_start_) {
      return;
    }

    SyncAnimationOnCompositor(/*needs_start_time*/ true);

    Animation* animation = GetAnimation();
    EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());
    VerifyCompositorStartTime(TimelineTime().since_origin().InMillisecondsF());
    VerifyCompositorPlaybackRate(1.0);
    VerifyCompositorHoldTime(std::nullopt);
    VerifyCompositorIterationTime(0);
    int compositor_group = animation->CompositorGroup();

    AdvanceClockSeconds(0.5);
    UpdateAllLifecyclePhasesForTest();
    EXPECT_NEAR(0.5, element_->GetComputedStyle()->Opacity(), kTolerance);
    EXPECT_EQ(compositor_group, animation->CompositorGroup());
    VerifyCompositorStartTime(TimelineTime().since_origin().InMillisecondsF() -
                              500);
    VerifyCompositorPlaybackRate(1.0);
    VerifyCompositorHoldTime(std::nullopt);
    VerifyCompositorIterationTime(500);
    VerifyCompositorOpacity(0.5);
  }

  Animation* GetAnimation() {
    // Note that the animations are stored as weak references and we cannot
    // persist the reference.
    ElementAnimations* element_animations = element_->GetElementAnimations();
    EXPECT_EQ(1u, element_animations->Animations().size());
    return (*element_animations->Animations().begin()).key.Get();
  }

  void NotifyStartTime() {
    Animation* animation = GetAnimation();
    cc::KeyframeModel* keyframe_model = GetCompositorKeyframeForOpacity();
    base::TimeTicks start_time = keyframe_model->start_time();
    static_cast<CompositorAnimationDelegate*>(animation)
        ->NotifyAnimationStarted(start_time.since_origin(),
                                 animation->CompositorGroup());
  }

  void SyncAnimationOnCompositor(bool needs_start_time) {
    // Verifies that the compositor animation requires a synchronization on the
    // start time.
    cc::KeyframeModel* keyframe_model = GetCompositorKeyframeForOpacity();
    EXPECT_EQ(needs_start_time, !keyframe_model->has_set_start_time());
    EXPECT_TRUE(keyframe_model->needs_synchronized_start_time());

    // Set the opacity keyframe model into a running state and sync with
    // blink::Animation.
    base::TimeTicks timeline_time = TimelineTime();
    keyframe_model->SetRunState(cc::KeyframeModel::RUNNING);
    keyframe_model->set_needs_synchronized_start_time(false);
    if (needs_start_time) {
      keyframe_model->UnpauseForTesting(timeline_time);
    }
    NotifyStartTime();
  }

  cc::KeyframeModel* GetCompositorKeyframeForOpacity() {
    cc::Animation* cc_animation =
        GetAnimation()->GetCompositorAnimation()->CcAnimation();
    return cc_animation->GetKeyframeModel(cc::TargetProperty::OPACITY);
  }

  void VerifyCompositorPlaybackRate(double expected_value) {
    cc::KeyframeModel* keyframe_model = GetCompositorKeyframeForOpacity();
    EXPECT_NEAR(expected_value, keyframe_model->playback_rate(), kTolerance);
  }

  void VerifyCompositorHoldTime(std::optional<double> expected_value) {
    cc::KeyframeModel* keyframe_model = GetCompositorKeyframeForOpacity();
    EXPECT_EQ(expected_value.has_value(),
              keyframe_model->hold_time().has_value());
    if (expected_value.has_value()) {
      EXPECT_NEAR(expected_value.value(),
                  keyframe_model->hold_time()->InMillisecondsF(),
                  kTimeToleranceMilliseconds);
    }
  }

  void VerifyCompositorStartTime(double expected_value) {
    cc::KeyframeModel* keyframe_model = GetCompositorKeyframeForOpacity();
    EXPECT_NEAR(expected_value,
                keyframe_model->start_time().since_origin().InMillisecondsF(),
                kTimeToleranceMilliseconds);
  }

  base::TimeDelta CompositorIterationTime() {
    cc::KeyframeModel* keyframe_model = GetCompositorKeyframeForOpacity();
    return keyframe_model->TrimTimeToCurrentIteration(TimelineTime());
  }

  void VerifyCompositorIterationTime(double expected_value) {
    base::TimeDelta iteration_time = CompositorIterationTime();
    EXPECT_NEAR(expected_value, iteration_time.InMillisecondsF(),
                kTimeToleranceMilliseconds);
  }

  void VerifyCompositorOpacity(double expected_value) {
    cc::KeyframeModel* keyframe_model = GetCompositorKeyframeForOpacity();
    base::TimeDelta iteration_time = CompositorIterationTime();
    const gfx::FloatAnimationCurve* opacity_curve =
        gfx::FloatAnimationCurve::ToFloatAnimationCurve(
            keyframe_model->curve());
    EXPECT_NEAR(expected_value,
                opacity_curve->GetTransformedValue(
                    iteration_time, gfx::TimingFunction::LimitDirection::RIGHT),
                kTolerance);
  }

  Persistent<Element> element_;
  bool auto_start_ = true;
};

class CSSAnimationsCompositorStartTest
    : public CSSAnimationsCompositorSyncTest {
 public:
  CSSAnimationsCompositorStartTest() : CSSAnimationsCompositorSyncTest(false) {}
};

INSTANTIATE_PAINT_TEST_SUITE_P(CSSAnimationsCompositorSyncTest);

// Verifies that cancel is immediately reflected in style update despite being
// deferred on the compositor until PreCommit.
TEST_P(CSSAnimationsCompositorSyncTest, AsyncCancel) {
  Animation* animation = GetAnimation();
  EXPECT_TRUE(
      element_->GetComputedStyle()->IsRunningOpacityAnimationOnCompositor());
  animation->cancel();
  GetDocument().View()->UpdateLifecycleToLayoutClean(
      DocumentUpdateReason::kTest);
  EXPECT_FALSE(animation->HasActiveAnimationsOnCompositor());
  EXPECT_FALSE(
      element_->GetComputedStyle()->IsRunningOpacityAnimationOnCompositor());
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(animation->HasActiveAnimationsOnCompositor());
}

// Verifies that changes to the playback rate are synced with the compositor.
TEST_P(CSSAnimationsCompositorSyncTest, UpdatePlaybackRate) {
  Animation* animation = GetAnimation();
  int compositor_group = animation->CompositorGroup();

  animation->updatePlaybackRate(0.5, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();

  // Compositor animation needs to restart and will have a new compositor group.
  int post_update_compositor_group = animation->CompositorGroup();
  EXPECT_NE(compositor_group, post_update_compositor_group);
  SyncAnimationOnCompositor(/*needs_start_time*/ true);

  // No jump in opacity after changing the playback rate.
  EXPECT_NEAR(0.5, element_->GetComputedStyle()->Opacity(), kTolerance);
  VerifyCompositorPlaybackRate(0.5);
  // The hold time tells the compositor where to seek into the animation.
  VerifyCompositorHoldTime(std::nullopt);
  // Start time must have been reset. To preserve the current time with respect
  // to the new (halved) playback rate, the start time is pushed back by double
  // the current time.
  VerifyCompositorStartTime(TimelineTime().since_origin().InMillisecondsF() -
                            1000);
  VerifyCompositorIterationTime(500);
  VerifyCompositorOpacity(0.5);

  // Advances the clock, and ensures that the compositor animation is not
  // restarted and that it remains in sync.
  AdvanceClockSeconds(0.5);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_NEAR(0.25, element_->GetComputedStyle()->Opacity(), kTolerance);
  EXPECT_EQ(post_update_compositor_group, animation->CompositorGroup());
  VerifyCompositorHoldTime(std::nullopt);
  VerifyCompositorStartTime(TimelineTime().since_origin().InMillisecondsF() -
                            1500);
  VerifyCompositorIterationTime(750);
  VerifyCompositorOpacity(0.25);
}

// Verifies that reversing an animation is synced with the compositor.
TEST_P(CSSAnimationsCompositorSyncTest, Reverse) {
  Animation* animation = GetAnimation();
  int compositor_group = animation->CompositorGroup();

  animation->reverse(ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  // Verify update in web-animation API.
  EXPECT_NEAR(-1, animation->playbackRate(), kTolerance);

  // Verify there is no jump in opacity after changing the play direction
  EXPECT_NEAR(0.5, element_->GetComputedStyle()->Opacity(), kTolerance);

  // Compositor animation needs to restart and will have a new compositor group.
  int post_update_compositor_group = animation->CompositorGroup();
  EXPECT_NE(compositor_group, post_update_compositor_group);
  SyncAnimationOnCompositor(/*needs_start_time*/ true);

  // Verify updates to cc Keyframe model.
  // Start time must have been reset.
  VerifyCompositorStartTime(TimelineTime().since_origin().InMillisecondsF() +
                            500);
  VerifyCompositorPlaybackRate(-1.0);
  VerifyCompositorHoldTime(std::nullopt);
  VerifyCompositorIterationTime(500);
  VerifyCompositorOpacity(0.5);

  // Advances the clock, and ensures that the compositor animation is not
  // restarted and that it remains in sync.
  AdvanceClockSeconds(0.25);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_NEAR(0.75, element_->GetComputedStyle()->Opacity(), kTolerance);
  EXPECT_EQ(post_update_compositor_group, animation->CompositorGroup());
  VerifyCompositorStartTime(TimelineTime().since_origin().InMillisecondsF() +
                            250);
  VerifyCompositorIterationTime(250);
  VerifyCompositorOpacity(0.75);
}

// Verifies that setting the start time on a running animation restarts the
// compositor animation in sync with blink.
TEST_P(CSSAnimationsCompositorSyncTest, SetStartTime) {
  Animation* animation = GetAnimation();
  int compositor_group = animation->CompositorGroup();

  V8CSSNumberish* start_time = animation->startTime();
  V8CSSNumberish* current_time = animation->currentTime();

  // Partially rewind the animation via setStartTime.
  V8CSSNumberish* new_start_time = MakeGarbageCollected<V8CSSNumberish>(
      start_time->GetAsDouble() + (current_time->GetAsDouble() / 2));

  animation->setStartTime(new_start_time, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();

  // Verify blink updates.
  current_time = animation->currentTime();
  EXPECT_TRUE(current_time->IsDouble());
  EXPECT_NEAR(250, current_time->GetAsDouble(), kTimeToleranceMilliseconds);
  EXPECT_NEAR(0.75, element_->GetComputedStyle()->Opacity(), kTolerance);

  // Compositor animation needs to restart and will have a new compositor group.
  int post_update_compositor_group = animation->CompositorGroup();
  EXPECT_NE(compositor_group, post_update_compositor_group);
  SyncAnimationOnCompositor(/*needs_start_time*/ false);

  // Verify updates to cc Keyframe model.
  VerifyCompositorStartTime(new_start_time->GetAsDouble());
  VerifyCompositorPlaybackRate(1.0);
  VerifyCompositorHoldTime(std::nullopt);
  VerifyCompositorIterationTime(250);
  VerifyCompositorOpacity(0.75);

  // Advances the clock, and ensures that the compositor animation is not
  // restarted and that it remains in sync.
  AdvanceClockSeconds(0.25);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_NEAR(0.5, element_->GetComputedStyle()->Opacity(), kTolerance);
  EXPECT_EQ(post_update_compositor_group, animation->CompositorGroup());
  VerifyCompositorStartTime(new_start_time->GetAsDouble());
  VerifyCompositorIterationTime(500);
  VerifyCompositorOpacity(0.5);
}

// Verifies that setting the current time on a running animation restarts the
// compositor animation in sync with blink.
TEST_P(CSSAnimationsCompositorSyncTest, SetCurrentTime) {
  Animation* animation = GetAnimation();
  int compositor_group = animation->CompositorGroup();

  // Advance current time.
  animation->setCurrentTime(MakeGarbageCollected<V8CSSNumberish>(750),
                            ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();

  // Verify blink updates.
  V8CSSNumberish* current_time = animation->currentTime();
  EXPECT_TRUE(current_time->IsDouble());
  EXPECT_NEAR(750, current_time->GetAsDouble(), kTimeToleranceMilliseconds);
  EXPECT_NEAR(0.25, element_->GetComputedStyle()->Opacity(), kTolerance);

  // Compositor animation needs to restart and will have a new compositor group.
  int post_update_compositor_group = animation->CompositorGroup();
  EXPECT_NE(compositor_group, post_update_compositor_group);
  SyncAnimationOnCompositor(/*needs_start_time*/ false);

  // Verify updates to cc Keyframe model.
  // Start time should be set to the recalculated value.
  VerifyCompositorStartTime(animation->startTime()->GetAsDouble());
  VerifyCompositorPlaybackRate(1.0);
  VerifyCompositorHoldTime(std::nullopt);
  VerifyCompositorIterationTime(750);
  VerifyCompositorOpacity(0.25);

  // Advances the clock, and ensures that the compositor animation is not
  // restarted and that it remains in sync.
  AdvanceClockSeconds(0.2);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_NEAR(0.05, element_->GetComputedStyle()->Opacity(), kTolerance);
  EXPECT_EQ(post_update_compositor_group, animation->CompositorGroup());
  VerifyCompositorIterationTime(950);
  VerifyCompositorOpacity(0.05);
}

TEST_P(CSSAnimationsCompositorSyncTest, PendingCancel) {
  Animation* animation = GetAnimation();
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());
  animation->cancel();
  // Cancel is still pending. We avoid stopping on the compositor until commit
  // to prevent blocking on a protected sequence longer than necessary.
  EXPECT_FALSE(animation->HasActiveAnimationsOnCompositor());
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(animation->HasActiveAnimationsOnCompositor());
}

TEST_P(CSSAnimationsCompositorSyncTest, CancelThenPlay) {
  Animation* animation = GetAnimation();
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());
  animation->cancel();
  animation->play();
  EXPECT_FALSE(animation->HasActiveAnimationsOnCompositor());
  UpdateAllLifecyclePhasesForTest();
  SyncAnimationOnCompositor(/*needs_start_time*/ true);
  // Animation is rewound to the start.
  VerifyCompositorOpacity(1.0);
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());
}

TEST_P(CSSAnimationsCompositorSyncTest, PauseSetCurrentTimePlay) {
  // Opacity changes linearly from 1 to 0 over 1 second. The setup leaves the
  // animation at the midpoint.
  Animation* animation = GetAnimation();

  // Advances the clock, and ensures that the compositor animation is not
  // restarted and that it remains in sync.
  AdvanceClockSeconds(0.2);
  UpdateAllLifecyclePhasesForTest();
  VerifyCompositorOpacity(0.3);

  animation->pause();
  // Advance current time.
  animation->setCurrentTime(MakeGarbageCollected<V8CSSNumberish>(750),
                            ASSERT_NO_EXCEPTION);
  animation->play();
  UpdateAllLifecyclePhasesForTest();
  SyncAnimationOnCompositor(/*needs_start_time*/ true);
  VerifyCompositorOpacity(0.25);
}

INSTANTIATE_PAINT_TEST_SUITE_P(CSSAnimationsCompositorStartTest);

// Simulate slow start of a composited animation (e.g. due to paint holding).
TEST_P(CSSAnimationsCompositorStartTest, DelayedStart) {
  // Opacity changes linearly from 1 to 0 over 1 second.
  // Animation has not been started on the compositor.
  Animation* animation = GetAnimation();

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(animation->StartTimeInternal());
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());

  AdvanceClockSeconds(0.1);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(animation->StartTimeInternal());
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());
  AdvanceClockSeconds(0.1);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(animation->StartTimeInternal());
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());

  SyncAnimationOnCompositor(/*needs_start_time*/ true);
  EXPECT_TRUE(animation->StartTimeInternal());
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());
  VerifyCompositorOpacity(1.0);
}

TEST_P(CSSAnimationsTest, LingeringTimelineAttachments) {
  SetBodyInnerHTML(R"HTML(
    <style>
      .scope {
        timeline-scope: --t1;
      }
      #scroller {
        overflow: auto;
        width: 100px;
        height: 100px;
      }
      #scroller > div {
        width: 50px;
        height: 200px;
      }
      .timeline {
        scroll-timeline: --t1;
      }
    </style>
    <div class=scope>
      <div id=scroller class=timeline>
        <div></div>
      </div>
    </div>
  )HTML");

  Element* scroller = GetElementById("scroller");
  ASSERT_TRUE(scroller);

  ElementAnimations* element_animations = scroller->GetElementAnimations();
  ASSERT_TRUE(element_animations);

  const CSSAnimations& css_animations = element_animations->CssAnimations();
  EXPECT_TRUE(css_animations.HasTimelines());

  scroller->classList().Remove(AtomicString("timeline"));
  UpdateAllLifecyclePhasesForTest();

  // No timeline data should linger on #scroller's CSSAnimations.
  EXPECT_FALSE(css_animations.HasTimelines());
}

TEST_P(CSSAnimationsTest, DeferredTimelineUpdate) {
  SetBodyInnerHTML(R"HTML(
    <div id=target>Target</div>
  )HTML");

  Element* target = GetElementById("target");
  ASSERT_TRUE(target);

  EXPECT_FALSE(HasDeferredTimeline(target, "--t1"));
  EXPECT_FALSE(HasDeferredTimeline(target, "--t2"));

  target->SetInlineStyleProperty(CSSPropertyID::kTimelineScope, "--t1");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(HasDeferredTimeline(target, "--t1"));
  EXPECT_FALSE(HasDeferredTimeline(target, "--t2"));

  target->SetInlineStyleProperty(CSSPropertyID::kTimelineScope, "--t1, --t2");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(HasDeferredTimeline(target, "--t1"));
  EXPECT_TRUE(HasDeferredTimeline(target, "--t2"));

  target->SetInlineStyleProperty(CSSPropertyID::kTimelineScope, "none");
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(HasDeferredTimeline(target, "--t1"));
  EXPECT_FALSE(HasDeferredTimeline(target, "--t2"));
}

TEST_P(CSSAnimationsTest, DeferredTimelineAttachmentSingle) {
  ScopedCSSTimelineScopeGlobalForTest scoped_feature(true);

  SetBodyInnerHTML(R"HTML(
    <style>
      #scope {
        timeline-scope: --t;
      }
      #scroll1 {
        scroll-timeline: --t;
      }
    </style>
    <div id=scope>
      <div id=scroll1></div>
    </div>
  )HTML");

  Element* scope = GetElementById("scope");
  ASSERT_TRUE(scope);
  Element* scroll1 = GetElementById("scroll1");
  ASSERT_TRUE(scroll1);

  DeferredTimeline* deferred_timeline = GetDeferredTimeline(scope, "--t");
  ASSERT_TRUE(deferred_timeline);
  EXPECT_EQ(GetScrollTimeline(scroll1, "--t"),
            deferred_timeline->ExposedTimeline());

  const HeapVector<Member<ScrollTimeline>>& attached_timelines =
      deferred_timeline->AttachedTimelinesForTest();
  ASSERT_EQ(1u, attached_timelines.size());
  EXPECT_EQ(scroll1, attached_timelines[0]->GetReferenceElement());
}

TEST_P(CSSAnimationsTest, DeferredTimelineAttachmentMulti) {
  ScopedCSSTimelineScopeGlobalForTest scoped_feature(true);

  SetBodyInnerHTML(R"HTML(
    <style>
      #scope {
        timeline-scope: --t;
      }
      #scroll1 {
        scroll-timeline: --t block, --t inline;
      }
    </style>
    <div id=scope>
      <div id=scroll1></div>
    </div>
  )HTML");

  Element* scope = GetElementById("scope");
  ASSERT_TRUE(scope);
  Element* scroll1 = GetElementById("scroll1");
  ASSERT_TRUE(scroll1);

  DeferredTimeline* deferred_timeline = GetDeferredTimeline(scope, "--t");
  ASSERT_TRUE(deferred_timeline);
  // There are two definitions of '--t on #scroll1; the last one should attach
  // to the DeferredTimeline.
  auto* scroll_timeline =
      DynamicTo<ScrollTimeline>(deferred_timeline->ExposedTimeline());
  ASSERT_TRUE(scroll_timeline);
  EXPECT_EQ(ScrollTimeline::ScrollAxis::kInline, scroll_timeline->GetAxis());

  const HeapVector<Member<ScrollTimeline>>& attached_timelines =
      deferred_timeline->AttachedTimelinesForTest();
  ASSERT_EQ(1u, attached_timelines.size());
  EXPECT_EQ(scroll1, attached_timelines[0]->GetReferenceElement());
}

TEST_P(CSSAnimationsTest, DeferredTimelineAttachmentMultipleSibling) {
  ScopedCSSTimelineScopeGlobalForTest scoped_feature(true);

  SetBodyInnerHTML(R"HTML(
    <style>
      #scope {
        timeline-scope: --t;
      }
      #scroll1, #scroll2 {
        scroll-timeline: --t;
      }
    </style>
    <div id=scope>
      <div id=scroll1></div>
      <div id=scroll2></div>
    </div>
  )HTML");

  Element* scope = GetElementById("scope");
  ASSERT_TRUE(scope);
  Element* scroll1 = GetElementById("scroll1");
  ASSERT_TRUE(scroll1);
  Element* scroll2 = GetElementById("scroll2");
  ASSERT_TRUE(scroll2);

  DeferredTimeline* deferred_timeline = GetDeferredTimeline(scope, "--t");
  ASSERT_TRUE(deferred_timeline);
  EXPECT_EQ(GetScrollTimeline(scroll2, "--t"),
            deferred_timeline->ExposedTimeline());

  const HeapVector<Member<ScrollTimeline>>& attached_timelines =
      deferred_timeline->AttachedTimelinesForTest();
  ASSERT_EQ(2u, attached_timelines.size());
  EXPECT_EQ(scroll1, attached_timelines[0]->GetReferenceElement());
  EXPECT_EQ(scroll2, attached_timelines[1]->GetReferenceElement());
}

TEST_P(CSSAnimationsTest, DeferredTimelineAttachmentDescendant) {
  ScopedCSSTimelineScopeGlobalForTest scoped_feature(true);

  SetBodyInnerHTML(R"HTML(
    <style>
      #scope {
        timeline-scope: --t;
      }
      #scroll1, #scroll2 {
        scroll-timeline: --t;
      }
    </style>
    <div id=scope>
      <div id=scroll1>
        <div id=scroll2></div>
      </div>
    </div>
  )HTML");

  Element* scope = GetElementById("scope");
  ASSERT_TRUE(scope);
  Element* scroll1 = GetElementById("scroll1");
  ASSERT_TRUE(scroll1);
  Element* scroll2 = GetElementById("scroll2");
  ASSERT_TRUE(scroll2);

  DeferredTimeline* deferred_timeline = GetDeferredTimeline(scope, "--t");
  ASSERT_TRUE(deferred_timeline);
  EXPECT_EQ(GetScrollTimeline(scroll2, "--t"),
            deferred_timeline->ExposedTimeline());

  const HeapVector<Member<ScrollTimeline>>& attached_timelines =
      deferred_timeline->AttachedTimelinesForTest();
  ASSERT_EQ(2u, attached_timelines.size());
  EXPECT_EQ(scroll1, attached_timelines[0]->GetReferenceElement());
  EXPECT_EQ(scroll2, attached_timelines[1]->GetReferenceElement());
}

TEST_P(CSSAnimationsTest, DeferredTimelineAttachment_Insert_Remove) {
  ScopedCSSTimelineScopeGlobalForTest scoped_feature(true);

  SetBodyInnerHTML(R"HTML(
    <style>
      #scope {
        timeline-scope: --t;
      }
      #scroll0, #scroll1, #scroll2, #scroll3 {
        scroll-timeline: --t;
      }
    </style>
    <div id=scope>
      <div id=scroll1>
        <div id=scroll2></div>
      </div>
    </div>
  )HTML");

  Element* scope = GetElementById("scope");
  ASSERT_TRUE(scope);
  Element* scroll1 = GetElementById("scroll1");
  ASSERT_TRUE(scroll1);
  Element* scroll2 = GetElementById("scroll2");
  ASSERT_TRUE(scroll2);

  {
    DeferredTimeline* deferred_timeline = GetDeferredTimeline(scope, "--t");
    ASSERT_TRUE(deferred_timeline);
    EXPECT_EQ(GetScrollTimeline(scroll2, "--t"),
              deferred_timeline->ExposedTimeline());
    const HeapVector<Member<ScrollTimeline>>& attached_timelines =
        deferred_timeline->AttachedTimelinesForTest();
    ASSERT_EQ(2u, attached_timelines.size());
    EXPECT_EQ(scroll1, attached_timelines[0]->GetReferenceElement());
    EXPECT_EQ(scroll2, attached_timelines[1]->GetReferenceElement());
  }

  // Append an element that goes last in tree order.
  Element* scroll3 = MakeGarbageCollected<HTMLDivElement>(GetDocument());
  scroll3->setAttribute(blink::html_names::kIdAttr, AtomicString("scroll3"));
  scope->appendChild(scroll3);

  {
    UpdateAllLifecyclePhasesForTest();
    DeferredTimeline* deferred_timeline = GetDeferredTimeline(scope, "--t");
    ASSERT_TRUE(deferred_timeline);
    EXPECT_EQ(GetScrollTimeline(scroll3, "--t"),
              deferred_timeline->ExposedTimeline());
    const HeapVector<Member<ScrollTimeline>>& attached_timelines =
        deferred_timeline->AttachedTimelinesForTest();
    ASSERT_EQ(3u, attached_timelines.size());
    EXPECT_EQ(scroll1, attached_timelines[0]->GetReferenceElement());
    EXPECT_EQ(scroll2, attached_timelines[1]->GetReferenceElement());
    EXPECT_EQ(scroll3, attached_timelines[2]->GetReferenceElement());
  }

  // Append an element that goes first in tree order.
  Element* scroll0 = MakeGarbageCollected<HTMLDivElement>(GetDocument());
  scroll0->setAttribute(blink::html_names::kIdAttr, AtomicString("scroll0"));
  scope->insertBefore(/*new_child=*/scroll0, /*ref_child=*/scroll1);

  {
    UpdateAllLifecyclePhasesForTest();
    DeferredTimeline* deferred_timeline = GetDeferredTimeline(scope, "--t");
    ASSERT_TRUE(deferred_timeline);
    EXPECT_EQ(GetScrollTimeline(scroll3, "--t"),
              deferred_timeline->ExposedTimeline());
    const HeapVector<Member<ScrollTimeline>>& attached_timelines =
        deferred_timeline->AttachedTimelinesForTest();
    ASSERT_EQ(4u, attached_timelines.size());
    EXPECT_EQ(scroll0, attached_timelines[0]->GetReferenceElement());
    EXPECT_EQ(scroll1, attached_timelines[1]->GetReferenceElement());
    EXPECT_EQ(scroll2, attached_timelines[2]->GetReferenceElement());
    EXPECT_EQ(scroll3, attached_timelines[3]->GetReferenceElement());
  }

  // Remove some element in the middle. (Has no effect on the exposed timeline.)
  scroll2->remove();
  {
    UpdateAllLifecyclePhasesForTest();
    DeferredTimeline* deferred_timeline = GetDeferredTimeline(scope, "--t");
    ASSERT_TRUE(deferred_timeline);
    EXPECT_EQ(GetScrollTimeline(scroll3, "--t"),
              deferred_timeline->ExposedTimeline());
    const HeapVector<Member<ScrollTimeline>>& attached_timelines =
        deferred_timeline->AttachedTimelinesForTest();
    ASSERT_EQ(3u, attached_timelines.size());
    EXPECT_EQ(scroll0, attached_timelines[0]->GetReferenceElement());
    EXPECT_EQ(scroll1, attached_timelines[1]->GetReferenceElement());
    EXPECT_EQ(scroll3, attached_timelines[2]->GetReferenceElement());
  }

  // Remove the last element. (Changes the exposed timeline.)
  scroll3->remove();
  {
    UpdateAllLifecyclePhasesForTest();
    DeferredTimeline* deferred_timeline = GetDeferredTimeline(scope, "--t");
    ASSERT_TRUE(deferred_timeline);
    EXPECT_EQ(GetScrollTimeline(scroll1, "--t"),
              deferred_timeline->ExposedTimeline());
    const HeapVector<Member<ScrollTimeline>>& attached_timelines =
        deferred_timeline->AttachedTimelinesForTest();
    ASSERT_EQ(2u, attached_timelines.size());
    EXPECT_EQ(scroll0, attached_timelines[0]->GetReferenceElement());
    EXPECT_EQ(scroll1, attached_timelines[1]->GetReferenceElement());
  }
}

TEST_P(CSSAnimationsTest, DeferredTimelineGlobal) {
  ScopedCSSTimelineScopeGlobalForTest scoped_feature(true);

  SetBodyInnerHTML(R"HTML(
    <style>
      /* No timeline-scope here. */
      #scroll1 {
        scroll-timeline: --t;
      }
      @keyframes anim {
        from { width: 100px; }
        to { width: 200px; }
      }
      #target {
        animation: 1000s linear anim;
        animation-timeline: --t
      }
    </style>
    <div>
      <div id=target></div>
      <div id=scroll1></div>
    </div>
  )HTML");

  Element* target = GetElementById("target");
  ASSERT_TRUE(target);
  Element* scroll1 = GetElementById("scroll1");
  ASSERT_TRUE(scroll1);

  ScrollTimeline* scroll_timeline = GetScrollTimeline(scroll1, "--t");
  EXPECT_TRUE(scroll_timeline);
  DeferredTimeline& deferred_timeline = GetGlobalDeferredTimeline("--t");
  EXPECT_EQ(scroll_timeline, deferred_timeline.ExposedTimeline());

  ElementAnimations* animations = target->GetElementAnimations();
  ASSERT_EQ(1u, animations->Animations().size());
  Animation* animation = (*animations->Animations().begin()).key;
  ASSERT_TRUE(animation);

  // The animation should be attached to the global deferred timeline,
  // which in turn is attached to the scroll timeline.
  EXPECT_EQ(&deferred_timeline, animation->TimelineInternal());
  EXPECT_EQ(scroll_timeline, animation->timeline());
}

TEST_P(CSSAnimationsTest, DeferredTimelineGlobalVsRoot) {
  ScopedCSSTimelineScopeGlobalForTest scoped_feature(true);

  SetBodyInnerHTML(R"HTML(
    <style>
      :root {
        timeline-scope: all;
      }
      #scroll1 {
        scroll-timeline: --t;
      }
      @keyframes anim {
        from { width: 100px; }
        to { width: 200px; }
      }
      #target {
        animation: 1000s linear anim;
        animation-timeline: --t
      }
    </style>
    <div>
      <div id=target></div>
      <div id=scroll1></div>
    </div>
  )HTML");

  Element* root = GetDocument().documentElement();
  ASSERT_TRUE(root);
  Element* target = GetElementById("target");
  ASSERT_TRUE(target);
  Element* scroll1 = GetElementById("scroll1");
  ASSERT_TRUE(scroll1);

  // There should be nothing attached to the document-global timeline;
  // `--t` should be attached to a deferred timeline on `root` instead.
  DeferredTimeline& global_deferred_timeline = GetGlobalDeferredTimeline("--t");
  EXPECT_EQ(nullptr, global_deferred_timeline.ExposedTimeline());

  ScrollTimeline* scroll_timeline = GetScrollTimeline(scroll1, "--t");
  EXPECT_TRUE(scroll_timeline);
  DeferredTimeline* root_timeline = GetDeferredTimeline(root, "--t");
  ASSERT_TRUE(root_timeline);
  EXPECT_EQ(scroll_timeline, root_timeline->ExposedTimeline());

  ElementAnimations* animations = target->GetElementAnimations();
  ASSERT_EQ(1u, animations->Animations().size());
  Animation* animation = (*animations->Animations().begin()).key;
  ASSERT_TRUE(animation);

  // The animation should be attached to the root deferred timeline
  // (not the document-global one), which in turn is attached
  // to the scroll timeline.
  EXPECT_EQ(root_timeline, animation->TimelineInternal());
  EXPECT_EQ(scroll_timeline, animation->timeline());
}

TEST_P(CSSAnimationsTest, OpacityUnchangedWhileDeferred) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes fade {
        to {
          opacity: 0.5;
        }
      }
      #target {
          width: 100px;
          height: 100px;
          background-color: green;
          animation-name: fade;
          animation-duration: 3s;
      }
    </style>
    <div id="target"></div>
  )HTML");

  Element* target = GetElementById("target");

  // The animation must be waiting on a deferred start time.
  ElementAnimations* animations = target->GetElementAnimations();
  ASSERT_EQ(1u, animations->Animations().size());
  Animation* animation = (*animations->Animations().begin()).key;
  ASSERT_TRUE(animation->WaitingOnDeferredStartTime());

  // Ensure the opacity doesn't change, since the animation hasn't started.
  EXPECT_EQ(target->GetComputedStyle()->Opacity(), 1);
}

TEST_P(CSSAnimationsTest, AnimationTriggerNames) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes fade {
        to {
          opacity: 0.5;
        }
      }
      @keyframes fade2 {
        to {
          opacity: 0.5;
        }
      }
      #target {
          width: 100px;
          height: 100px;
          background-color: green;
          animation-name: fade, fade2;
          animation-duration: 3s, 4s;
      }
      .single {
        animation-trigger: --trigger play;
      }
    </style>
    <div id="target"></div>
  )HTML");

  Element* target = GetElementById("target");

  ElementAnimations* animations = target->GetElementAnimations();
  ASSERT_EQ(2u, animations->Animations().size());
  auto it = animations->Animations().begin();
  CSSAnimation* animation = DynamicTo<CSSAnimation>((*it).key.Get());
  CSSAnimation* animation2 = DynamicTo<CSSAnimation>((*++it).key.Get());

  // Since ElementAnimations::Animations() gives us a set, we don't have
  // guarantees about the order in which we encounter the animations.
  if (animation->animationName() == "fade2") {
    // If we got them out of order, swap the test variables |animation| and
    // |animation2| into order.
    CSSAnimation* tmp = animation;
    animation = animation2;
    animation2 = tmp;
  }

  const Member<const StyleTriggerAttachmentVector>& trigger_attachments =
      animation->GetTriggerAttachments();
  const Member<const StyleTriggerAttachmentVector>& trigger_attachments2 =
      animation2->GetTriggerAttachments();
  EXPECT_EQ(trigger_attachments, nullptr);
  EXPECT_EQ(trigger_attachments2, nullptr);

  target->setAttribute(html_names::kClassAttr, AtomicString("single"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(trigger_attachments->size(), 1);
  EXPECT_EQ(trigger_attachments->at(0)->TriggerName()->GetName(),
            AtomicString("--trigger"));
  EXPECT_EQ(trigger_attachments2, nullptr);
}

TEST_P(CSSAnimationsTest, TriggerAttachmentsComparedByValue) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes move {
        from { transform: translateX(0px); }
        to { transform: translateX(100px); }
      }
      #target {
        width: 100px;
        height: 100px;
        animation: move 1s;
        animation-trigger: --trigger play;
      }
    </style>
    <div id="target"></div>
  )HTML");

  Element* target = GetElementById("target");
  ASSERT_TRUE(target);
  ElementAnimations* element_animations = target->GetElementAnimations();
  ASSERT_TRUE(element_animations);
  ASSERT_FALSE(element_animations->Animations().empty());
  auto* animation = DynamicTo<CSSAnimation>(
      element_animations->Animations().begin()->key.Get());
  ASSERT_TRUE(animation);
  const StyleTriggerAttachmentVector* initial_attachments =
      animation->GetTriggerAttachments();
  ASSERT_TRUE(initial_attachments);
  ASSERT_EQ(initial_attachments->size(), 1u);
  ASSERT_EQ(initial_attachments->at(0)->EnterBehavior(),
            EAnimationTriggerBehavior::kPlay);

  // Applying an unrelated !important override must not spuriously treat
  // unchanged trigger attachments as modified.
  target->SetInlineStyleProperty(CSSPropertyID::kTransform, CSSValueID::kNone,
                                 /*important=*/true);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(animation->GetTriggerAttachments(), initial_attachments);

  // Trigger an animation style change while the !important override disables
  // base computed style reuse. This must not hit
  // DCHECK(!is_animation_style_change) or replace trigger attachments.
  animation->setCurrentTime(MakeGarbageCollected<V8CSSNumberish>(500),
                            ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(animation->GetTriggerAttachments(), initial_attachments);

  // Changing the trigger behavior must still update trigger attachments.
  target->SetInlineStyleProperty(CSSPropertyID::kAnimationTrigger,
                                 "--trigger pause");
  UpdateAllLifecyclePhasesForTest();
  const StyleTriggerAttachmentVector* updated_attachments =
      animation->GetTriggerAttachments();
  ASSERT_NE(updated_attachments, nullptr);
  ASSERT_EQ(updated_attachments->size(), 1u);
  EXPECT_EQ(updated_attachments->at(0)->EnterBehavior(),
            EAnimationTriggerBehavior::kPause);
}

void VerifyTriggerRangeBoundary(
    const TimelineTrigger::RangeBoundary* actual,
    const TimelineTrigger::RangeBoundary* expected) {
  if (expected->IsString()) {
    EXPECT_EQ(actual->GetAsString(), expected->GetAsString());
  } else {
    TimelineRangeOffset* expected_offset = expected->GetAsTimelineRangeOffset();
    TimelineRangeOffset* actual_offset = actual->GetAsTimelineRangeOffset();
    if (expected_offset->hasRangeName()) {
      EXPECT_EQ(expected_offset->rangeName(), actual_offset->rangeName());
    }

    if (expected_offset->hasOffset()) {
      EXPECT_TRUE(expected_offset->offset()->Equals(*actual_offset->offset()));
    }
  }
}

class CSSAnimationsTriggerTest : public CSSAnimationsTest {
 public:
  void TestTimelineTrigger(
      TimelineTrigger* trigger,
      std::optional<bool> expect_view_timeline,
      TimelineTrigger::RangeBoundary* expected_activation_start,
      TimelineTrigger::RangeBoundary* expected_activation_end,
      TimelineTrigger::RangeBoundary* expected_exit_start,
      TimelineTrigger::RangeBoundary* expected_exit_end);

  void TestRangeStartChange(
      Element* target,
      AtomicString new_class,
      bool expect_same,
      const TimelineTrigger::RangeBoundary* expected_bounday);

  AnimationTrigger* TestTriggerAssociations(Element& target,
                                            Element& scroller,
                                            AtomicString trigger_name) {
    AnimationTrigger* trigger_in_target = GetTrigger(target);
    EXPECT_NE(trigger_in_target, nullptr);
    const ScopedCSSName* name_in_target = GetTriggerName(target);
    EXPECT_NE(name_in_target, nullptr);
    EXPECT_EQ(name_in_target->GetName(), trigger_name);

    const AnimationTrigger* trigger_in_scroller =
        GetTrigger(scroller, /*self_declared=*/false);
    EXPECT_NE(trigger_in_scroller, nullptr);
    const ScopedCSSName* name_in_scroller =
        GetTriggerName(scroller, /*self_declared=*/false);
    EXPECT_NE(name_in_scroller, nullptr);
    EXPECT_EQ(name_in_scroller->GetName(), trigger_name);

    EXPECT_EQ(trigger_in_target, trigger_in_scroller);

    return trigger_in_target;
  }

  const ScopedCSSName* GetTriggerName(Element& element,
                                      bool self_declared = true) {
    // For a given element, triggers declared on the element itself are stored
    // on the element but not in its fragments; triggers declared on its
    // descendants are stored in its fragments.
    if (self_declared) {
      if (element.NamedTriggers()) {
        return element.NamedTriggers()->begin()->key.Get();
      }
    } else {
      LayoutBox* box = element.GetLayoutBox();
      for (const PhysicalFragment& fragment : box->PhysicalFragments()) {
        if (!fragment.NamedTriggers()) {
          continue;
        }
        return fragment.NamedTriggers()->begin()->key->GetScopedName();
      }
    }
    return nullptr;
  }

  AnimationTrigger* GetTrigger(Element& element, bool self_declared = true) {
    if (self_declared) {
      if (element.NamedTriggers()) {
        return element.NamedTriggers()->begin()->value.Get();
      }
    } else {
      LayoutBox* box = element.GetLayoutBox();
      for (const auto& fragment : box->PhysicalFragments()) {
        if (!fragment.NamedTriggers()) {
          continue;
        }
        const TriggerScopedName* scoped_name =
            fragment.NamedTriggers()->begin()->key.Get();
        const Element* trigger_owner = fragment.NamedTriggers()->begin()->value;
        const ScopedCSSName* name = scoped_name->GetScopedName();
        return trigger_owner->NamedTrigger(name);
      }
    }
    return nullptr;
  }

  TimelineTrigger::RangeBoundary* MakeRangeOffsetBoundary(
      std::optional<V8TimelineRange::Enum> range,
      std::optional<int> pct) {
    TimelineRangeOffset* offset = MakeGarbageCollected<TimelineRangeOffset>();
    if (range) {
      offset->setRangeName(V8TimelineRange(*range));
    }
    if (pct) {
      offset->setOffset(
          CSSNumericValue::FromCSSValue(*CSSNumericLiteralValue::Create(
              *pct, CSSNumericLiteralValue::UnitType::kPercentage)));
    }
    return MakeGarbageCollected<TimelineTrigger::RangeBoundary>(offset);
  }
};

INSTANTIATE_PAINT_TEST_SUITE_P(CSSAnimationsTriggerTest);

void CSSAnimationsTriggerTest::TestTimelineTrigger(
    TimelineTrigger* trigger,
    std::optional<bool> expect_view_timeline,
    TimelineTrigger::RangeBoundary* expected_activation_start,
    TimelineTrigger::RangeBoundary* expected_activation_end,
    TimelineTrigger::RangeBoundary* expected_exit_start,
    TimelineTrigger::RangeBoundary* expected_exit_end) {
  EXPECT_NE(trigger, nullptr);

  AnimationTimeline* timeline = trigger->Timeline();
  if (!expect_view_timeline.has_value()) {
    EXPECT_EQ(timeline, &GetDocument().Timeline());
  } else if (expect_view_timeline.value() == false) {
    EXPECT_TRUE(timeline->IsScrollTimeline());
  } else {
    EXPECT_TRUE(timeline->IsViewTimeline());
  }

  const TimelineTrigger::RangeBoundary* activation_range_start =
      trigger->ActivationRangeStart();
  VerifyTriggerRangeBoundary(activation_range_start, expected_activation_start);

  const TimelineTrigger::RangeBoundary* activation_range_end =
      trigger->ActivationRangeEnd();
  VerifyTriggerRangeBoundary(activation_range_end, expected_activation_end);

  const TimelineTrigger::RangeBoundary* exit_activation_range_start =
      trigger->ActiveRangeStart();
  VerifyTriggerRangeBoundary(exit_activation_range_start, expected_exit_start);

  const TimelineTrigger::RangeBoundary* exit_activation_range_end =
      trigger->ActiveRangeEnd();
  VerifyTriggerRangeBoundary(exit_activation_range_end, expected_exit_end);
}

TEST_P(CSSAnimationsTriggerTest, TimelineTriggerOnceOnly) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes myAnim {
        from { transform: scaleX(1); }
        to { transform: scaleX(5); }
      }
      .subject {
        height: 50px;
        width: 50px;
        animation: myAnim linear 0.5s forwards;
        timeline-trigger: --trigger;
        animation-trigger: --trigger;
      }
     .scroller {
        overflow-y: scroll;
        height: 500px;
        width: 500px;
        border: solid 1px;
        position: relative;
      }
      #space {
        width: 50px;
        height: 600px;
      }
    </style>
    <div id="scroller" class="scroller">
      <div id="space"></div>
      <div id="target" class="subject"></div>
      <div id="space"></div>
    </div>
  )HTML");

  Element* target = GetElementById("target");
  Element* scroller = GetElementById("scroller");

  TimelineTrigger* trigger = DynamicTo<TimelineTrigger>(
      TestTriggerAssociations(*target, *scroller, AtomicString("--trigger")));

  TimelineTrigger::RangeBoundary* normal =
      MakeGarbageCollected<TimelineTrigger::RangeBoundary>("normal");
  TimelineTrigger::RangeBoundary* auto_offset =
      MakeGarbageCollected<TimelineTrigger::RangeBoundary>("auto");
  TestTimelineTrigger(trigger,
                      /* expect_view_timeline */ std::nullopt, normal, normal,
                      auto_offset, auto_offset);
}

TEST_P(CSSAnimationsTriggerTest, TimelineTriggerAbsolutePositioned) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes expand {
        from { transform: scaleX(2); }
        to { transform: scaleX(5); }
      }
      .trigger {
        position: absolute;
        timeline-trigger: --trigger view();
        height: 100px;
        width: 100px;
      }
      .triggered {
        height: 50px;
        width: 50px;
        animation: expand 1s;
        animation-trigger: --trigger play-forwards play-backwards;
      }
    </style>
      <div id="trigger" class="trigger"></div>
      <div id="triggered" class="triggered"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("triggered");
  ASSERT_TRUE(target);

  ElementAnimations* animations = target->GetElementAnimations();
  CSSAnimation* animation =
      DynamicTo<CSSAnimation>((*animations->Animations().begin()).key.Get());

  EXPECT_EQ(animation->GetTriggers().size(), 1);
  EXPECT_TRUE(animation->GetTriggers().begin()->Get()->IsTimelineTrigger());
}

// When @starting-style rules match, the element's style is resolved a second
// time with the @starting-style style as the old style. The element must still
// get the trigger declared by timeline-trigger, and the animation must be
// attached to it. https://crbug.com/579050373
TEST_P(CSSAnimationsTriggerTest, TimelineTriggerStartingStyle) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes fade {
        from { opacity: 0; }
        to { opacity: 1; }
      }
      #target {
        animation: fade 1s;
        animation-trigger: --trigger play-once;
        timeline-trigger: --trigger view();
        @starting-style {
          opacity: 0;
        }
      }
    </style>
    <div id="target"></div>
  )HTML");

  Element* target = GetElementById("target");
  ASSERT_TRUE(target);
  EXPECT_TRUE(target->AffectedByStartingStyles());

  AnimationTrigger* trigger = GetTrigger(*target);
  ASSERT_TRUE(trigger);
  EXPECT_TRUE(trigger->IsTimelineTrigger());

  ElementAnimations* animations = target->GetElementAnimations();
  ASSERT_TRUE(animations);
  ASSERT_EQ(animations->Animations().size(), 1u);
  CSSAnimation* animation =
      DynamicTo<CSSAnimation>((*animations->Animations().begin()).key.Get());
  ASSERT_TRUE(animation);
  ASSERT_EQ(animation->GetTriggers().size(), 1u);
  EXPECT_EQ(animation->GetTriggers().begin()->Get(), trigger);
}

// Like TimelineTriggerStartingStyle, but @starting-style applies because the
// element stops being display:none rather than because it is inserted.
TEST_P(CSSAnimationsTriggerTest, TimelineTriggerStartingStyleFromDisplayNone) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes fade {
        from { opacity: 0; }
        to { opacity: 1; }
      }
      #target {
        display: none;
        animation: fade 1s;
        animation-trigger: --trigger play-once;
        timeline-trigger: --trigger view();
        @starting-style {
          opacity: 0;
        }
      }
      #target.shown {
        display: block;
      }
    </style>
    <div id="target"></div>
  )HTML");

  Element* target = GetElementById("target");
  ASSERT_TRUE(target);

  target->setAttribute(html_names::kClassAttr, AtomicString("shown"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(target->AffectedByStartingStyles());

  AnimationTrigger* trigger = GetTrigger(*target);
  ASSERT_TRUE(trigger);
  EXPECT_TRUE(trigger->IsTimelineTrigger());

  ElementAnimations* animations = target->GetElementAnimations();
  ASSERT_TRUE(animations);
  ASSERT_EQ(animations->Animations().size(), 1u);
  CSSAnimation* animation =
      DynamicTo<CSSAnimation>((*animations->Animations().begin()).key.Get());
  ASSERT_TRUE(animation);
  ASSERT_EQ(animation->GetTriggers().size(), 1u);
  EXPECT_EQ(animation->GetTriggers().begin()->Get(), trigger);
}

// Removing timeline-trigger removes the element's trigger, even when the
// element is left without any animation-related style.
TEST_P(CSSAnimationsTriggerTest, TimelineTriggerRemoved) {
  SetBodyInnerHTML(R"HTML(
    <style>
      .trigger {
        timeline-trigger: --trigger view();
      }
    </style>
    <div id="target" class="trigger"></div>
  )HTML");

  Element* target = GetElementById("target");
  ASSERT_TRUE(target);
  EXPECT_TRUE(GetTrigger(*target));

  target->removeAttribute(html_names::kClassAttr);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(!target->NamedTriggers() || target->NamedTriggers()->empty());
}

TEST_P(CSSAnimationsTriggerTest, TimelineTriggerViewOnly) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes myAnim {
        from { transform: scaleX(1); }
        to { transform: scaleX(5); }
      }
      .subject {
        height: 50px;
        width: 50px;
        animation: myAnim linear 0.5s forwards;
        timeline-trigger: --trigger view();
        animation-trigger: --trigger;
      }
     .scroller {
        overflow-y: scroll;
        height: 500px;
        width: 500px;
        border: solid 1px;
        position: relative;
      }
      #space {
        width: 50px;
        height: 600px;
      }
    </style>
    <div id="scroller" class="scroller">
      <div id="space"></div>
      <div id="target" class="subject"></div>
      <div id="space"></div>
    </div>
  )HTML");

  Element* target = GetElementById("target");
  Element* scroller = GetElementById("scroller");

  TimelineTrigger* trigger = DynamicTo<TimelineTrigger>(
      TestTriggerAssociations(*target, *scroller, AtomicString("--trigger")));

  TimelineTrigger::RangeBoundary* normal =
      MakeGarbageCollected<TimelineTrigger::RangeBoundary>("normal");
  TimelineTrigger::RangeBoundary* auto_offset =
      MakeGarbageCollected<TimelineTrigger::RangeBoundary>("auto");
  TestTimelineTrigger(trigger,
                      /* expect_view_timeline */ true, normal, normal,
                      auto_offset, auto_offset);
}

TEST_P(CSSAnimationsTriggerTest, TimelineTriggerScrollOnce) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes myAnim {
        from { transform: scaleX(1); }
        to { transform: scaleX(5); }
      }
      .subject {
        height: 50px;
        width: 50px;
        animation: myAnim linear 0.5s forwards;
        timeline-trigger: --trigger scroll() 25% 75%;
        animation-trigger: --trigger;
      }
     .scroller {
        overflow-y: scroll;
        height: 500px;
        width: 500px;
        border: solid 1px;
        position: relative;
      }
      #space {
        width: 50px;
        height: 600px;
      }
    </style>
    <div id="scroller" class="scroller">
      <div id="space"></div>
      <div id="target" class="subject"></div>
      <div id="space"></div>
    </div>
  )HTML");

  Element* target = GetElementById("target");
  Element* scroller = GetElementById("scroller");

  TimelineTrigger* trigger = DynamicTo<TimelineTrigger>(
      TestTriggerAssociations(*target, *scroller, AtomicString("--trigger")));

  TimelineTrigger::RangeBoundary* pct25 =
      MakeRangeOffsetBoundary(std::nullopt, 25);
  TimelineTrigger::RangeBoundary* pct75 =
      MakeRangeOffsetBoundary(std::nullopt, 75);
  TimelineTrigger::RangeBoundary* auto_offset =
      MakeGarbageCollected<TimelineTrigger::RangeBoundary>("auto");

  TestTimelineTrigger(trigger,
                      /* expect_view_timeline */ false, pct25, pct75,
                      auto_offset, auto_offset);
}

TEST_P(CSSAnimationsTriggerTest, TimelineTriggerViewAlternate) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes myAnim {
        from { transform: scaleX(1); }
        to { transform: scaleX(5); }
      }
      .subject {
        height: 50px;
        width: 50px;
        animation: myAnim linear 0.5s forwards;
        timeline-trigger: --trigger view() contain 10% contain 90%;
           animation-trigger: --trigger;
      }
     .scroller {
        overflow-y: scroll;
        height: 500px;
        width: 500px;
        border: solid 1px;
        position: relative;
      }
      #space {
        width: 50px;
        height: 600px;
      }
    </style>
    <div id="scroller" class="scroller">
      <div id="space"></div>
      <div id="target" class="subject"></div>
      <div id="space"></div>
    </div>
  )HTML");

  Element* target = GetElementById("target");
  Element* scroller = GetElementById("scroller");

  TimelineTrigger* trigger = DynamicTo<TimelineTrigger>(
      TestTriggerAssociations(*target, *scroller, AtomicString("--trigger")));

  TimelineTrigger::RangeBoundary* contain10 =
      MakeRangeOffsetBoundary(V8TimelineRange::Enum::kContain, 10);
  TimelineTrigger::RangeBoundary* contain90 =
      MakeRangeOffsetBoundary(V8TimelineRange::Enum::kContain, 90);
  TimelineTrigger::RangeBoundary* auto_offset =
      MakeGarbageCollected<TimelineTrigger::RangeBoundary>("auto");

  TestTimelineTrigger(trigger,
                      /* expect_view_timeline */ true, contain10, contain90,
                      auto_offset, auto_offset);
}

TEST_P(CSSAnimationsTriggerTest, TimelineTriggerViewRepeat) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes myAnim {
        from { transform: scaleX(1); }
        to { transform: scaleX(5); }
      }
      .subject {
        height: 50px;
        width: 50px;
        animation: myAnim linear 0.5s forwards;
        timeline-trigger: --trigger view() contain 10% contain 90% /
        cover 1% cover 99%;
        animation-trigger: --trigger;
      }
     .scroller {
        overflow-y: scroll;
        height: 500px;
        width: 500px;
        border: solid 1px;
        position: relative;
      }
      #space {
        width: 50px;
        height: 600px;
      }
    </style>
    <div id="scroller" class="scroller">
      <div id="space"></div>
      <div id="target" class="subject"></div>
      <div id="space"></div>
    </div>
  )HTML");

  Element* target = GetElementById("target");
  Element* scroller = GetElementById("scroller");

  TimelineTrigger* trigger = DynamicTo<TimelineTrigger>(
      TestTriggerAssociations(*target, *scroller, AtomicString("--trigger")));

  TimelineTrigger::RangeBoundary* contain10 =
      MakeRangeOffsetBoundary(V8TimelineRange::Enum::kContain, 10);
  TimelineTrigger::RangeBoundary* contain90 =
      MakeRangeOffsetBoundary(V8TimelineRange::Enum::kContain, 90);
  TimelineTrigger::RangeBoundary* cover1 =
      MakeRangeOffsetBoundary(V8TimelineRange::Enum::kCover, 1);
  TimelineTrigger::RangeBoundary* cover99 =
      MakeRangeOffsetBoundary(V8TimelineRange::Enum::kCover, 99);

  TestTimelineTrigger(trigger, true, contain10, contain90, cover1, cover99);
}

TEST_P(CSSAnimationsTriggerTest, TimelineTriggerNamedTimeline) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes myAnim {
        from { transform: scaleX(1); }
        to { transform: scaleX(5); }
      }
      .subject {
        height: 50px;
        width: 50px;
        view-timeline: --viewtimeline;
      }
      #target {
        animation: myAnim linear 0.5s forwards;
        timeline-trigger: --trigger --viewtimeline contain 10% contain 90%;
        animation-trigger: --trigger;
      }
     .scroller {
        overflow-y: scroll;
        height: 500px;
        width: 500px;
        border: solid 1px;
        position: relative;
      }
      #space {
        width: 50px;
        height: 600px;
      }
      #wrapper {
        timeline-scope: --viewtimeline;
      }
    </style>
    <div id="wrapper">
      <div id="scroller" class="scroller">
        <div id="space"></div>
        <div class="subject"></div>
        <div id="space"></div>
      </div>
      <div id="target"></div>
    </div>
  )HTML");

  Element* target = GetElementById("target");

  TimelineTrigger* trigger = DynamicTo<TimelineTrigger>(GetTrigger(*target));

  EXPECT_FALSE(trigger->GetTimelineInternal()->IsScrollTimeline());
  EXPECT_TRUE(trigger->Timeline()->IsViewTimeline());
}

TEST_P(CSSAnimationsTriggerTest, TimelineTriggerChangeTimeline) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes stretch {
        from { transform: scaleX(1); }
        to { transform: scaleX(5); }
      }
      .subject {
        height: 50px;
        width: 50px;
        view-timeline-name: --viewtimeline;
      }
      #target {
        animation: stretch linear 0.5s forwards;
      }
      .view_trigger {
        timeline-trigger: --trigger --viewtimeline contain 10% contain 90%;
      }
      .scroll_trigger {
        timeline-trigger: --trigger --scrolltimeline contain 10% contain 90%;
      }
     .scroller {
        overflow-y: scroll;
        height: 500px;
        width: 500px;
        border: solid 1px;
        position: relative;
        scroll-timeline-name: --scrolltimeline;
      }
      #space {
        width: 50px;
        height: 600px;
      }
      #wrapper {
        timeline-scope: --scrolltimeline, --viewtimeline;
      }
    </style>
    <div id="wrapper">
      <div id="scroller" class="scroller">
        <div id="space"></div>
        <div class="subject"></div>
        <div id="space"></div>
      </div>
      <div id="target"></div>
    </div>
  )HTML");

  Element* target = GetElementById("target");

  target->setAttribute(html_names::kClassAttr, AtomicString("view_trigger"));
  UpdateAllLifecyclePhasesForTest();
  TimelineTrigger* view_trigger =
      DynamicTo<TimelineTrigger>(GetTrigger(*target));

  EXPECT_NE(view_trigger->Timeline(), nullptr);
  EXPECT_TRUE(view_trigger->Timeline()->IsViewTimeline());

  target->setAttribute(html_names::kClassAttr, AtomicString("scroll_trigger"));
  UpdateAllLifecyclePhasesForTest();
  TimelineTrigger* scroll_trigger =
      DynamicTo<TimelineTrigger>(GetTrigger(*target));

  EXPECT_NE(view_trigger, scroll_trigger);
  EXPECT_NE(scroll_trigger->GetTimelineInternal(), nullptr);
  EXPECT_FALSE(scroll_trigger->GetTimelineInternal()->IsScrollTimeline());
  EXPECT_FALSE(scroll_trigger->Timeline()->IsViewTimeline());
  EXPECT_TRUE(scroll_trigger->Timeline()->IsScrollTimeline());
}

void CSSAnimationsTriggerTest::TestRangeStartChange(
    Element* target,
    AtomicString new_class,
    bool expect_same,
    const TimelineTrigger::RangeBoundary* expected_boundary) {
  TimelineTrigger* old_trigger =
      DynamicTo<TimelineTrigger>(GetTrigger(*target));
  target->setAttribute(html_names::kClassAttr, new_class);
  UpdateAllLifecyclePhasesForTest();
  TimelineTrigger* new_trigger =
      DynamicTo<TimelineTrigger>(GetTrigger(*target));
  if (expect_same) {
    EXPECT_EQ(old_trigger, new_trigger);
  } else {
    EXPECT_NE(old_trigger, new_trigger);
  }
  VerifyTriggerRangeBoundary(new_trigger->ActivationRangeStart(),
                             expected_boundary);
}

TEST_P(CSSAnimationsTriggerTest, TimelineTriggerChangeRangeStart) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes stretch {
        from { transform: scaleX(1); }
        to { transform: scaleX(5); }
      }

      #target {
        height: 50px;
        width: 50px;
        animation: stretch linear 0.5s forwards;
      }
      .normal_trigger {
        timeline-trigger: --normal-trigger view();
      }
      .normal_trigger2 {
        timeline-trigger: --normal-trigger view();
      }
      .contain10_trigger {
        timeline-trigger: --contain10-trigger view() contain 10%;
      }
      .contain10_trigger2 {
        timeline-trigger: --contain10-trigger view() contain 10%;
      }
      .contain90_trigger {
        timeline-trigger: --contain90-trigger view() contain 90%;
      }
      .cover90_trigger {
        timeline-trigger: --cover90-trigger view() cover 90%;
      }

     .scroller {
        overflow-y: scroll;
        height: 500px;
        width: 500px;
        border: solid 1px;
        position: relative;
      }
      #space {
        width: 50px;
        height: 600px;
      }
    </style>
    <div id="wrapper">
      <div id="scroller" class="scroller">
        <div id="space"></div>
        <div id="target" class="normal_trigger"></div>
        <div id="space"></div>
      </div>
    </div>
  )HTML");

  Element* target = GetElementById("target");

  const TimelineTrigger::RangeBoundary* normal =
      MakeGarbageCollected<TimelineTrigger::RangeBoundary>(String("normal"));
  TestRangeStartChange(target, AtomicString("normal_trigger2"),
                       /* expect_same */ true, normal);
  TimelineTrigger::RangeBoundary* contain10 =
      MakeRangeOffsetBoundary(V8TimelineRange::Enum::kContain, 10);
  TestRangeStartChange(target, AtomicString("contain10_trigger"),
                       /* expect_same */ false, contain10);
  TestRangeStartChange(target, AtomicString("contain10_trigger2"),
                       /* expect_same */ true, contain10);

  TimelineTrigger::RangeBoundary* contain90 =
      MakeRangeOffsetBoundary(V8TimelineRange::Enum::kContain, 90);
  TestRangeStartChange(target, AtomicString("contain90_trigger"),
                       /* expect_same */ false, contain90);

  TimelineTrigger::RangeBoundary* cover90 =
      MakeRangeOffsetBoundary(V8TimelineRange::Enum::kCover, 90);
  TestRangeStartChange(target, AtomicString("cover90_trigger"),
                       /* expect_same */ false, cover90);
}

TEST_P(CSSAnimationsTriggerTest, NonTriggerChange) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes stretch {
        from { transform: scaleX(1); }
        to { transform: scaleX(5); }
      }
      .subject50x50 {
        height: 50px;
        width: 50px;
      }
      .subject100x100 {
        height: 100px;
        width: 100px;
      }
      .target {
        height: 10px;
        width: 10px;
        animation: stretch linear 0.5s forwards;
        timeline-trigger: --trigger view() contain 10% contain 90%;
        animation-trigger: --trigger;
      }
      .scroll_tl {
        animation-timeline: scroll();
      }
      .view_tl {
        animation-timeline: view();
      }
      .range_contain {
        animation-range: contain 10% contain 90%;
      }
      .range_cover {
        animation-range: cover 1% cover 99%;
      }
     .scroller {
        overflow-y: scroll;
        height: 500px;
        width: 500px;
        border: solid 1px;
        position: relative;
      }
      #space {
        width: 50px;
        height: 600px;
      }
    </style>
    <div id="wrapper">
      <div id="scroller" class="scroller">
        <div id="space"></div>
        <div id="target" class="target subject50x50"></div>
        <div id="space"></div>
      </div>
    </div>
  )HTML");

  Element* target = GetElementById("target");
  ElementAnimations* animations = target->GetElementAnimations();
  CSSAnimation* animation =
      DynamicTo<CSSAnimation>((*animations->Animations().begin()).key.Get());

  TimelineTrigger* original_trigger =
      DynamicTo<TimelineTrigger>(GetTrigger(*target));
  EXPECT_NE(original_trigger, nullptr);
  EXPECT_TRUE(original_trigger->Timeline()->IsViewTimeline());

  target->classList().Add(AtomicString("subject100x100"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(original_trigger, GetTrigger(*target));

  EXPECT_FALSE(animation->timeline()->IsScrollTimeline());
  target->classList().Add(AtomicString("scroll_tl"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(original_trigger, GetTrigger(*target));
  EXPECT_TRUE(animation->timeline()->IsScrollTimeline());

  EXPECT_FALSE(animation->timeline()->IsViewTimeline());
  target->classList().Remove(AtomicString("scroll_tl"));
  target->classList().Add(AtomicString("view_tl"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(original_trigger, GetTrigger(*target));
  EXPECT_TRUE(animation->timeline()->IsViewTimeline());

  const TimelineTrigger::RangeBoundary* normal =
      MakeGarbageCollected<TimelineTrigger::RangeBoundary>(String("normal"));
  VerifyTriggerRangeBoundary(animation->rangeStart(), normal);
  target->classList().Add(AtomicString("range_contain"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(original_trigger, GetTrigger(*target));
  TimelineTrigger::RangeBoundary* contain10 =
      MakeRangeOffsetBoundary(V8TimelineRange::Enum::kContain, 10);
  VerifyTriggerRangeBoundary(animation->rangeStart(), contain10);

  target->classList().Remove(AtomicString("range_contain"));
  target->classList().Add(AtomicString("range_cover"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(original_trigger, GetTrigger(*target));
  TimelineTrigger::RangeBoundary* cover1 =
      MakeRangeOffsetBoundary(V8TimelineRange::Enum::kCover, 1);
  VerifyTriggerRangeBoundary(animation->rangeStart(), cover1);
}

TEST_P(CSSAnimationsTriggerTest, DeviceScaleFactor) {
  using RangeBoundary = TimelineTrigger::RangeBoundary;

  GetFrame().SetLayoutZoomFactor(2.0f);

  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes stretch {
        from { transform: scaleX(1); }
        to { transform: scaleX(5); }
      }
      .target {
        height: 10px;
        width: 10px;
        animation: stretch linear 0.5s forwards;
        timeline-trigger: --trigger view() 100px 300px;
        animation-trigger: --trigger;

      }
    </style>
    <div id="target" class="target"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target");

  TimelineTrigger* trigger = DynamicTo<TimelineTrigger>(GetTrigger(*target));
  const RangeBoundary* activation_range_start = trigger->ActivationRangeStart();
  const RangeBoundary* activation_range_end = trigger->ActivationRangeEnd();

  EXPECT_TRUE(activation_range_start->IsTimelineRangeOffset());
  EXPECT_TRUE(activation_range_end->IsTimelineRangeOffset());

  TimelineRangeOffset* start_offset =
      activation_range_start->GetAsTimelineRangeOffset();
  TimelineRangeOffset* end_offset =
      activation_range_end->GetAsTimelineRangeOffset();

  CSSPrimitiveValue* value_100px =
      CSSNumericLiteralValue::Create(100, CSSPrimitiveValue::UnitType::kPixels);
  CSSNumericValue* offset_100px = CSSNumericValue::FromCSSValue(*value_100px);
  EXPECT_TRUE(start_offset->offset()->Equals(*offset_100px));

  CSSPrimitiveValue* value_300px =
      CSSNumericLiteralValue::Create(300, CSSPrimitiveValue::UnitType::kPixels);
  CSSNumericValue* offset_300px = CSSNumericValue::FromCSSValue(*value_300px);
  EXPECT_TRUE(end_offset->offset()->Equals(*offset_300px));
}

TEST_P(CSSAnimationsTriggerTest, ChangeTriggerName) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes stretch {
        from { transform: scaleX(1); }
        to { transform: scaleX(5); }
      }
      #target {
        height: 50px;
        width: 50px;
        animation: stretch 1s;
      }
      .trigger1 {
        animation-trigger: --trigger1 play;
        timeline-trigger: --trigger1 view() contain 10% contain 90%;
      }
      .trigger2 {
        animation-trigger: --trigger2 pause;
        timeline-trigger: --trigger2 view() contain 10% contain 90%;
      }
     .scroller {
        overflow-y: scroll;
        height: 500px;
        width: 500px;
        border: solid 1px;
        position: relative;
      }
      #space {
        width: 50px;
        height: 600px;
      }
    </style>
    <div id="wrapper">
      <div id="scroller" class="scroller">
        <div id="space"></div>
        <div id="target"></div>
        <div id="space"></div>
      </div>
    </div>
  )HTML");
  Element* target = GetElementById("target");
  Element* scroller = GetElementById("scroller");
  ElementAnimations* animations = target->GetElementAnimations();
  CSSAnimation* animation =
      DynamicTo<CSSAnimation>((*animations->Animations().begin()).key.Get());

  EXPECT_TRUE(animation->triggers_.empty());
  EXPECT_EQ(target->NamedTriggers(), nullptr);
  EXPECT_EQ(scroller->NamedTriggers(), nullptr);

  target->classList().Add(AtomicString("trigger1"));
  UpdateAllLifecyclePhasesForTest();

  const ScopedCSSName* name1 = target->NamedTriggers()->begin()->key.Get();
  AnimationTrigger* trigger1 =
      TestTriggerAssociations(*target, *scroller, AtomicString("--trigger1"));
  EXPECT_EQ(target->NamedTriggers()->size(), 1);
  EXPECT_EQ(scroller->NamedTriggers(), nullptr);
  EXPECT_TRUE(animation->triggers_.Contains(trigger1));
  EXPECT_EQ(animation->triggers_.size(), 1);

  target->classList().Remove(AtomicString("trigger1"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(target->NamedTriggers()->empty());
  EXPECT_EQ(scroller->NamedTriggers(), nullptr);
  EXPECT_EQ(animation->triggers_.size(), 0);

  target->classList().Add(AtomicString("trigger2"));
  UpdateAllLifecyclePhasesForTest();

  const ScopedCSSName* name2 = target->NamedTriggers()->begin()->key.Get();
  AnimationTrigger* trigger2 =
      TestTriggerAssociations(*target, *scroller, AtomicString("--trigger2"));
  EXPECT_NE(trigger1, trigger2);
  EXPECT_EQ(animation->triggers_.size(), 1);
  EXPECT_FALSE(animation->triggers_.Contains(trigger1));
  EXPECT_TRUE(animation->triggers_.Contains(trigger2));

  EXPECT_TRUE(target->NamedTriggers()->Contains(name2));
  EXPECT_FALSE(target->NamedTriggers()->Contains(name1));
  EXPECT_EQ(scroller->NamedTriggers(), nullptr);
}

TEST_P(CSSAnimationsTriggerTest, ChangeTriggerAttachments) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes stretch {
        from { transform: scaleX(1); }
        to { transform: scaleX(5); }
      }
      #target {
        height: 50px;
        width: 50px;
        animation: stretch 1s;
      }
      .source1 {
        timeline-trigger: --trigger1 view() contain 10% contain 90%;
      }
      .source2 {
        timeline-trigger: --trigger2 view() contain 10% contain 90%;
      }
      .source3 {
        timeline-trigger: --trigger3 view() contain 10% contain 90%;
      }
      .target1 {
        animation-trigger: --trigger1 play pause;
      }
      .target2 {
        animation-trigger: --trigger2 play reset;
      }
      .target3 {
        animation-trigger: --trigger3 play-once play-forwards;
      }
     .scroller {
        overflow-y: scroll;
        height: 500px;
        width: 500px;
        border: solid 1px;
        position: relative;
      }
      .source1, source2, source3 {
        width: 400px;
        height: 400px;
      }
      .space {
        width: 50px;
        height: 600px;
      }
    </style>
      <div id="target"></div>
      <div id="scroller" class="scroller">
        <div class="space"></div>
        <div id="source1" class="source1"></div>
        <div class="space"></div>
        <div id="source2" class="source2"></div>
        <div class="space"></div>
        <div id="source3" class="source3"></div>
        <div class="space"></div>
      </div>
    </div>
  )HTML");
  Element* target = GetElementById("target");

  Element* source1 = GetElementById("source1");
  Element* source2 = GetElementById("source2");
  Element* source3 = GetElementById("source3");

  AnimationTrigger* trigger1 = source1->NamedTriggers()->begin()->value.Get();
  AnimationTrigger* trigger2 = source2->NamedTriggers()->begin()->value.Get();
  AnimationTrigger* trigger3 = source3->NamedTriggers()->begin()->value.Get();

  ElementAnimations* animations = target->GetElementAnimations();
  CSSAnimation* animation =
      DynamicTo<CSSAnimation>((*animations->Animations().begin()).key.Get());
  EXPECT_EQ(animation->triggers_.size(), 0);

  auto test_attachment = [&](AtomicString target_class,
                             AnimationTrigger* expected_trigger) {
    // Ensure that when animation-trigger changes the name of the trigger to
    // which it is attached, we correctly detach from any old trigger and attach
    // to the new one.
    target->classList().Add(AtomicString(target_class));
    UpdateAllLifecyclePhasesForTest();

    EXPECT_EQ(animation->triggers_.size(), 1);
    EXPECT_EQ(animation->triggers_.begin()->Get(), expected_trigger);

    target->classList().Remove(AtomicString(target_class));
    UpdateAllLifecyclePhasesForTest();
    EXPECT_EQ(animation->triggers_.size(), 0);
  };

  test_attachment(AtomicString("target1"), trigger1);
  test_attachment(AtomicString("target2"), trigger2);
  test_attachment(AtomicString("target3"), trigger3);
}

TEST_P(CSSAnimationsTriggerTest, SameTriggerNameDifferentSource) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes stretch {
        from { transform: scaleX(1); }
        to { transform: scaleX(5); }
      }
      #target {
        height: 50px;
        width: 50px;
        animation: stretch 1s;
        animation-trigger: --trigger play pause;
      }
      .source {
        timeline-trigger: --trigger view() contain 10% contain 90%;
      }
     .scroller {
        overflow-y: scroll;
        height: 500px;
        width: 500px;
        border: solid 1px;
        position: relative;
      }
      .subject {
        width: 400px;
        height: 400px;
      }
      .space {
        width: 50px;
        height: 600px;
      }
      .wrapper {
        height: 1000px;
        width: 1000px;
      }
    </style>
      <div id="target"></div>
      <div id="scroller" class="scroller">
        <div class="space"></div>
        <div id="subject1" class="subject"></div>
        <div class="space"></div>
        <div id="subject2" class="subject"></div>
        <div class="space"></div>
        <div id="subject3" class="subject"></div>
        <div class="space"></div>
      </div>
  )HTML");
  Element* target = GetElementById("target");

  Element* subject1 = GetElementById("subject1");
  Element* subject2 = GetElementById("subject2");
  Element* subject3 = GetElementById("subject3");

  ElementAnimations* animations = target->GetElementAnimations();
  CSSAnimation* animation =
      DynamicTo<CSSAnimation>((*animations->Animations().begin()).key.Get());
  EXPECT_EQ(animation->triggers_.size(), 0);

  auto test_attachment = [&](Element* source) {
    // animation-trigger declares an attachment to "--trigger". Ensure
    // that the animation is attached to the trigger from the most up-to-date
    // source.
    source->classList().Add(AtomicString("source"));
    UpdateAllLifecyclePhasesForTest();

    AnimationTrigger* trigger = source->NamedTriggers()->begin()->value.Get();
    EXPECT_EQ(animation->triggers_.size(), 1);
    EXPECT_EQ(animation->triggers_.begin()->Get(), trigger);

    source->classList().Remove(AtomicString("source"));
    UpdateAllLifecyclePhasesForTest();
    EXPECT_EQ(animation->triggers_.size(), 0);
  };

  test_attachment(subject1);
  test_attachment(subject2);
  test_attachment(subject3);
}

TEST_P(CSSAnimationsTriggerTest, UnequalAnimationAttachments) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes expand {
        from { transform: scaleX(1); }
        to { transform: scaleX(5); }
      }
      @keyframes fadein {
        from { opacity: 0.1; }
        to { opacity: 1; }
      }

      .source {
        timeline-trigger: --trigger1 view() contain, --trigger2 view() cover;
      }
      #target, #source {
        height: 50px;
        width: 50px;
      }
      .extra_animation1 { /* transform triggered, opacity not triggered */
        animation: expand 1s, fadein 1s;
        animation-trigger: --trigger1 play;
      }
      .extra_animation2 { /* transform not triggered, opacity triggered */
        animation: expand 1s, fadein 1s;
        animation-trigger: none, --trigger1 play;
      }
      .extra_attachment {
        animation: expand 1s;
        animation-trigger: --trigger1 play, --trigger2 play;
      }

      #space {
        width: 50px;
        height: 600px;
      }
      .scroller {
        overflow-y: scroll;
        height: 500px;
        width: 500px;
        border: solid 1px;
        position: relative;
      }
    </style>
    <div id="target"></div>
    <div id="scroller" class="scroller">
      <div id="space"></div>
      <div id="source" class="source"></div>
      <div id="space"></div>
    </div>
  )HTML");

  Element* target = GetElementById("target");
  const CSSProperty& transform_property =
      CSSProperty::Get(CSSPropertyID::kTransform);
  const CSSProperty& opacity_property =
      CSSProperty::Get(CSSPropertyID::kOpacity);

  auto test_attachments = [&](HeapVector<Member<Animation>>& animations,
                              const CSSProperty& triggered_property) {
    for (auto& animation : animations) {
      if (animation->Affects(*target, triggered_property)) {
        EXPECT_EQ(animation->GetTriggers().size(), 1);
      } else {
        EXPECT_EQ(animation->GetTriggers().size(), 0);
      }
    }
  };

  target->classList().Add(AtomicString("extra_animation1"));
  UpdateAllLifecyclePhasesForTest();
  HeapVector<Member<Animation>> animations = target->getAnimations();
  EXPECT_EQ(animations.size(), 2);

  test_attachments(animations, transform_property);

  target->classList().Remove(AtomicString("extra_animation1"));
  UpdateAllLifecyclePhasesForTest();
  animations = target->getAnimations();
  EXPECT_EQ(animations.size(), 0);

  target->classList().Add(AtomicString("extra_animation2"));
  UpdateAllLifecyclePhasesForTest();
  animations = target->getAnimations();
  EXPECT_EQ(animations.size(), 2);

  test_attachments(animations, opacity_property);

  target->classList().Remove(AtomicString("extra_animation2"));
  UpdateAllLifecyclePhasesForTest();
  animations = target->getAnimations();
  EXPECT_EQ(animations.size(), 0);

  target->classList().Add(AtomicString("extra_attachment"));
  UpdateAllLifecyclePhasesForTest();
  animations = target->getAnimations();
  EXPECT_EQ(animations.size(), 1);

  test_attachments(animations, transform_property);
}

TEST_P(CSSAnimationsTriggerTest, CoordinatedTimelineTriggerDeclarations) {
  SetBodyInnerHTML(R"HTML(
    <style>
      .view {
        timeline-trigger-name: --trigger1, --trigger2;
        timeline-trigger-source: view();
      }
      .view_auto {
        timeline-trigger-name: --trigger1, --trigger2;
        timeline-trigger-source: view(), auto;
      }
      .auto_view {
        timeline-trigger-name: --trigger1, --trigger2;
        timeline-trigger-source: auto, view();
      }
      .view_none {
        timeline-trigger-name: --trigger1, --trigger2;
        timeline-trigger-source: view(), none;
      }
      .none_view {
        timeline-trigger-name: --trigger1, --trigger2;
        timeline-trigger-source: none, view();
      }
      .none {
        timeline-trigger-name: --trigger1, --trigger2;
        timeline-trigger-source: none;
      }

      #source {
        height: 50px;
        width: 50px;
      }

      #space {
        width: 50px;
        height: 600px;
      }
      .scroller {
        overflow-y: scroll;
        height: 500px;
        width: 500px;
        border: solid 1px;
        position: relative;
      }
    </style>
    <div id="scroller" class="scroller">
      <div id="space"></div>
      <div id="source" class="source"></div>
      <div id="space"></div>
    </div>
  )HTML");

  Element* source = GetElementById("source");

  const auto test_timeline_type = [&](TimelineTrigger* trigger, bool is_view,
                                      bool is_scroll, bool is_document) {
    EXPECT_EQ(source->NamedTriggers()->size(), 2);

    EXPECT_EQ(trigger->Timeline()->IsViewTimeline(), is_view);
    EXPECT_EQ(trigger->Timeline()->IsScrollTimeline(), is_scroll);
    EXPECT_EQ(trigger->Timeline()->IsDocumentTimeline(), is_document);
  };

  const auto get_trigger = [&](AtomicString name) {
    // To get the same hash in the NamedTriggers map, we need the same tree
    // scope in the ScopedCSSName keys of the map.
    const ScopedCSSName* scoped_name = MakeGarbageCollected<ScopedCSSName>(
        name, source->NamedTriggers()->begin()->key->GetTreeScope());
    return To<TimelineTrigger>(source->NamedTrigger(scoped_name));
  };

  LocalDOMWindow* window = GetFrame().DomWindow();
  source->classList().Add(AtomicString("view"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(
      window->getComputedStyle(source)->getPropertyValue("timeline-trigger"),
      String("--trigger1 view(), --trigger2 view()"));
  test_timeline_type(get_trigger(AtomicString("--trigger1")),
                     /*is_view=*/true, /*is_scroll=*/true,
                     /*is_document=*/false);
  test_timeline_type(get_trigger(AtomicString("--trigger2")),
                     /*is_view=*/true, /*is_scroll=*/true,
                     /*is_document=*/false);

  source->classList().Remove(AtomicString("view"));
  source->classList().Add(AtomicString("view_auto"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(
      window->getComputedStyle(source)->getPropertyValue("timeline-trigger"),
      String("--trigger1 view(), --trigger2"));
  test_timeline_type(get_trigger(AtomicString("--trigger1")),
                     /*is_view=*/true,
                     /*is_scroll=*/true, /*is_document=*/false);
  test_timeline_type(get_trigger(AtomicString("--trigger2")),
                     /*is_view=*/false,
                     /*is_scroll=*/false, /*is_document=*/true);

  source->classList().Remove(AtomicString("view_auto"));
  source->classList().Add(AtomicString("auto_view"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(
      window->getComputedStyle(source)->getPropertyValue("timeline-trigger"),
      String("--trigger1, --trigger2 view()"));
  test_timeline_type(get_trigger(AtomicString("--trigger1")),
                     /*is_view=*/false,
                     /*is_scroll=*/false, /*is_document=*/true);
  test_timeline_type(get_trigger(AtomicString("--trigger2")),
                     /*is_view=*/true,
                     /*is_scroll=*/true, /*is_document=*/false);

  source->classList().Remove(AtomicString("auto_view"));
  source->classList().Add(AtomicString("view_none"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(
      window->getComputedStyle(source)->getPropertyValue("timeline-trigger"),
      String("--trigger1 view(), --trigger2 none"));
  test_timeline_type(get_trigger(AtomicString("--trigger1")),
                     /*is_view=*/true, /*is_scroll=*/true,
                     /*is_document=*/false);
  EXPECT_EQ(get_trigger(AtomicString("--trigger2"))->Timeline(), nullptr);

  source->classList().Remove(AtomicString("view_none"));
  source->classList().Add(AtomicString("none_view"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(
      window->getComputedStyle(source)->getPropertyValue("timeline-trigger"),
      String("--trigger1 none, --trigger2 view()"));
  EXPECT_EQ(get_trigger(AtomicString("--trigger1"))->Timeline(), nullptr);
  test_timeline_type(get_trigger(AtomicString("--trigger2")),
                     /*is_view=*/true, /*is_scroll=*/true,
                     /*is_document=*/false);

  source->classList().Remove(AtomicString("none_view"));
  source->classList().Add(AtomicString("none"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(
      window->getComputedStyle(source)->getPropertyValue("timeline-trigger"),
      String("--trigger1 none, --trigger2 none"));
  EXPECT_EQ(source->NamedTriggers()->size(), 2);
  EXPECT_EQ(get_trigger(AtomicString("--trigger1"))->Timeline(), nullptr);
  EXPECT_EQ(get_trigger(AtomicString("--trigger2"))->Timeline(), nullptr);
}

TEST_P(CSSAnimationsTriggerTest, NestedScopeAvoidsTriggerUpdates) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes anim { from { opacity: 1; } to { opacity: 0; } }
      #target {
        animation-name: anim;
        animation-duration: 1s;
        timeline-trigger: --trigger view() contain;
        animation-trigger: --trigger play;
      }
    </style>
    <div id="target"></div>
  )HTML");

  Element* target = GetElementById("target");
  EXPECT_EQ(target->NamedTriggers()->size(), 1);
  EXPECT_EQ(GetDocument()
                .GetDocumentAnimations()
                .CSSAnimationsNeedingTriggerAttachmentForTesting()
                .size(),
            1);
  CSSAnimation* animation =
      GetDocument()
          .GetDocumentAnimations()
          .CSSAnimationsNeedingTriggerAttachmentForTesting()
          .begin()
          ->Get();
  AnimationTrigger* initial_trigger =
      target->NamedTriggers()->begin()->value.Get();

  EXPECT_EQ(initial_trigger->getAnimations().size(), 1);
  EXPECT_EQ(initial_trigger->getAnimations()[0], animation);
  EXPECT_EQ(animation->GetTriggers().size(), 1);
  EXPECT_EQ(animation->GetTriggers().begin()->Get(), initial_trigger);

  // Clear the triggers declared on #target. PostUpdateScope::Apply should
  // construct a new trigger, fulfilling timeline-trigger: --trigger.
  target->NamedTriggers()->clear();
  initial_trigger->removeAnimation(animation);

  PostStyleUpdateScope outer_scope(GetDocument());

  // Inject a mock pending update for #target into the outer scope
  CSSAnimationUpdate update;
  update.SetNeedsNamedTriggerUpdate();

  // Create an inner scope and call Apply()
  PostStyleUpdateScope inner_scope(GetDocument());

  PostStyleUpdateScope::SetPendingUpdateForTesting(*target, update);

  inner_scope.Apply();

  // After inner_scope.Apply(), #target's triggers should still be empty because
  // the inner scope bypassed the trigger attachments updates.
  EXPECT_TRUE(target->NamedTriggers()->empty());
  EXPECT_TRUE(animation->GetTriggers().empty());
  EXPECT_TRUE(initial_trigger->getAnimations().empty());

  // Let outer scope complete.
  outer_scope.Apply();

  // After outer_scope.Apply(), the outer scope should have processed the
  // pending update and re-instantiated the triggers.
  EXPECT_EQ(target->NamedTriggers()->size(), 1);
  AnimationTrigger* final_trigger =
      target->NamedTriggers()->begin()->value.Get();
  EXPECT_TRUE(initial_trigger->getAnimations().empty());
  EXPECT_EQ(final_trigger->getAnimations().size(), 1);
  EXPECT_EQ(final_trigger->getAnimations()[0], animation);
  EXPECT_EQ(animation->GetTriggers().size(), 1);
  EXPECT_EQ(animation->GetTriggers().begin()->Get(), final_trigger);
}

// The lookup of --t on #target does not find anything here
// because there is no timeline defined in the ancestor chain.
TEST_P(CSSAnimationsTest, CSSTimelineFoundNothing_Count) {
  ScopedCSSTimelineScopeGlobalForTest scoped_feature(false);

  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes --anim { to { opacity: 1; } }
      #scroller { scroll-timeline: --t; }
      #target {
        animation: --anim 1s;
        animation-timeline: --t;
      }
    </style>
    <div id="scroller"></div>
    <div id="target"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSTimelineLookupFoundNothing));
}

TEST_P(CSSAnimationsTest, CSSTimelineFoundNothing_NoCount) {
  ScopedCSSTimelineScopeGlobalForTest scoped_feature(false);

  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes --anim { to { opacity: 1; } }
      #scroller { scroll-timeline: --t; }
      #target {
        animation: --anim 1s;
        animation-timeline: --t;
      }
    </style>
    <div id="scroller">
      <div id="target"></div>
    </div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSTimelineLookupFoundNothing));
}

TEST_P(CSSAnimationsTest, CSSTimelineScopeAttachedMultiple_Count) {
  ScopedCSSTimelineScopeGlobalForTest scoped_feature(false);

  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes --anim { to { opacity: 1; } }
      #scope { timeline-scope: --t; }
      #scroll1, #scroll2 { scroll-timeline: --t; }
      #target {
        animation: --anim, 1s;
        animation-timeline: --t;
      }
    </style>
    <div id="scope">
      <div id="scroll1"></div>
      <div id="scroll2"></div>
      <div id="target"></div>
    </div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSTimelineScopeAttachedMultiple));
}

TEST_P(CSSAnimationsTest, CSSTimelineScopeAttachedMultiple_NoCount_Zero) {
  ScopedCSSTimelineScopeGlobalForTest scoped_feature(false);

  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes --anim { to { opacity: 1; } }
      #scope { timeline-scope: --t; }
      #target {
        animation: --anim, 1s;
        animation-timeline: --t;
      }
    </style>
    <div id="scope">
      <div id="target"></div>
    </div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSTimelineScopeAttachedMultiple));
}

TEST_P(CSSAnimationsTest, CSSTimelineScopeAttachedMultiple_NoCount_One) {
  ScopedCSSTimelineScopeGlobalForTest scoped_feature(false);

  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes --anim { to { opacity: 1; } }
      #scope { timeline-scope: --t; }
      #scroll1 { scroll-timeline: --t; }
      #target {
        animation: --anim, 1s;
        animation-timeline: --t;
      }
    </style>
    <div id="scope">
      <div id="scroll1"></div>
      <div id="target"></div>
    </div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSTimelineScopeAttachedMultiple));
}

TEST_P(CSSAnimationsTest, CSSTimelineTreeScopeMismatch_Count) {
  ScopedCSSTreeScopedScrollTimelineForTest scoped_feature(false);

  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes --anim { to { opacity: 1; } }
      #target {
        animation: --anim 1s;
        animation-timeline: --t;
      }
    </style>
    <div id="host">
      <div id="target"></div>
    </div>
  )HTML");

  Element* host = GetElementById("host");
  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      :host { scroll-timeline: --t; }
    </style>
    <slot></slot>
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSTimelineTreeScopeMismatch));
}

TEST_P(CSSAnimationsTest, CSSTimelineTreeScopeMismatch_CountWithFlag) {
  ScopedCSSTreeScopedScrollTimelineForTest scoped_feature(true);

  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes --anim { to { opacity: 1; } }
      #target {
        animation: --anim 1s;
        animation-timeline: --t;
      }
    </style>
    <div id="host">
      <div id="target"></div>
    </div>
  )HTML");

  Element* host = GetElementById("host");
  ShadowRoot& shadow_root =
      host->AttachShadowRootForTesting(ShadowRootMode::kOpen);
  shadow_root.SetInnerHTMLWithoutTrustedTypes(R"HTML(
    <style>
      :host { scroll-timeline: --t; }
    </style>
    <slot></slot>
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(IsUseCounted(WebFeature::kCSSTimelineTreeScopeMismatch));
}

TEST_P(CSSAnimationsTest, CSSTimelineTreeScopeMismatch_NoCount) {
  ScopedCSSTreeScopedScrollTimelineForTest scoped_feature(true);

  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes --anim { to { opacity: 1; } }
      #scroller { scroll-timeline: --t; }
      #target {
        animation: --anim 1s;
        animation-timeline: --t;
      }
    </style>
    <div id="scroller">
      <div id="target"></div>
    </div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(IsUseCounted(WebFeature::kCSSTimelineTreeScopeMismatch));
}

TEST_P(CSSAnimationsTest, SVGColorAnimationVisitedCurrentColor) {
  SetBodyInnerHTML(R"HTML(
    <style>
      a:link { color: rgb(0, 255, 0); }
      a:visited { color: rgb(255, 0, 0); }

      @keyframes anim_flood { from, to { flood-color: currentColor; } }
      @keyframes anim_lighting { from, to { lighting-color: currentColor; } }
      @keyframes anim_stop { from, to { stop-color: currentColor; } }

      .probe_flood { color: inherit; animation: anim_flood 1s paused; }
      .probe_lighting { color: inherit; animation: anim_lighting 1s paused; }
      .probe_stop { color: inherit; animation: anim_stop 1s paused; }
    </style>
    <a id="visited" href="">
      <svg>
        <filter>
          <feFlood id="flood_visited" class="probe_flood"></feFlood>
          <feDiffuseLighting id="lighting_visited" class="probe_lighting">
            <fePointLight x="0" y="0" z="0"></fePointLight>
          </feDiffuseLighting>
        </filter>
        <linearGradient>
          <stop id="stop_visited" class="probe_stop"></stop>
        </linearGradient>
      </svg>
    </a>
    <a id="unvisited" href="http://unvisited.example.com">
      <svg>
        <filter>
          <feFlood id="flood_unvisited" class="probe_flood"></feFlood>
          <feDiffuseLighting id="lighting_unvisited" class="probe_lighting">
            <fePointLight x="0" y="0" z="0"></fePointLight>
          </feDiffuseLighting>
        </filter>
        <linearGradient>
          <stop id="stop_unvisited" class="probe_stop"></stop>
        </linearGradient>
      </svg>
    </a>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  auto* window = GetDocument().domWindow();
  Element* flood_visited = GetElementById("flood_visited");
  Element* flood_unvisited = GetElementById("flood_unvisited");
  Element* lighting_visited = GetElementById("lighting_visited");
  Element* lighting_unvisited = GetElementById("lighting_unvisited");
  Element* stop_visited = GetElementById("stop_visited");
  Element* stop_unvisited = GetElementById("stop_unvisited");

  EXPECT_EQ(
      window->getComputedStyle(flood_unvisited)
          ->getPropertyValue("flood-color"),
      window->getComputedStyle(flood_visited)->getPropertyValue("flood-color"));
  EXPECT_EQ(
      window->getComputedStyle(flood_visited)->getPropertyValue("flood-color"),
      "rgb(0, 255, 0)");

  EXPECT_EQ(window->getComputedStyle(lighting_unvisited)
                ->getPropertyValue("lighting-color"),
            window->getComputedStyle(lighting_visited)
                ->getPropertyValue("lighting-color"));
  EXPECT_EQ(window->getComputedStyle(lighting_visited)
                ->getPropertyValue("lighting-color"),
            "rgb(0, 255, 0)");

  EXPECT_EQ(
      window->getComputedStyle(stop_unvisited)->getPropertyValue("stop-color"),
      window->getComputedStyle(stop_visited)->getPropertyValue("stop-color"));
  EXPECT_EQ(
      window->getComputedStyle(stop_visited)->getPropertyValue("stop-color"),
      "rgb(0, 255, 0)");
}

TEST_P(CSSAnimationsTest, SVGColorTransitionVisitedCurrentColor) {
  SetBodyInnerHTML(R"HTML(
    <style>
      a:link { color: rgb(0, 255, 0); }
      a:visited { color: rgb(255, 0, 0); }

      .probe_flood {
        color: inherit;
        flood-color: rgb(0, 0, 255);
        transition: flood-color 10s steps(2, start);
      }
      .probe_lighting {
        color: inherit;
        lighting-color: rgb(0, 0, 255);
        transition: lighting-color 10s steps(2, start);
      }
      .probe_stop {
        color: inherit;
        stop-color: rgb(0, 0, 255);
        transition: stop-color 10s steps(2, start);
      }
      .transition_active {
        flood-color: currentColor;
        lighting-color: currentColor;
        stop-color: currentColor;
      }
    </style>
    <a id="visited" href="">
      <svg>
        <filter>
          <feFlood class="probe_flood" id="flood_visited"></feFlood>
          <feDiffuseLighting class="probe_lighting" id="lighting_visited">
            <fePointLight x="0" y="0" z="0"></fePointLight>
          </feDiffuseLighting>
        </filter>
        <linearGradient>
          <stop class="probe_stop" id="stop_visited"></stop>
        </linearGradient>
      </svg>
    </a>
    <a id="unvisited" href="http://unvisited.example.com">
      <svg>
        <filter>
          <feFlood class="probe_flood" id="flood_unvisited"></feFlood>
          <feDiffuseLighting class="probe_lighting" id="lighting_unvisited">
            <fePointLight x="0" y="0" z="0"></fePointLight>
          </feDiffuseLighting>
        </filter>
        <linearGradient>
          <stop class="probe_stop" id="stop_unvisited"></stop>
        </linearGradient>
      </svg>
    </a>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* flood_visited = GetElementById("flood_visited");
  Element* flood_unvisited = GetElementById("flood_unvisited");
  Element* lighting_visited = GetElementById("lighting_visited");
  Element* lighting_unvisited = GetElementById("lighting_unvisited");
  Element* stop_visited = GetElementById("stop_visited");
  Element* stop_unvisited = GetElementById("stop_unvisited");

  flood_visited->classList().Add(AtomicString("transition_active"));
  flood_unvisited->classList().Add(AtomicString("transition_active"));
  lighting_visited->classList().Add(AtomicString("transition_active"));
  lighting_unvisited->classList().Add(AtomicString("transition_active"));
  stop_visited->classList().Add(AtomicString("transition_active"));
  stop_unvisited->classList().Add(AtomicString("transition_active"));

  UpdateAllLifecyclePhasesForTest();

  auto* window = GetDocument().domWindow();
  EXPECT_EQ(
      window->getComputedStyle(flood_unvisited)
          ->getPropertyValue("flood-color"),
      window->getComputedStyle(flood_visited)->getPropertyValue("flood-color"));
  EXPECT_EQ(
      window->getComputedStyle(flood_visited)->getPropertyValue("flood-color"),
      "rgb(0, 128, 128)");

  EXPECT_EQ(window->getComputedStyle(lighting_unvisited)
                ->getPropertyValue("lighting-color"),
            window->getComputedStyle(lighting_visited)
                ->getPropertyValue("lighting-color"));
  EXPECT_EQ(window->getComputedStyle(lighting_visited)
                ->getPropertyValue("lighting-color"),
            "rgb(0, 128, 128)");

  EXPECT_EQ(
      window->getComputedStyle(stop_unvisited)->getPropertyValue("stop-color"),
      window->getComputedStyle(stop_visited)->getPropertyValue("stop-color"));
  EXPECT_EQ(
      window->getComputedStyle(stop_visited)->getPropertyValue("stop-color"),
      "rgb(0, 128, 128)");
}

class AnimatedSourceTest
    : public RenderingTest,
      private ScopedTrackAnimatedSourcesForTest,
      private ScopedTrackAnimatedSourcesForInheritedPropertiesForTest {
 public:
  AnimatedSourceTest()
      : RenderingTest(base::test::TaskEnvironment::TimeSource::MOCK_TIME),
        ScopedTrackAnimatedSourcesForTest(true),
        ScopedTrackAnimatedSourcesForInheritedPropertiesForTest(true) {}

  void SetUp() override {
    RenderingTest::SetUp();
    GetAnimationClock().ResetTimeForTesting();
    GetDocument().Timeline().ResetForTesting();
    // Advance timer to document time.
    AdvanceClock(
        base::Seconds(GetDocument().Timeline().ZeroTime().InSecondsF()));
  }

 protected:
  // Starts an animation of `property` on `element` and updates style.
  Animation* Animate(Element* element,
                     CSSPropertyID property,
                     const String& from,
                     const String& to = String()) {
    auto* effect = animation_test_helpers::CreateSimpleKeyframeEffectForTest(
        element, property, from, to.IsNull() ? from : to);
    Animation* animation = GetDocument().Timeline().Play(effect);
    GetDocument().GetPendingAnimations().Update(nullptr, true);
    UpdateAllLifecyclePhasesForTest();
    return animation;
  }

  // Returns the recorded animation source for `property` on `element`.
  AnimatedSource SourceFor(Element* element, CSSPropertyID property) {
    return element->GetComputedStyle()->GetAnimatedSource(property);
  }
};

// Behavior every property marked tracks_animated_source must satisfy.
// Properties opted in through css_properties.json5 are picked up automatically
// without changes to this file: the animated value is taken from the initial
// style, so no per-property values are needed here.
class AnimatedSourcePropertyTest
    : public AnimatedSourceTest,
      public testing::WithParamInterface<CSSPropertyID> {
 protected:
  // An animatable value for GetParam().
  String Value() const {
    return ComputedStyleUtils::ComputedPropertyValue(
               CSSProperty::Get(GetParam()),
               ComputedStyle::GetInitialStyleSingleton())
        ->CssText();
  }
};

namespace {

// All properties opted into tracks_animated_source in css_properties.json5.
std::vector<CSSPropertyID> AnimatedSourceProperties() {
  std::vector<CSSPropertyID> tracked;
  for (CSSPropertyID id : CSSPropertyIDList()) {
    if (GetAnimatedSourceProperty(id).has_value()) {
      tracked.push_back(id);
    }
  }
  return tracked;
}

// gtest-safe test suffix for a property, e.g. "transform".
std::string AnimatedSourcePropertyName(
    const testing::TestParamInfo<CSSPropertyID>& info) {
  const StringView property_name =
      CSSProperty::Get(info.param).GetPropertyName();
  std::string name(std::from_range, property_name.Span8());
  std::replace(name.begin(), name.end(), '-', '_');
  return name;
}

}  // namespace

INSTANTIATE_TEST_SUITE_P(All,
                         AnimatedSourcePropertyTest,
                         testing::ValuesIn(AnimatedSourceProperties()),
                         AnimatedSourcePropertyName);

TEST_P(AnimatedSourcePropertyTest, Lifecycle) {
  SetBodyInnerHTML("<div id=animator></div>");
  Element* animator = GetElementById("animator");
  Animation* animation = Animate(animator, GetParam(), Value());
  // The animated computed value should be attributed to animator.
  EXPECT_TRUE(
      SourceFor(animator, GetParam()).animated_source.IsOwnedBy(*animator));

  // Cancel the animation. Since the static value reapplies, the source
  // should be cleared.
  animation->cancel();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(SourceFor(animator, GetParam()).animated_source.IsValid());
}

TEST_P(AnimatedSourcePropertyTest, InheritPropagatesSource) {
  SetBodyInnerHTML("<div id=animator><div id=child></div></div>");
  Element* animator = GetElementById("animator");
  Element* child = GetElementById("child");
  // Give child an explicit 'inherit' so it copies the animated value.
  child->SetInlineStyleProperty(GetParam(), "inherit");
  Animate(animator, GetParam(), Value());

  // 'inherit' should carry the source to child whether or not the property
  // inherits by default.
  EXPECT_TRUE(
      SourceFor(child, GetParam()).animated_source.IsOwnedBy(*animator));
}

TEST_P(AnimatedSourcePropertyTest, StartDelay) {
  SetBodyInnerHTML("<div id=target></div>");
  Element* target = GetElementById("target");

  auto* effect = animation_test_helpers::CreateSimpleKeyframeEffectForTest(
      target, GetParam(), Value(), Value());
  Timing timing;
  timing.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(10);
  timing.start_delay = Timing::Delay(ANIMATION_TIME_DELTA_FROM_SECONDS(5));
  effect->UpdateSpecifiedTiming(timing);
  Animation* animation = GetDocument().Timeline().Play(effect);
  UpdateAllLifecyclePhasesForTest();

  // During start delay (time = 0), the effect is not yet active, so no source
  // is recorded.
  EXPECT_FALSE(SourceFor(target, GetParam()).animated_source.IsValid());

  // Advance time past start delay (to 6s). The effect is now active.
  animation->setCurrentTime(MakeGarbageCollected<V8CSSNumberish>(6000),
                            ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(SourceFor(target, GetParam()).animated_source.IsOwnedBy(*target));
  EXPECT_FALSE(SourceFor(target, GetParam()).has_untracked_dependencies);
}

TEST_P(AnimatedSourcePropertyTest, ImportantRuleWinsOverAnimation) {
  SetBodyInnerHTML("<style>#target { " +
                   CSSProperty::Get(GetParam()).GetPropertyNameString() + ": " +
                   Value() + " !important }</style><div id=target></div>");
  Element* target = GetElementById("target");
  Animate(target, GetParam(), Value());
  EXPECT_FALSE(SourceFor(target, GetParam()).animated_source.IsValid());
}

TEST_P(AnimatedSourcePropertyTest, InheritedSourcePropagatesIndependently) {
  const CSSProperty& property = CSSProperty::Get(GetParam());
  if (!property.IsIndependent()) {
    GTEST_SKIP() << "Only applies to independent inherited properties";
  }
  SetBodyInnerHTML("<style>#declares { " + property.GetPropertyNameString() +
                   ": " + Value() +
                   " }</style>"
                   "<div id=parent>"
                   "  <div id=inherits></div>"
                   "  <div id=declares></div>"
                   "</div>");
  Element* parent = GetElementById("parent");
  Element* inherits = GetElementById("inherits");
  Element* declares = GetElementById("declares");

  unsigned count = GetStyleEngine().StyleForElementCount();
  Animation* animation = Animate(parent, GetParam(), Value());
  EXPECT_EQ(1u, GetStyleEngine().StyleForElementCount() - count);
  EXPECT_TRUE(
      SourceFor(inherits, GetParam()).animated_source.IsOwnedBy(*parent));
  EXPECT_FALSE(SourceFor(declares, GetParam()).animated_source.IsValid());

  count = GetStyleEngine().StyleForElementCount();
  animation->cancel();
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(1u, GetStyleEngine().StyleForElementCount() - count);
  EXPECT_FALSE(SourceFor(inherits, GetParam()).animated_source.IsValid());
}

// Transition coverage uses fixed properties: starting a transition requires
// two distinct computed values, which cannot be derived generically for an
// arbitrary property. The transition handling under test does not branch per
// property, so per-property coverage adds nothing here.
TEST_F(AnimatedSourceTest, Transitions) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #target { transition: transform 100s; transform: scale(1); }
      #target.changed { transform: scale(2); }
    </style>
    <div id=target></div>
  )HTML");
  Element* target = GetElementById("target");
  // Start the transitions by changing the class.
  target->setAttribute(html_names::kClassAttr, AtomicString("changed"));
  UpdateAllLifecyclePhasesForTest();

  AnimatedSource transform_source =
      SourceFor(target, CSSPropertyID::kTransform);
  EXPECT_TRUE(transform_source.animated_source.IsOwnedBy(*target));
  EXPECT_FALSE(transform_source.has_untracked_dependencies);
}

TEST_F(AnimatedSourceTest, TransitionWinsOverImportant) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #target { transition: opacity 100s; opacity: 1 !important; }
      #target.changed { opacity: 0 !important; }
    </style>
    <div id=target></div>
  )HTML");
  Element* target = GetElementById("target");
  target->setAttribute(html_names::kClassAttr, AtomicString("changed"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(SourceFor(target, CSSPropertyID::kOpacity)
                  .animated_source.IsOwnedBy(*target));
}

// A rezoomed inherited value goes through ApplyParentValue(): still attributed
// to the animating ancestor, but no longer an exact copy of its value.
// This path only exists for properties with affected_by_zoom, so it is not an
// invariant of every tracked property and stays on transform.
TEST_F(AnimatedSourceTest, RezoomedInheritHasUntrackedDependencies) {
  SetBodyInnerHTML(R"HTML(
    <div id=animator>
      <div id=child style="transform: inherit; zoom: 2"></div>
    </div>
  )HTML");
  Element* animator = GetElementById("animator");
  Element* child = GetElementById("child");
  Animate(animator, CSSPropertyID::kTransform, "translateX(10px)",
          "translateX(20px)");

  AnimatedSource source = SourceFor(child, CSSPropertyID::kTransform);
  EXPECT_TRUE(source.animated_source.IsOwnedBy(*animator));
  EXPECT_TRUE(source.has_untracked_dependencies);
}

// The style adjuster drops backdrop-filter on the root element.
TEST_F(AnimatedSourceTest, RootElementBackdropFilterHasNoSource) {
  Element* root = GetDocument().documentElement();
  Animate(root, CSSPropertyID::kBackdropFilter, "invert(1)");
  EXPECT_FALSE(SourceFor(root, CSSPropertyID::kBackdropFilter)
                   .animated_source.IsValid());
}

TEST_F(AnimatedSourceTest, ColorInheritance) {
  SetBodyInnerHTML(R"HTML(
    <div id=animator>
      <div id=inherited></div>
      <div id=currentcolor style="color: currentColor"></div>
      <div id=declared style="color: green"></div>
      <div id=initial style="color: initial"></div>
    </div>
  )HTML");
  Element* animator = GetElementById("animator");
  Animate(animator, CSSPropertyID::kColor, "red");

  // currentColor is treated as inherit; any other value replaces the parent's.
  EXPECT_TRUE(SourceFor(GetElementById("inherited"), CSSPropertyID::kColor)
                  .animated_source.IsOwnedBy(*animator));
  EXPECT_TRUE(SourceFor(GetElementById("currentcolor"), CSSPropertyID::kColor)
                  .animated_source.IsOwnedBy(*animator));
  EXPECT_FALSE(SourceFor(GetElementById("declared"), CSSPropertyID::kColor)
                   .animated_source.IsValid());
  EXPECT_FALSE(SourceFor(GetElementById("initial"), CSSPropertyID::kColor)
                   .animated_source.IsValid());
}

// Highlight styles resolve currentColor against the originating element, so
// the source is not tracked on them.
TEST_F(AnimatedSourceTest, HighlightCurrentColorIsNotTracked) {
  SetBodyInnerHTML(R"HTML(
    <style>#animator::selection { color: currentColor; }</style>
    <div id=animator></div>
  )HTML");
  Element* animator = GetElementById("animator");
  Animate(animator, CSSPropertyID::kColor, "red");
  EXPECT_FALSE(animator->GetComputedStyle()
                   ->HighlightData()
                   .Selection()
                   ->GetAnimatedSource(CSSPropertyID::kColor)
                   .IsValid());
}

// currentColor inside a color function is resolved against the parent's
// color, so the value is derived from the source's but not a copy of it.
TEST_F(AnimatedSourceTest, ColorMixHasUntrackedDependencies) {
  SetBodyInnerHTML(R"HTML(
    <div id=animator>
      <div id=child
           style="color: color-mix(in srgb, currentColor, black)">
        <div id=inherited></div>
        <div id=explicit style="color: inherit"></div>
      </div>
    </div>
  )HTML");
  Element* animator = GetElementById("animator");
  Animate(animator, CSSPropertyID::kColor, "red");

  AnimatedSource source =
      SourceFor(GetElementById("child"), CSSPropertyID::kColor);
  EXPECT_TRUE(source.animated_source.IsOwnedBy(*animator));
  EXPECT_TRUE(source.has_untracked_dependencies);

  // Descendants inheriting the derived color keep its untracked dependencies.
  EXPECT_EQ(source,
            SourceFor(GetElementById("inherited"), CSSPropertyID::kColor));
  EXPECT_EQ(source,
            SourceFor(GetElementById("explicit"), CSSPropertyID::kColor));
}

// preserve-parent-color inherits the parent's used (forced) color rather than
// its computed one.
TEST_F(AnimatedSourceTest, PreserveParentColorHasUntrackedDependencies) {
  ColorSchemeHelper color_scheme_helper(GetDocument());
  color_scheme_helper.SetInForcedColors(GetDocument(), true);
  SetBodyInnerHTML(R"HTML(
    <div id=animator>
      <div id=child style="forced-color-adjust: preserve-parent-color"></div>
    </div>
  )HTML");
  Element* animator = GetElementById("animator");
  Animate(animator, CSSPropertyID::kColor, "red");

  AnimatedSource source =
      SourceFor(GetElementById("child"), CSSPropertyID::kColor);
  EXPECT_TRUE(source.animated_source.IsOwnedBy(*animator));
  EXPECT_TRUE(source.has_untracked_dependencies);
}

TEST_P(CSSAnimationsTest, AttrTaintedRegisteredPropertyNeutralKeyframe) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @property --n {
        syntax: "<number>";
        inherits: false;
        initial-value: 0;
      }
      @keyframes hold {
        to { --n: 0; }
      }
      #target {
        --n: attr(data-value type(<number>));
        animation: hold 1000s linear paused;
      }
      #control {
        --n: 42;
        animation: hold 1000s linear paused;
      }
    </style>
    <div id="target" data-value="42"></div>
    <div id="control"></div>
  )HTML");

  Element* target = GetElementById("target");
  EXPECT_TRUE(target);
  const CSSVariableData* target_data =
      target ? target->GetComputedStyle()->GetVariableData(AtomicString("--n"))
             : nullptr;
  EXPECT_TRUE(target_data);
  if (target_data) {
    EXPECT_TRUE(target_data->IsAttrTainted());
  }

  Element* control = GetElementById("control");
  EXPECT_TRUE(control);
  const CSSVariableData* control_data =
      control
          ? control->GetComputedStyle()->GetVariableData(AtomicString("--n"))
          : nullptr;
  EXPECT_TRUE(control_data);
  if (control_data) {
    EXPECT_FALSE(control_data->IsAttrTainted());
  }
}

TEST_P(CSSAnimationsTest, AttrTaintedRegisteredPropertyNeutralEndKeyframe) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @property --n {
        syntax: "<number>";
        inherits: false;
        initial-value: 0;
      }
      @keyframes hold_end {
        from { --n: 0; }
      }
      #target {
        --n: attr(data-value type(<number>));
        animation: hold_end 1000s linear paused;
      }
      #control {
        --n: 42;
        animation: hold_end 1000s linear paused;
      }
    </style>
    <div id="target" data-value="42"></div>
    <div id="control"></div>
  )HTML");

  Element* target = GetElementById("target");
  EXPECT_TRUE(target);
  const CSSVariableData* target_data =
      target ? target->GetComputedStyle()->GetVariableData(AtomicString("--n"))
             : nullptr;
  EXPECT_TRUE(target_data);
  if (target_data) {
    EXPECT_TRUE(target_data->IsAttrTainted());
  }

  Element* control = GetElementById("control");
  EXPECT_TRUE(control);
  const CSSVariableData* control_data =
      control
          ? control->GetComputedStyle()->GetVariableData(AtomicString("--n"))
          : nullptr;
  EXPECT_TRUE(control_data);
  if (control_data) {
    EXPECT_FALSE(control_data->IsAttrTainted());
  }
}

TEST_P(CSSAnimationsTest, AttrTaintedRegisteredPropertyKeyframeValue) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @property --n {
        syntax: "<number>";
        inherits: false;
        initial-value: 0;
      }
      @keyframes anim {
        from { --n: attr(data-value type(<number>)); }
        to { --n: 100; }
      }
      #target {
        animation: anim 1000s linear paused;
      }
    </style>
    <div id="target" data-value="42"></div>
  )HTML");

  Element* target = GetElementById("target");
  EXPECT_TRUE(target);
  const CSSVariableData* data =
      target ? target->GetComputedStyle()->GetVariableData(AtomicString("--n"))
             : nullptr;
  EXPECT_TRUE(data);
  if (data) {
    EXPECT_TRUE(data->IsAttrTainted());
  }
}

TEST_P(CSSAnimationsTest,
       AttrTaintedRegisteredPropertyVariableReferenceKeyframe) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @property --n {
        syntax: "<number>";
        inherits: false;
        initial-value: 0;
      }
      @keyframes anim_var {
        from { --n: var(--src); }
        to { --n: 100; }
      }
      #target {
        --src: attr(data-value type(<number>));
        animation: anim_var 1000s linear paused;
      }
    </style>
    <div id="target" data-value="42"></div>
  )HTML");

  Element* target = GetElementById("target");
  EXPECT_TRUE(target);
  const CSSVariableData* data =
      target ? target->GetComputedStyle()->GetVariableData(AtomicString("--n"))
             : nullptr;
  EXPECT_TRUE(data);
  if (data) {
    EXPECT_TRUE(data->IsAttrTainted());
  }
}

TEST_P(CSSAnimationsTest, AttrTaintedRegisteredPropertyCompositionAdd) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @property --n {
        syntax: "<number>";
        inherits: false;
        initial-value: 0;
      }
      @keyframes add_anim {
        from { --n: 0; }
        to { --n: 0; }
      }
      #target {
        --n: attr(data-value type(<number>));
        animation: add_anim 1000s linear paused;
        animation-composition: add;
      }
    </style>
    <div id="target" data-value="42"></div>
  )HTML");

  Element* target = GetElementById("target");
  EXPECT_TRUE(target);
  const CSSVariableData* data =
      target ? target->GetComputedStyle()->GetVariableData(AtomicString("--n"))
             : nullptr;
  EXPECT_TRUE(data);
  if (data) {
    EXPECT_TRUE(data->IsAttrTainted());
  }
}

TEST_P(CSSAnimationsTest, AttrTaintedRegisteredPropertyLength) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @property --p {
        syntax: "<length>";
        inherits: false;
        initial-value: 0px;
      }
      @keyframes hold_length {
        to { --p: 0px; }
      }
      #target {
        --p: attr(data-value type(<length>));
        animation: hold_length 1000s linear paused;
      }
    </style>
    <div id="target" data-value="42px"></div>
  )HTML");

  Element* target = GetElementById("target");
  EXPECT_TRUE(target);
  const CSSVariableData* data =
      target ? target->GetComputedStyle()->GetVariableData(AtomicString("--p"))
             : nullptr;
  EXPECT_TRUE(data);
  if (data) {
    EXPECT_TRUE(data->IsAttrTainted());
  }
}

TEST_P(CSSAnimationsTest, AttrTaintedInheritedRegisteredProperty) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @property --n {
        syntax: "<number>";
        inherits: true;
        initial-value: 0;
      }
      @keyframes hold_inherit {
        from { --n: inherit; }
        to { --n: 100; }
      }
      #parent {
        --n: attr(data-value type(<number>));
      }
      #target {
        animation: hold_inherit 1000s linear paused;
      }
    </style>
    <div id="parent" data-value="42">
      <div id="target"></div>
    </div>
  )HTML");

  Element* target = GetElementById("target");
  EXPECT_TRUE(target);
  const CSSVariableData* data =
      target ? target->GetComputedStyle()->GetVariableData(AtomicString("--n"))
             : nullptr;
  EXPECT_TRUE(data);
  if (data) {
    EXPECT_TRUE(data->IsAttrTainted());
  }
}

TEST_P(CSSAnimationsTest, ReplaceAnimationWithoutAttrDoesNotTaint) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @property --n {
        syntax: "<number>";
        inherits: false;
        initial-value: 0;
      }
      @keyframes replace_anim {
        from { --n: 10; }
        to { --n: 20; }
      }
      #target {
        --n: attr(data-value type(<number>));
        animation: replace_anim 1000s linear paused;
      }
    </style>
    <div id="target" data-value="42"></div>
  )HTML");

  Element* target = GetElementById("target");
  EXPECT_TRUE(target);
  const CSSVariableData* data =
      target ? target->GetComputedStyle()->GetVariableData(AtomicString("--n"))
             : nullptr;
  EXPECT_TRUE(data);
  if (data) {
    EXPECT_FALSE(data->IsAttrTainted());
  }
}

TEST_P(CSSAnimationsTest, AttrTaintedStyleQueryUrlBlocking) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @property --n {
        syntax: "<number>";
        inherits: false;
        initial-value: 0;
      }
      @keyframes hold {
        to { --n: 0; }
      }
      #target {
        --n: attr(data-value type(<number>));
        animation: hold 1000s linear paused;
        background-image: if(style(--n >= 40):
                            url(https://example.com/test.png); else: none);
      }
      #control {
        --n: 42;
        animation: hold 1000s linear paused;
        background-image: if(style(--n >= 40):
                            url(https://example.com/test.png); else: none);
      }
    </style>
    <div id="target" data-value="42"></div>
    <div id="control"></div>
  )HTML");

  Element* target = GetElementById("target");
  EXPECT_TRUE(target);
  if (target && target->GetComputedStyle()) {
    EXPECT_FALSE(target->GetComputedStyle()->HasBackgroundImage());
  }

  Element* control = GetElementById("control");
  EXPECT_TRUE(control);
  if (control && control->GetComputedStyle()) {
    EXPECT_TRUE(control->GetComputedStyle()->HasBackgroundImage());
  }
}

TEST_P(CSSAnimationsTest, AttrTaintedRegisteredPropertyLengthPercentage) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @property --lp {
        syntax: "<length-percentage>";
        inherits: false;
        initial-value: 0px;
      }
      @keyframes hold_lp {
        to { --lp: 0px; }
      }
      @keyframes add_lp {
        from { --lp: 0px; }
        to { --lp: 0px; }
      }
      #target {
        --lp: attr(data-value type(<length-percentage>));
        animation: hold_lp 1000s linear paused;
        background-image: if(style(--lp >= 40px):
                            url(https://example.com/test.png); else: none);
      }
      #target_add {
        --lp: attr(data-value type(<length-percentage>));
        animation: add_lp 1000s linear paused;
        animation-composition: add;
      }
      #control {
        --lp: 42px;
        animation: hold_lp 1000s linear paused;
        background-image: if(style(--lp >= 40px):
                            url(https://example.com/test.png); else: none);
      }
    </style>
    <div id="target" data-value="42px"></div>
    <div id="target_add" data-value="42px"></div>
    <div id="control"></div>
  )HTML");

  Element* target = GetElementById("target");
  ASSERT_TRUE(target);
  ASSERT_TRUE(target->GetComputedStyle());
  const CSSVariableData* target_data =
      target->GetComputedStyle()->GetVariableData(AtomicString("--lp"));
  ASSERT_TRUE(target_data);
  EXPECT_TRUE(target_data->IsAttrTainted());
  EXPECT_FALSE(target->GetComputedStyle()->HasBackgroundImage());

  Element* target_add = GetElementById("target_add");
  ASSERT_TRUE(target_add);
  ASSERT_TRUE(target_add->GetComputedStyle());
  const CSSVariableData* add_data =
      target_add->GetComputedStyle()->GetVariableData(AtomicString("--lp"));
  ASSERT_TRUE(add_data);
  EXPECT_TRUE(add_data->IsAttrTainted());

  Element* control = GetElementById("control");
  ASSERT_TRUE(control);
  ASSERT_TRUE(control->GetComputedStyle());
  const CSSVariableData* control_data =
      control->GetComputedStyle()->GetVariableData(AtomicString("--lp"));
  ASSERT_TRUE(control_data);
  EXPECT_FALSE(control_data->IsAttrTainted());
  EXPECT_TRUE(control->GetComputedStyle()->HasBackgroundImage());
}

TEST_P(CSSAnimationsTest, AttrTaintedRegisteredPropertyTransform) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @property --t {
        syntax: "<transform-list>";
        inherits: false;
        initial-value: translateX(0px);
      }
      @property --tf {
        syntax: "<transform-function>";
        inherits: false;
        initial-value: translateX(0px);
      }
      @keyframes hold_transform {
        to {
          --t: translateX(0px);
          --tf: translateX(0px);
        }
      }
      #target {
        --t: attr(data-value type(<transform-list>));
        --tf: attr(data-value type(<transform-function>));
        animation: hold_transform 1000s linear paused;
      }
      #control {
        --t: translateX(42px);
        --tf: translateX(42px);
        animation: hold_transform 1000s linear paused;
      }
    </style>
    <div id="target" data-value="translateX(42px)"></div>
    <div id="control"></div>
  )HTML");

  Element* target = GetElementById("target");
  ASSERT_TRUE(target);
  ASSERT_TRUE(target->GetComputedStyle());
  const CSSVariableData* target_t =
      target->GetComputedStyle()->GetVariableData(AtomicString("--t"));
  ASSERT_TRUE(target_t);
  EXPECT_TRUE(target_t->IsAttrTainted());
  const CSSVariableData* target_tf =
      target->GetComputedStyle()->GetVariableData(AtomicString("--tf"));
  ASSERT_TRUE(target_tf);
  EXPECT_TRUE(target_tf->IsAttrTainted());

  Element* control = GetElementById("control");
  ASSERT_TRUE(control);
  ASSERT_TRUE(control->GetComputedStyle());
  const CSSVariableData* control_t =
      control->GetComputedStyle()->GetVariableData(AtomicString("--t"));
  ASSERT_TRUE(control_t);
  EXPECT_FALSE(control_t->IsAttrTainted());
  const CSSVariableData* control_tf =
      control->GetComputedStyle()->GetVariableData(AtomicString("--tf"));
  ASSERT_TRUE(control_tf);
  EXPECT_FALSE(control_tf->IsAttrTainted());
}

TEST_P(CSSAnimationsTest, AttrTaintedRegisteredPropertyCustomList) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @property --l {
        syntax: "<number>+";
        inherits: false;
        initial-value: 0;
      }
      @keyframes add_keyframe_attr {
        from { --l: attr(data-value type(<number>+)); }
        to { --l: attr(data-value type(<number>+)); }
      }
      @keyframes hold_list {
        to { --l: 0; }
      }
      @keyframes add_untainted {
        from { --l: 10; }
        to { --l: 10; }
      }
      #target_keyframe {
        --l: 1;
        animation: add_keyframe_attr 1000s linear paused;
        animation-composition: add;
      }
      #target_underlying {
        --l: attr(data-value type(<number>+));
        animation: hold_list 1000s linear paused;
      }
      #target_underlying_mismatch {
        --l: attr(data-multi type(<number>+));
        animation: add_untainted 1000s linear paused;
        animation-composition: add;
      }
      #control {
        --l: 1;
        animation: add_untainted 1000s linear paused;
        animation-composition: add;
      }
    </style>
    <div id="target_keyframe" data-value="42"></div>
    <div id="target_underlying" data-value="42"></div>
    <div id="target_underlying_mismatch" data-multi="10 20"></div>
    <div id="control" data-value="42"></div>
  )HTML");

  Element* target_keyframe = GetElementById("target_keyframe");
  ASSERT_TRUE(target_keyframe);
  ASSERT_TRUE(target_keyframe->GetComputedStyle());
  const CSSVariableData* keyframe_data =
      target_keyframe->GetComputedStyle()->GetVariableData(AtomicString("--l"));
  ASSERT_TRUE(keyframe_data);
  EXPECT_TRUE(keyframe_data->IsAttrTainted());

  Element* target_underlying = GetElementById("target_underlying");
  ASSERT_TRUE(target_underlying);
  ASSERT_TRUE(target_underlying->GetComputedStyle());
  const CSSVariableData* underlying_data =
      target_underlying->GetComputedStyle()->GetVariableData(
          AtomicString("--l"));
  ASSERT_TRUE(underlying_data);
  EXPECT_TRUE(underlying_data->IsAttrTainted());

  Element* target_mismatch = GetElementById("target_underlying_mismatch");
  ASSERT_TRUE(target_mismatch);
  ASSERT_TRUE(target_mismatch->GetComputedStyle());
  const CSSVariableData* mismatch_data =
      target_mismatch->GetComputedStyle()->GetVariableData(AtomicString("--l"));
  ASSERT_TRUE(mismatch_data);
  EXPECT_TRUE(mismatch_data->IsAttrTainted());

  Element* control = GetElementById("control");
  ASSERT_TRUE(control);
  ASSERT_TRUE(control->GetComputedStyle());
  const CSSVariableData* control_data =
      control->GetComputedStyle()->GetVariableData(AtomicString("--l"));
  ASSERT_TRUE(control_data);
  EXPECT_FALSE(control_data->IsAttrTainted());

  // Dynamically updating the underlying list value to an attr()-tainted value
  // of the same length must invalidate the conversion cache and mark the
  // animated property as tainted.
  control->setAttribute(html_names::kStyleAttr,
                        AtomicString("--l: attr(data-value type(<number>+))"));
  UpdateAllLifecyclePhasesForTest();
  control_data =
      control->GetComputedStyle()->GetVariableData(AtomicString("--l"));
  ASSERT_TRUE(control_data);
  EXPECT_TRUE(control_data->IsAttrTainted());

  control->setAttribute(html_names::kStyleAttr, AtomicString("--l: 5"));
  UpdateAllLifecyclePhasesForTest();
  control_data =
      control->GetComputedStyle()->GetVariableData(AtomicString("--l"));
  ASSERT_TRUE(control_data);
  EXPECT_FALSE(control_data->IsAttrTainted());
}

TEST_P(CSSAnimationsTest, AttrTaintedRegisteredPropertyFlipInterpolation) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @property --l {
        syntax: "<number>+";
        inherits: false;
        initial-value: 0;
      }
      @property --m {
        syntax: "<number> | <length>";
        inherits: false;
        initial-value: 0;
      }
      @keyframes flip_list {
        from { --l: attr(data-value type(<number>+)); }
        to { --l: 10 20; }
      }
      @keyframes flip_neutral {
        to { --m: 100px; }
      }
      #target_list {
        animation: flip_list 1000s steps(1, start) paused;
      }
      #target_multi {
        --m: attr(data-value type(<number>));
        animation: flip_neutral 1000s steps(1, start) paused;
      }
    </style>
    <div id="target_list" data-value="42"></div>
    <div id="target_multi" data-value="42"></div>
  )HTML");

  Element* target_list = GetElementById("target_list");
  ASSERT_TRUE(target_list);
  ASSERT_TRUE(target_list->GetComputedStyle());
  const CSSVariableData* list_data =
      target_list->GetComputedStyle()->GetVariableData(AtomicString("--l"));
  ASSERT_TRUE(list_data);
  EXPECT_TRUE(list_data->IsAttrTainted());

  Element* target_multi = GetElementById("target_multi");
  ASSERT_TRUE(target_multi);
  ASSERT_TRUE(target_multi->GetComputedStyle());
  const CSSVariableData* multi_data =
      target_multi->GetComputedStyle()->GetVariableData(AtomicString("--m"));
  ASSERT_TRUE(multi_data);
  EXPECT_TRUE(multi_data->IsAttrTainted());
}

TEST_P(CSSAnimationsTest, ColorAnimationUsesIndependentInheritedFastPath) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes anim {
        to {
          color: rgb(200, 200, 200);
        }
      }
      #animator {
        animation: anim 10s linear paused;
      }
    </style>
    <div id="animator">
      <div id="child"></div>
    </div>
  )HTML");
  Animation* animation = GetElementById("animator")->getAnimations()[0];

  unsigned count = GetStyleEngine().StyleForElementCount();
  animation->setCurrentTime(MakeGarbageCollected<V8CSSNumberish>(5000),
                            ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();

  // Only #animator resolves style; #child takes the fast path.
  EXPECT_EQ(1u, GetStyleEngine().StyleForElementCount() - count);
  const ComputedStyle* animator_style =
      GetElementById("animator")->GetComputedStyle();
  const ComputedStyle* child_style =
      GetElementById("child")->GetComputedStyle();
  EXPECT_EQ(animator_style->VisitedDependentColor(GetCSSPropertyColor()),
            child_style->VisitedDependentColor(GetCSSPropertyColor()));
}

TEST_P(CSSAnimationsTest,
       RetargetedAnimationCancellationInvalidatesTargetStyle) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes k1 {
        from { color: rgb(255, 0, 0); }
        to { color: rgb(255, 0, 0); }
      }
      @keyframes k2 {
        from { color: rgb(0, 0, 255); }
        to { color: rgb(0, 0, 255); }
      }
      #owner {
        animation: k1 100s paused, k2 100s paused;
      }
      #local {
        animation: k1 100s paused, k2 100s paused;
      }
      #target {
        color: rgb(0, 128, 0);
      }
    </style>
    <div id="owner"></div>
    <div id="local"></div>
    <div id="target"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* owner = GetElementById("owner");
  Element* local = GetElementById("local");
  Element* target = GetElementById("target");

  // Cancelling a non-retargeted animation on #local must not trigger a
  // redundant extra style recalc on #local during ApplyAnimations().
  unsigned count = GetStyleEngine().StyleForElementCount();
  local->setAttribute(html_names::kStyleAttr,
                      AtomicString("animation-name: k1"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(1u, GetStyleEngine().StyleForElementCount() - count);
  EXPECT_FALSE(GetStyleEngine().HasPendingAnimationStyleRecalcs());
  EXPECT_EQ(
      Color::FromRGB(255, 0, 0),
      local->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  // Retarget #owner's animations to #target.
  HeapVector<Member<Animation>> animations = owner->getAnimations();
  ASSERT_EQ(animations.size(), 2u);
  To<KeyframeEffect>(animations[0]->effect())->setTarget(target);
  To<KeyframeEffect>(animations[1]->effect())->setTarget(target);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(
      Color::FromRGB(0, 0, 255),
      target->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));

  // Cancel k2 on #owner: PostStyleUpdateScope::ApplyAnimations() must not
  // dirty style synchronously, and instead records #target for the next style
  // update so #target picks up k1 before any subsequent layout runs.
  owner->setAttribute(html_names::kStyleAttr,
                      AtomicString("animation-name: k1"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(GetDocument().NeedsLayoutTreeUpdate());
  EXPECT_TRUE(GetStyleEngine().HasPendingAnimationStyleRecalc(*target));

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(GetDocument().NeedsLayoutTreeUpdate());
  EXPECT_FALSE(GetStyleEngine().HasPendingAnimationStyleRecalcs());
  EXPECT_EQ(
      Color::FromRGB(255, 0, 0),
      target->GetComputedStyle()->VisitedDependentColor(GetCSSPropertyColor()));
}

class CSSAnimationsDeathTest : public RenderingTest {
 public:
  CSSAnimationsDeathTest()
      : RenderingTest(MakeGarbageCollected<SingleChildLocalFrameClient>()) {}
};

namespace {

// A shadow host with user-agent manual slotting whose ManuallyAssignSlots()
// hook invokes CSSAnimations::Cancel() on a target element during pass 1 of
// lazy slot assignment recalc. Used by CSSAnimationsDeathTest to trigger a
// reentrant Cancel() call from inside ApplyAnimatedStyle() and
// PostStyleUpdateScope::Apply().
class CancelOnSlotAssignHostElement final : public HTMLDivElement {
 public:
  explicit CancelOnSlotAssignHostElement(Document& document)
      : HTMLDivElement(document) {
    ShadowRoot& root = EnsureUserAgentShadowRoot(SlotAssignmentMode::kManual);
    slot_ = MakeGarbageCollected<HTMLSlotElement>(document);
    root.AppendChild(slot_);
  }

  void CancelOnNextAssign(Element* target) { cancel_target_ = target; }

  void ManuallyAssignSlots() override {
    HeapVector<Member<Node>> nodes;
    for (Node& child : NodeTraversal::ChildrenOf(*this)) {
      if (child.IsSlotable()) {
        nodes.push_back(&child);
      }
    }
    slot_->SetManuallyAssignedNodesForRecalc(nodes);
    if (Element* target = cancel_target_.Release()) {
      target->GetElementAnimations()->CssAnimations().Cancel(
          target->GetDocument());
    }
  }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(slot_);
    visitor->Trace(cancel_target_);
    HTMLDivElement::Trace(visitor);
  }

 private:
  Member<HTMLSlotElement> slot_;
  Member<Element> cancel_target_;
};

CancelOnSlotAssignHostElement* AppendCancelOnSlotAssignHost(
    ContainerNode& parent,
    const String& inner_html) {
  auto* host =
      MakeGarbageCollected<CancelOnSlotAssignHostElement>(parent.GetDocument());
  host->SetInnerHTMLWithoutTrustedTypes(inner_html);
  parent.AppendChild(host);
  return host;
}

}  // namespace

TEST_F(CSSAnimationsDeathTest, CancelForbiddenDuringApplyAnimatedStyle) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes anim {
        from { opacity: 0; }
        to { opacity: 1; }
      }
      #target {
        scroll-timeline-name: --t1, --t2;
        animation: anim 1s linear;
      }
    </style>
  )HTML");

  auto* host = AppendCancelOnSlotAssignHost(
      *GetDocument().body(), "<div><div id=\"target\"></div></div>");
  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target");
  ASSERT_TRUE(target->GetElementAnimations());
  ASSERT_TRUE(target->GetElementAnimations()->CssAnimations().HasTimelines());

  // Triggering a reentrant CSSAnimations::Cancel() during flat-tree timeline
  // lookup in ForEachTimeline must hit the InApplyAnimatedStyle CHECK.
  EXPECT_CHECK_DEATH_WITH(
      {
        host->CancelOnNextAssign(target);
        host->UserAgentShadowRoot()->SetNeedsAssignmentRecalc();
        GetDocument().GetStyleResolver().ResolveStyle(target,
                                                      StyleRecalcContext());
      },
      "InApplyAnimatedStyle");
}

TEST_F(CSSAnimationsDeathTest, CancelForbiddenDuringApplyAnimationUpdate) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #scope {
        timeline-scope: --t;
      }
      #first {
        scroll-timeline-name: --t;
      }
    </style>
    <div id="scope"></div>
  )HTML");

  auto* host = AppendCancelOnSlotAssignHost(
      *GetElementById("scope"),
      "<div id=\"first\"></div><div id=\"second\"></div>");
  UpdateAllLifecyclePhasesForTest();

  Element* first = GetElementById("first");
  Element* second = GetElementById("second");
  ASSERT_TRUE(first->GetElementAnimations());
  ASSERT_TRUE(first->GetElementAnimations()->CssAnimations().HasTimelines());

  // Applying a pending timeline attachment compares flat-tree positions in
  // DeferredTimeline::AttachTimeline; a reentrant CSSAnimations::Cancel()
  // there must hit the InApplyAnimationUpdate CHECK.
  EXPECT_CHECK_DEATH_WITH(
      {
        PostStyleUpdateScope post_style_update_scope(GetDocument());
        second->setAttribute(html_names::kStyleAttr,
                             AtomicString("scroll-timeline-name: --t"));
        GetDocument().GetStyleResolver().ResolveStyle(second,
                                                      StyleRecalcContext());
        host->CancelOnNextAssign(first);
        host->UserAgentShadowRoot()->SetNeedsAssignmentRecalc();
        post_style_update_scope.Apply();
      },
      "InApplyAnimationUpdate");
}

TEST_F(CSSAnimationsDeathTest,
       CancelForbiddenDuringCrossDocumentApplyAnimationUpdate) {
  SetBodyInnerHTML(R"HTML(<iframe></iframe>)HTML");
  SetChildFrameHTML(R"HTML(
    <style>
      #scope {
        timeline-scope: --t;
      }
      #first {
        scroll-timeline-name: --t;
      }
    </style>
    <div id="scope"></div>
  )HTML");

  auto* host = AppendCancelOnSlotAssignHost(
      *ChildDocument().getElementById(AtomicString("scope")),
      "<div id=\"first\"></div><div id=\"second\"></div>");
  UpdateAllLifecyclePhasesForTest();

  Element* first = ChildDocument().getElementById(AtomicString("first"));
  Element* second = ChildDocument().getElementById(AtomicString("second"));
  ASSERT_TRUE(first->GetElementAnimations());
  ASSERT_TRUE(first->GetElementAnimations()->CssAnimations().HasTimelines());

  // PostStyleUpdateScope::current_ is process-wide, so an outer document's
  // PostStyleUpdateScope can apply pending updates belonging to a child
  // document. Verify the child document's StyleEngine also forbids Cancel().
  EXPECT_CHECK_DEATH_WITH(
      {
        PostStyleUpdateScope outer_scope(GetDocument());
        second->setAttribute(html_names::kStyleAttr,
                             AtomicString("scroll-timeline-name: --t"));
        ChildDocument().GetStyleResolver().ResolveStyle(second,
                                                        StyleRecalcContext());
        host->CancelOnNextAssign(first);
        host->UserAgentShadowRoot()->SetNeedsAssignmentRecalc();
        outer_scope.Apply();
      },
      "InApplyAnimationUpdate");
}

TEST_P(CSSAnimationsTest, LayoutTransitionParsingAndSerialization) {
  ScopedLayoutTransitionsForTest enabled(true);
  SetBodyInnerHTML(R"HTML(
    <style>
      #valid {
        transition-property: layout(width), layout(height), layout(inline-size), layout(block-size);
      }
      #shorthand {
        transition: layout(height) 1s linear;
      }
      #invalid1 { transition-property: layout(); }
      #invalid2 { transition-property: layout(color); }
      #invalid3 { transition-property: layout(width, height); }
    </style>
    <div id="valid"></div>
    <div id="shorthand"></div>
    <div id="invalid1"></div>
    <div id="invalid2"></div>
    <div id="invalid3"></div>
  )HTML");

  auto get_transition_property = [&](const char* id) {
    Element* el = GetElementById(id);
    return ComputedStyleUtils::ValueForTransitionProperty(
               el->ComputedStyleRef().Transitions())
        ->CssText();
  };

  EXPECT_EQ(
      "layout(width), layout(height), layout(inline-size), layout(block-size)",
      get_transition_property("valid"));
  EXPECT_EQ("layout(height)", get_transition_property("shorthand"));
  EXPECT_EQ("all", get_transition_property("invalid1"));
  EXPECT_EQ("all", get_transition_property("invalid2"));
  EXPECT_EQ("all", get_transition_property("invalid3"));

  {
    ScopedLayoutTransitionsForTest disabled(false);
    SetBodyInnerHTML(R"HTML(
      <div id="flag_off" style="transition-property: layout(height)"></div>
    )HTML");
    EXPECT_EQ("all", get_transition_property("flag_off"));
  }
}

// TODO(crbug.com/594000167): Add WPT coverage for the conversion-checker
// invalidation tests below once the fix has been merged.
TEST_P(CSSAnimationsTest, RotateConversionCheckersAfterElementDependentAxis) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes anim {
        from, to {
          rotate: calc(sibling-index()) calc(sign(1em - 20px)) 0 90deg;
        }
      }
      #target {
        font-size: 10px;
        animation: anim 10s -5s linear paused;
      }
    </style>
    <div id="container"><div id="target"></div></div>
  )HTML");

  Element* container = GetElementById("container");
  Element* target = GetElementById("target");
  ASSERT_TRUE(container);
  ASSERT_TRUE(target);

  const RotateTransformOperation* rotate = target->GetComputedStyle()->Rotate();
  ASSERT_TRUE(rotate);
  EXPECT_GT(rotate->X(), 0.0);
  EXPECT_LT(rotate->Y(), 0.0);

  // Changing font-size must invalidate the cached keyframe conversion even when
  // an earlier axis component uses sibling-index().
  target->setAttribute(html_names::kStyleAttr, AtomicString("font-size: 30px"));
  UpdateAllLifecyclePhasesForTest();
  rotate = target->GetComputedStyle()->Rotate();
  ASSERT_TRUE(rotate);
  EXPECT_GT(rotate->X(), 0.0);
  EXPECT_GT(rotate->Y(), 0.0);

  // Inserting a preceding sibling must also invalidate the cached conversion.
  double x_before = rotate->X();
  Element* sibling = GetDocument().CreateRawElement(html_names::kDivTag);
  container->insertBefore(sibling, target);
  UpdateAllLifecyclePhasesForTest();
  rotate = target->GetComputedStyle()->Rotate();
  ASSERT_TRUE(rotate);
  EXPECT_GT(rotate->X(), x_before);
}

TEST_P(CSSAnimationsTest, ScaleConversionCheckersAfterElementDependentValue) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes anim {
        from, to {
          scale: calc(sibling-index()) calc(2 + sign(1em - 20px));
        }
      }
      #target {
        font-size: 10px;
        animation: anim 10s -5s linear paused;
      }
    </style>
    <div id="container"><div id="target"></div></div>
  )HTML");

  Element* container = GetElementById("container");
  Element* target = GetElementById("target");
  ASSERT_TRUE(container);
  ASSERT_TRUE(target);

  const ScaleTransformOperation* scale = target->GetComputedStyle()->Scale();
  ASSERT_TRUE(scale);
  EXPECT_NEAR(scale->X(), 1.0, kTolerance);
  EXPECT_NEAR(scale->Y(), 1.0, kTolerance);

  target->setAttribute(html_names::kStyleAttr, AtomicString("font-size: 30px"));
  UpdateAllLifecyclePhasesForTest();
  scale = target->GetComputedStyle()->Scale();
  ASSERT_TRUE(scale);
  EXPECT_NEAR(scale->X(), 1.0, kTolerance);
  EXPECT_NEAR(scale->Y(), 3.0, kTolerance);

  Element* sibling = GetDocument().CreateRawElement(html_names::kDivTag);
  container->insertBefore(sibling, target);
  UpdateAllLifecyclePhasesForTest();
  scale = target->GetComputedStyle()->Scale();
  ASSERT_TRUE(scale);
  EXPECT_NEAR(scale->X(), 2.0, kTolerance);
  EXPECT_NEAR(scale->Y(), 3.0, kTolerance);
}

TEST_P(CSSAnimationsTest, TransformConversionCheckersWithMathAndMatrix) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes anim-angle-number {
        from, to {
          transform: rotate(calc(sign(1em - 20px) * 90deg))
                     scale(calc(2 + sign(1em - 20px)));
        }
      }
      @keyframes anim-matrix {
        from, to {
          transform: matrix(calc(sibling-index()), 0, 0,
                            calc(2 + sign(1em - 20px)), 0, 0);
        }
      }
      @keyframes anim-matrix3d {
        from, to {
          transform: matrix3d(calc(sibling-index()), 0, 0, 0,
                              0, calc(2 + sign(1em - 20px)), 0, 0,
                              0, 0, 1, 0,
                              0, 0, 0, 1);
        }
      }
      .animated {
        font-size: 10px;
      }
      #angle-number {
        animation: anim-angle-number 10s -5s linear paused;
      }
      #matrix {
        animation: anim-matrix 10s -5s linear paused;
      }
      #matrix3d {
        animation: anim-matrix3d 10s -5s linear paused;
      }
    </style>
    <div id="angle-number" class="animated"></div>
    <div id="matrix-container"><div id="matrix" class="animated"></div></div>
    <div id="matrix3d-container"><div id="matrix3d" class="animated"></div></div>
  )HTML");

  auto get_transform_matrix = [](Element* element) {
    gfx::Transform transform;
    element->GetComputedStyle()->Transform().Apply(gfx::SizeF(), transform);
    return transform;
  };

  // Non-length angle and number math functions containing font-relative units.
  Element* angle_number = GetElementById("angle-number");
  ASSERT_TRUE(angle_number);
  const auto& ops_before =
      angle_number->GetComputedStyle()->Transform().Operations();
  ASSERT_EQ(ops_before.size(), 2u);
  EXPECT_NEAR(To<RotateTransformOperation>(ops_before[0].Get())->Angle(), -90.0,
              kTolerance);
  EXPECT_NEAR(To<ScaleTransformOperation>(ops_before[1].Get())->X(), 1.0,
              kTolerance);

  angle_number->setAttribute(html_names::kStyleAttr,
                             AtomicString("font-size: 30px"));
  UpdateAllLifecyclePhasesForTest();
  const auto& ops_after =
      angle_number->GetComputedStyle()->Transform().Operations();
  ASSERT_EQ(ops_after.size(), 2u);
  EXPECT_NEAR(To<RotateTransformOperation>(ops_after[0].Get())->Angle(), 90.0,
              kTolerance);
  EXPECT_NEAR(To<ScaleTransformOperation>(ops_after[1].Get())->X(), 3.0,
              kTolerance);

  // matrix() arguments with sibling-index() and font-relative length units.
  Element* matrix_container = GetElementById("matrix-container");
  Element* matrix_el = GetElementById("matrix");
  ASSERT_TRUE(matrix_container);
  ASSERT_TRUE(matrix_el);
  gfx::Transform matrix = get_transform_matrix(matrix_el);
  EXPECT_NEAR(matrix.rc(0, 0), 1.0, kTolerance);
  EXPECT_NEAR(matrix.rc(1, 1), 1.0, kTolerance);

  matrix_el->setAttribute(html_names::kStyleAttr,
                          AtomicString("font-size: 30px"));
  UpdateAllLifecyclePhasesForTest();
  matrix = get_transform_matrix(matrix_el);
  EXPECT_NEAR(matrix.rc(0, 0), 1.0, kTolerance);
  EXPECT_NEAR(matrix.rc(1, 1), 3.0, kTolerance);

  matrix_container->insertBefore(
      GetDocument().CreateRawElement(html_names::kDivTag), matrix_el);
  UpdateAllLifecyclePhasesForTest();
  matrix = get_transform_matrix(matrix_el);
  EXPECT_NEAR(matrix.rc(0, 0), 2.0, kTolerance);
  EXPECT_NEAR(matrix.rc(1, 1), 3.0, kTolerance);

  // matrix3d() arguments with sibling-index() and font-relative length units.
  Element* matrix3d_container = GetElementById("matrix3d-container");
  Element* matrix3d_el = GetElementById("matrix3d");
  ASSERT_TRUE(matrix3d_container);
  ASSERT_TRUE(matrix3d_el);
  gfx::Transform matrix3d = get_transform_matrix(matrix3d_el);
  EXPECT_NEAR(matrix3d.rc(0, 0), 1.0, kTolerance);
  EXPECT_NEAR(matrix3d.rc(1, 1), 1.0, kTolerance);

  matrix3d_el->setAttribute(html_names::kStyleAttr,
                            AtomicString("font-size: 30px"));
  UpdateAllLifecyclePhasesForTest();
  matrix3d = get_transform_matrix(matrix3d_el);
  EXPECT_NEAR(matrix3d.rc(0, 0), 1.0, kTolerance);
  EXPECT_NEAR(matrix3d.rc(1, 1), 3.0, kTolerance);

  matrix3d_container->insertBefore(
      GetDocument().CreateRawElement(html_names::kDivTag), matrix3d_el);
  UpdateAllLifecyclePhasesForTest();
  matrix3d = get_transform_matrix(matrix3d_el);
  EXPECT_NEAR(matrix3d.rc(0, 0), 2.0, kTolerance);
  EXPECT_NEAR(matrix3d.rc(1, 1), 3.0, kTolerance);
}

TEST_P(CSSAnimationsTest, OpacityConversionCheckersWithRelativeUnits) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes anim {
        from, to {
          opacity: calc(0.5 + 0.5 * sign(1em - 20px));
        }
      }
      #target {
        font-size: 10px;
        animation: anim 10s -5s linear paused;
      }
    </style>
    <div id="target"></div>
  )HTML");

  Element* target = GetElementById("target");
  ASSERT_TRUE(target);
  EXPECT_NEAR(target->GetComputedStyle()->Opacity(), 0.0f, kTolerance);

  target->setAttribute(html_names::kStyleAttr, AtomicString("font-size: 30px"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_NEAR(target->GetComputedStyle()->Opacity(), 1.0f, kTolerance);
}

TEST_P(CSSAnimationsTest, FontVariationSettingsConversionCheckers) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes anim-multi {
        from, to {
          font-variation-settings:
              'wght' calc(sibling-index() * 100),
              'wdth' calc((2 + sign(1em - 20px)) * 100);
        }
      }
      @keyframes anim-single {
        from, to {
          font-variation-settings:
              'wght' calc((sibling-index() + 2 + sign(1em - 20px)) * 100);
        }
      }
      #multi {
        font-size: 10px;
        animation: anim-multi 10s -5s linear paused;
      }
      #single {
        font-size: 10px;
        animation: anim-single 10s -5s linear paused;
      }
    </style>
    <div id="multi-container"><div id="multi"></div></div>
    <div id="single-container"><div id="single"></div></div>
  )HTML");

  Element* multi_container = GetElementById("multi-container");
  Element* multi = GetElementById("multi");
  Element* single = GetElementById("single");
  ASSERT_TRUE(multi_container);
  ASSERT_TRUE(multi);
  ASSERT_TRUE(single);

  const FontVariationSettings* settings =
      multi->GetComputedStyle()->GetFontDescription().VariationSettings();
  ASSERT_TRUE(settings);
  EXPECT_EQ(settings->ToString(), "wdth=100,wght=100");

  multi->setAttribute(html_names::kStyleAttr, AtomicString("font-size: 30px"));
  UpdateAllLifecyclePhasesForTest();
  settings =
      multi->GetComputedStyle()->GetFontDescription().VariationSettings();
  ASSERT_TRUE(settings);
  EXPECT_EQ(settings->ToString(), "wdth=300,wght=100");

  multi_container->insertBefore(
      GetDocument().CreateRawElement(html_names::kDivTag), multi);
  UpdateAllLifecyclePhasesForTest();
  settings =
      multi->GetComputedStyle()->GetFontDescription().VariationSettings();
  ASSERT_TRUE(settings);
  EXPECT_EQ(settings->ToString(), "wdth=300,wght=200");

  settings =
      single->GetComputedStyle()->GetFontDescription().VariationSettings();
  ASSERT_TRUE(settings);
  EXPECT_EQ(settings->ToString(), "wght=200");

  single->setAttribute(html_names::kStyleAttr, AtomicString("font-size: 30px"));
  UpdateAllLifecyclePhasesForTest();
  settings =
      single->GetComputedStyle()->GetFontDescription().VariationSettings();
  ASSERT_TRUE(settings);
  EXPECT_EQ(settings->ToString(), "wght=400");
}

TEST_P(CSSAnimationsTest, ZoomPercentageConversionCheckersWithRelativeUnits) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes anim {
        from, to {
          zoom: calc(100% + sign(1em - 20px) * 50%);
        }
      }
      #target {
        font-size: 10px;
        animation: anim 10s -5s linear paused;
      }
    </style>
    <div id="target"></div>
  )HTML");

  Element* target = GetElementById("target");
  ASSERT_TRUE(target);
  EXPECT_NEAR(target->GetComputedStyle()->EffectiveZoom(), 0.5f, kTolerance);

  target->setAttribute(html_names::kStyleAttr, AtomicString("font-size: 30px"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_NEAR(target->GetComputedStyle()->EffectiveZoom(), 1.5f, kTolerance);
}

TEST_P(CSSAnimationsTest,
       TimeAndResolutionConversionCheckersWithRelativeUnits) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @property --t {
        syntax: "<time>";
        inherits: false;
        initial-value: 0s;
      }
      @property --r {
        syntax: "<resolution>";
        inherits: false;
        initial-value: 1dppx;
      }
      @keyframes anim {
        from, to {
          --t: calc(2s + sign(1em - 20px) * 1s);
          --r: calc(2dppx + sign(1em - 20px) * 1dppx);
        }
      }
      #target {
        font-size: 10px;
        animation: anim 10s -5s linear paused;
      }
    </style>
    <div id="target"></div>
  )HTML");

  Element* target = GetElementById("target");
  ASSERT_TRUE(target);
  const ComputedStyle* style = target->GetComputedStyle();
  const CSSVariableData* t_value = style->GetVariableData(AtomicString("--t"));
  const CSSVariableData* r_value = style->GetVariableData(AtomicString("--r"));
  ASSERT_TRUE(t_value);
  ASSERT_TRUE(r_value);
  EXPECT_EQ(t_value->Serialize(), "1s");
  EXPECT_EQ(r_value->Serialize(), "1dppx");

  target->setAttribute(html_names::kStyleAttr, AtomicString("font-size: 30px"));
  UpdateAllLifecyclePhasesForTest();
  style = target->GetComputedStyle();
  t_value = style->GetVariableData(AtomicString("--t"));
  r_value = style->GetVariableData(AtomicString("--r"));
  ASSERT_TRUE(t_value);
  ASSERT_TRUE(r_value);
  EXPECT_EQ(t_value->Serialize(), "3s");
  EXPECT_EQ(r_value->Serialize(), "3dppx");
}

TEST_P(CSSAnimationsTest, TreeCountingCheckerPreservesSiblingFunctionsFlag) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes anim {
        from, to {
          scale: calc(sibling-index());
        }
      }
      #target {
        animation: anim 10s -5s linear paused;
      }
    </style>
    <div id="container"><div id="target"></div></div>
  )HTML");

  Element* container = GetElementById("container");
  Element* target = GetElementById("target");
  ASSERT_TRUE(container);
  ASSERT_TRUE(target);
  const ComputedStyle* style = target->GetComputedStyle();
  const ScaleTransformOperation* scale = style->Scale();
  ASSERT_TRUE(scale);
  EXPECT_NEAR(scale->X(), 1.0, kTolerance);
  EXPECT_TRUE(style->HasSiblingFunctions());

  // An unrelated style recalc hits the cached TreeCountingChecker without
  // re-converting the keyframe and must preserve HasSiblingFunctions().
  target->setAttribute(html_names::kStyleAttr, AtomicString("color: green"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(target->GetComputedStyle()->HasSiblingFunctions());

  container->insertBefore(GetDocument().CreateRawElement(html_names::kDivTag),
                          target);
  UpdateAllLifecyclePhasesForTest();
  scale = target->GetComputedStyle()->Scale();
  ASSERT_TRUE(scale);
  EXPECT_NEAR(scale->X(), 2.0, kTolerance);
}

TEST_P(CSSAnimationsTest, TransitionKeyframeReSnapshotUpdatesZoomedTranslate) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #target {
        width: 100px;
        height: 100px;
        translate: 10px 0px;
        transition: translate 10s linear;
      }
      #target.moved {
        translate: 100px 0px;
      }
      #target.zoomed {
        zoom: 2;
      }
    </style>
    <div id="target"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target");
  target->setAttribute(html_names::kClassAttr, AtomicString("moved"));
  UpdateAllLifecyclePhasesForTest();

  ASSERT_TRUE(target->GetElementAnimations());
  ASSERT_EQ(1u, target->GetElementAnimations()->Animations().size());
  Animation* animation =
      target->GetElementAnimations()->Animations().begin()->key;
  auto* model = To<KeyframeEffect>(animation->effect())->Model();
  PropertyHandle translate_property(GetCSSPropertyTranslate());

  auto get_snapshot_x = [&](wtf_size_t index) {
    const auto* keyframes =
        model->GetPropertySpecificKeyframes(translate_property);
    EXPECT_TRUE(keyframes);
    const auto* value = To<CompositorKeyframeTransform>(
        (*keyframes)[index]->GetCompositorKeyframeValue());
    EXPECT_TRUE(value);
    gfx::Transform m;
    value->GetTransformOperations().Apply(gfx::SizeF(), m);
    return m.To2dTranslation().x();
  };

  EXPECT_NEAR(10.0f, get_snapshot_x(0), kTolerance);
  EXPECT_NEAR(100.0f, get_snapshot_x(1), kTolerance);

  target->setAttribute(html_names::kClassAttr, AtomicString("moved zoomed"));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_NEAR(20.0f, get_snapshot_x(0), kTolerance);
  EXPECT_NEAR(200.0f, get_snapshot_x(1), kTolerance);
}

// Adding an unrelated @keyframes rule only invalidates animations when
// SelectiveKeyframesRuleInvalidation is disabled.
TEST_P(CSSAnimationsTest, SelectiveKeyframesInvalidationUnrelatedKeyframes) {
  for (bool enabled : {false, true}) {
    SCOPED_TRACE(enabled);
    ScopedSelectiveKeyframesRuleInvalidationForTest scoped_feature(enabled);
    SetBodyInnerHTML(R"HTML(
      <style>
        @keyframes foo { to { margin-left: 100px; } }
        #css { animation: foo 100s linear; }
      </style>
      <div id="css"></div>
      <div id="js"></div>
    )HTML");
    Element* css_target = GetElementById("css");
    Element* js_target = GetElementById("js");
    GetDocument().Timeline().Play(
        animation_test_helpers::CreateSimpleKeyframeEffectForTest(
            js_target, CSSPropertyID::kMarginTop, "0px", "100px"));
    UpdateAllLifecyclePhasesForTest();
    ASSERT_TRUE(css_target->GetElementAnimations());
    EXPECT_FALSE(css_target->GetElementAnimations()->CssAnimations().IsEmpty());
    EXPECT_TRUE(js_target->GetElementAnimations());
    EXPECT_FALSE(css_target->NeedsStyleRecalc());
    EXPECT_FALSE(js_target->NeedsStyleRecalc());

    auto* style = GetDocument().CreateRawElement(html_names::kStyleTag);
    style->setTextContent("@keyframes bar { to { margin-left: 50px; } }");
    GetDocument().body()->AppendChild(style);
    GetStyleEngine().UpdateActiveStyle();
    EXPECT_EQ(!enabled, css_target->NeedsStyleRecalc());
    EXPECT_EQ(!enabled, js_target->NeedsStyleRecalc());
  }
}

// Adding, removing, or renaming @keyframes rules used by a CSS animation
// invalidates it with SelectiveKeyframesRuleInvalidation enabled.
TEST_P(CSSAnimationsTest, SelectiveKeyframesInvalidationChangedKeyframes) {
  ScopedSelectiveKeyframesRuleInvalidationForTest scoped_feature(true);
  SetBodyInnerHTML(R"HTML(
    <style>
      #target { animation: foo 100s linear; }
    </style>
    <style id="foo">
      @keyframes foo { to { margin-left: 100px; } }
    </style>
    <div id="target"></div>
  )HTML");
  Element* target = GetElementById("target");
  auto affects = [target](const CSSProperty& property) {
    Animation* animation =
        (*target->GetElementAnimations()->Animations().begin()).key;
    return To<KeyframeEffect>(animation->effect())
        ->Affects(PropertyHandle(property));
  };
  ASSERT_TRUE(target->GetElementAnimations());
  ASSERT_EQ(1u, target->GetElementAnimations()->Animations().size());
  EXPECT_TRUE(affects(GetCSSPropertyMarginLeft()));
  EXPECT_FALSE(target->NeedsStyleRecalc());

  // Override @keyframes foo.
  auto* override_style = GetDocument().CreateRawElement(html_names::kStyleTag);
  override_style->setTextContent(
      "@keyframes foo { to { margin-top: 100px; } }");
  GetDocument().body()->AppendChild(override_style);
  GetStyleEngine().UpdateActiveStyle();
  EXPECT_TRUE(target->NeedsStyleRecalc());
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(1u, target->GetElementAnimations()->Animations().size());
  EXPECT_TRUE(affects(GetCSSPropertyMarginTop()));
  EXPECT_FALSE(affects(GetCSSPropertyMarginLeft()));
  EXPECT_FALSE(target->NeedsStyleRecalc());

  // Remove the override.
  override_style->remove();
  GetStyleEngine().UpdateActiveStyle();
  EXPECT_TRUE(target->NeedsStyleRecalc());
  UpdateAllLifecyclePhasesForTest();
  ASSERT_EQ(1u, target->GetElementAnimations()->Animations().size());
  EXPECT_TRUE(affects(GetCSSPropertyMarginLeft()));
  EXPECT_FALSE(affects(GetCSSPropertyMarginTop()));
  EXPECT_FALSE(target->NeedsStyleRecalc());

  // Rename @keyframes foo through CSSOM.
  auto* foo_style = To<HTMLStyleElement>(GetElementById("foo"));
  To<CSSKeyframesRule>(foo_style->sheet()->ItemInternal(0))->setName("bar");
  GetStyleEngine().UpdateActiveStyle();
  EXPECT_TRUE(target->NeedsStyleRecalc());
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(target->GetElementAnimations()->CssAnimations().IsEmpty());
}

// An animation referencing a missing @keyframes rule starts once the rule is
// added with SelectiveKeyframesRuleInvalidation enabled.
TEST_P(CSSAnimationsTest, SelectiveKeyframesInvalidationUnresolvedKeyframes) {
  ScopedSelectiveKeyframesRuleInvalidationForTest scoped_feature(true);
  SetBodyInnerHTML(R"HTML(
    <style>
      #target { animation: baz 100s linear; }
    </style>
    <div id="target"></div>
  )HTML");
  Element* target = GetElementById("target");
  EXPECT_TRUE(!target->GetElementAnimations() ||
              target->GetElementAnimations()->CssAnimations().IsEmpty());

  auto* style = GetDocument().CreateRawElement(html_names::kStyleTag);
  style->setTextContent("@keyframes baz { to { margin-left: 100px; } }");
  GetDocument().body()->AppendChild(style);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(target->GetElementAnimations());
  EXPECT_FALSE(target->GetElementAnimations()->CssAnimations().IsEmpty());
}

// Adding a user stylesheet with an unrelated @keyframes rule only invalidates
// animations when SelectiveKeyframesRuleInvalidation is disabled, while a
// matching @keyframes rule still invalidates the targeted animation.
TEST_P(CSSAnimationsTest, SelectiveKeyframesInvalidationUserStyleSheet) {
  for (bool enabled : {false, true}) {
    SCOPED_TRACE(enabled);
    ScopedSelectiveKeyframesRuleInvalidationForTest scoped_feature(enabled);
    SetBodyInnerHTML(R"HTML(
      <style>
        @keyframes foo { to { margin-left: 100px; } }
        #css { animation: foo 100s linear; }
      </style>
      <div id="css"></div>
    )HTML");
    Element* css_target = GetElementById("css");
    UpdateAllLifecyclePhasesForTest();
    EXPECT_TRUE(css_target->GetElementAnimations());
    EXPECT_FALSE(css_target->NeedsStyleRecalc());

    auto* unrelated_sheet = MakeGarbageCollected<StyleSheetContents>(
        MakeGarbageCollected<CSSParserContext>(GetDocument()));
    unrelated_sheet->ParseString(
        "@keyframes bar { to { margin-left: 50px; } }");
    StyleSheetKey unrelated_key("user_unrelated");
    GetStyleEngine().InjectSheet(unrelated_key, unrelated_sheet,
                                 WebCssOrigin::kUser);
    GetStyleEngine().UpdateActiveStyle();
    EXPECT_EQ(!enabled, css_target->NeedsStyleRecalc());

    UpdateAllLifecyclePhasesForTest();
    EXPECT_FALSE(css_target->NeedsStyleRecalc());

    auto* matching_sheet = MakeGarbageCollected<StyleSheetContents>(
        MakeGarbageCollected<CSSParserContext>(GetDocument()));
    matching_sheet->ParseString("@keyframes foo { to { margin-top: 50px; } }");
    StyleSheetKey matching_key("user_matching");
    GetStyleEngine().InjectSheet(matching_key, matching_sheet,
                                 WebCssOrigin::kUser);
    GetStyleEngine().UpdateActiveStyle();
    EXPECT_TRUE(css_target->NeedsStyleRecalc());

    GetStyleEngine().RemoveInjectedSheet(unrelated_key, WebCssOrigin::kUser);
    GetStyleEngine().RemoveInjectedSheet(matching_key, WebCssOrigin::kUser);
  }
}

// Replaying an orphaned CSSAnimation (whose owning element was cleared) is not
// invalidated by changes to @keyframes rules with the same name when
// SelectiveKeyframesRuleInvalidation is enabled.
TEST_P(CSSAnimationsTest, SelectiveKeyframesInvalidationOrphanedCSSAnimation) {
  for (bool enabled : {false, true}) {
    SCOPED_TRACE(enabled);
    ScopedSelectiveKeyframesRuleInvalidationForTest scoped_feature(enabled);
    SetBodyInnerHTML(R"HTML(
      <style>
        @keyframes foo { to { margin-left: 100px; } }
        .fade { animation: foo 100s linear; }
      </style>
      <div id="target" class="fade"></div>
    )HTML");
    Element* target = GetElementById("target");
    UpdateAllLifecyclePhasesForTest();
    ASSERT_TRUE(target->GetElementAnimations());
    ASSERT_EQ(1u, target->GetElementAnimations()->Animations().size());
    Animation* animation =
        (*target->GetElementAnimations()->Animations().begin()).key;
    EXPECT_TRUE(animation->IsCSSAnimation());
    EXPECT_EQ(target, animation->OwningElement());

    // Cancel the CSS animation by removing the class, then replay it via JS.
    target->removeAttribute(html_names::kClassAttr);
    UpdateAllLifecyclePhasesForTest();
    EXPECT_EQ(nullptr, animation->OwningElement());
    animation->play();
    UpdateAllLifecyclePhasesForTest();
    EXPECT_FALSE(target->NeedsStyleRecalc());

    auto* override_style =
        GetDocument().CreateRawElement(html_names::kStyleTag);
    override_style->setTextContent(
        "@keyframes foo { to { margin-top: 100px; } }");
    GetDocument().body()->AppendChild(override_style);
    GetStyleEngine().UpdateActiveStyle();
    EXPECT_EQ(!enabled, target->NeedsStyleRecalc());
  }
}

// TODO(crbug.com/593977420): Add WPT coverage for the conversion-checker
// invalidation tests below once the fixes have been merged.
TEST_P(CSSAnimationsTest, InheritedScaleCheckerInvalidatesOnParentChange) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes anim {
        from, to {
          scale: inherit;
        }
      }
      #child {
        animation: anim 10s -5s linear paused;
      }
    </style>
    <div id="parent"><div id="child"></div></div>
  )HTML");

  Element* parent = GetElementById("parent");
  Element* child = GetElementById("child");
  ASSERT_TRUE(parent);
  ASSERT_TRUE(child);
  EXPECT_FALSE(child->GetComputedStyle()->Scale());

  // Changing parent from none to an explicit scale must invalidate the cache.
  parent->setAttribute(html_names::kStyleAttr, AtomicString("scale: 2 3 4"));
  UpdateAllLifecyclePhasesForTest();
  const ScaleTransformOperation* scale = child->GetComputedStyle()->Scale();
  ASSERT_TRUE(scale);
  EXPECT_NEAR(scale->X(), 2.0, kTolerance);
  EXPECT_NEAR(scale->Y(), 3.0, kTolerance);
  EXPECT_NEAR(scale->Z(), 4.0, kTolerance);

  // Changing all three axes must invalidate the cache.
  parent->setAttribute(html_names::kStyleAttr, AtomicString("scale: 5 6 7"));
  UpdateAllLifecyclePhasesForTest();
  scale = child->GetComputedStyle()->Scale();
  ASSERT_TRUE(scale);
  EXPECT_NEAR(scale->X(), 5.0, kTolerance);
  EXPECT_NEAR(scale->Y(), 6.0, kTolerance);
  EXPECT_NEAR(scale->Z(), 7.0, kTolerance);

  // Changing a single axis must also invalidate the cache.
  parent->setAttribute(html_names::kStyleAttr, AtomicString("scale: 5 8 7"));
  UpdateAllLifecyclePhasesForTest();
  scale = child->GetComputedStyle()->Scale();
  ASSERT_TRUE(scale);
  EXPECT_NEAR(scale->X(), 5.0, kTolerance);
  EXPECT_NEAR(scale->Y(), 8.0, kTolerance);
  EXPECT_NEAR(scale->Z(), 7.0, kTolerance);

  // Reverting parent back to none must invalidate the cache.
  parent->setAttribute(html_names::kStyleAttr, AtomicString("scale: none"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(child->GetComputedStyle()->Scale());
}

TEST_P(CSSAnimationsTest,
       InheritedShapeCheckerInvalidatesWhenParentGainsShape) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes anim {
        from {
          clip-path: inherit;
        }
        to {
          clip-path: shape(from 0px 0px, line to 100px 100px);
        }
      }
      #child {
        animation: anim 10s -2s linear paused;
      }
    </style>
    <div id="parent"><div id="child"></div></div>
  )HTML");

  Element* parent = GetElementById("parent");
  Element* child = GetElementById("child");
  ASSERT_TRUE(parent);
  ASSERT_TRUE(child);
  EXPECT_FALSE(child->GetComputedStyle()->ClipPath());

  // When the parent gains a compatible shape(), the cached conversion for
  // clip-path: inherit must invalidate and interpolate with the end keyframe.
  parent->setAttribute(
      html_names::kStyleAttr,
      AtomicString("clip-path: shape(from 0px 0px, line to 0px 0px)"));
  UpdateAllLifecyclePhasesForTest();
  const auto* clip_path =
      DynamicTo<ShapeClipPathOperation>(child->GetComputedStyle()->ClipPath());
  ASSERT_TRUE(clip_path);
  EXPECT_EQ(BasicShape::kStyleShapeType, clip_path->GetBasicShape().GetType());
}

TEST_P(CSSAnimationsTest,
       InheritedBasicShapeCheckerInvalidatesOnReferenceBoxChange) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes anim {
        from, to {
          clip-path: inherit;
        }
      }
      #parent {
        clip-path: inset(10px) margin-box;
      }
      #child {
        animation: anim 10s -5s linear paused;
      }
    </style>
    <div id="parent"><div id="child"></div></div>
  )HTML");

  Element* parent = GetElementById("parent");
  Element* child = GetElementById("child");
  ASSERT_TRUE(parent);
  ASSERT_TRUE(child);
  const auto* clip_path =
      DynamicTo<ShapeClipPathOperation>(child->GetComputedStyle()->ClipPath());
  ASSERT_TRUE(clip_path);
  EXPECT_EQ(GeometryBox::kMarginBox, clip_path->GetGeometryBox());

  // Switching only the parent's reference box must invalidate the cache.
  parent->setAttribute(html_names::kStyleAttr,
                       AtomicString("clip-path: inset(10px) border-box"));
  UpdateAllLifecyclePhasesForTest();
  clip_path =
      DynamicTo<ShapeClipPathOperation>(child->GetComputedStyle()->ClipPath());
  ASSERT_TRUE(clip_path);
  EXPECT_EQ(GeometryBox::kBorderBox, clip_path->GetGeometryBox());
}

TEST_P(CSSAnimationsTest, InheritedRayCheckerInvalidatesWhenParentGainsRay) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes anim {
        from {
          offset-path: inherit;
        }
        to {
          offset-path: ray(100deg);
        }
      }
      #child {
        animation: anim 10s -2s linear paused;
      }
    </style>
    <div id="parent"><div id="child"></div></div>
  )HTML");

  Element* parent = GetElementById("parent");
  Element* child = GetElementById("child");
  ASSERT_TRUE(parent);
  ASSERT_TRUE(child);
  EXPECT_FALSE(child->GetComputedStyle()->OffsetPath());

  parent->setAttribute(html_names::kStyleAttr,
                       AtomicString("offset-path: ray(0deg)"));
  UpdateAllLifecyclePhasesForTest();
  const auto* offset_path = DynamicTo<ShapeOffsetPathOperation>(
      child->GetComputedStyle()->OffsetPath());
  ASSERT_TRUE(offset_path);
  const auto* ray = DynamicTo<StyleRay>(offset_path->GetBasicShape());
  ASSERT_TRUE(ray);
  EXPECT_NEAR(ray->Angle(), 20.0, kTolerance);
}

namespace {

float GetTranslateSnapshotX(Element* element, wtf_size_t index) {
  ElementAnimations* element_animations = element->GetElementAnimations();
  CHECK(element_animations);
  CHECK_EQ(1u, element_animations->Animations().size());
  Animation* animation = element_animations->Animations().begin()->key;
  const auto* model = To<KeyframeEffect>(animation->effect())->Model();
  const auto* keyframes = model->GetPropertySpecificKeyframes(
      PropertyHandle(GetCSSPropertyTranslate()));
  CHECK(keyframes);
  CHECK_LT(index, keyframes->size());
  const auto& value = To<CompositorKeyframeTransform>(
      CHECK_DEREF((*keyframes)[index]->GetCompositorKeyframeValue()));
  gfx::Transform transform;
  value.GetTransformOperations().Apply(gfx::SizeF(), transform);
  return transform.To2dTranslation().x();
}

const FilterOperations& GetFilterSnapshot(const KeyframeEffectModelBase& model,
                                          wtf_size_t index) {
  const auto* keyframes = model.GetPropertySpecificKeyframes(
      PropertyHandle(GetCSSPropertyFilter()));
  CHECK(keyframes);
  CHECK_LT(index, keyframes->size());
  const auto& value = To<CompositorKeyframeFilterOperations>(
      CHECK_DEREF((*keyframes)[index]->GetCompositorKeyframeValue()));
  return value.Operations();
}

}  // namespace

TEST_P(CSSAnimationsTest,
       TranslateConversionCheckersUpdateCompositorSnapshots) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes em-anim {
        from { translate: 1em 0px; }
        to { translate: 2em 0px; }
      }
      @keyframes sibling-anim {
        from { translate: calc(sibling-index() * 10px) 0px; }
        to { translate: calc(sibling-index() * 20px) 0px; }
      }
      .box {
        width: 100px;
        height: 100px;
        font-size: 10px;
      }
      #em-target {
        animation: em-anim 10s linear;
      }
      #sibling-target {
        animation: sibling-anim 10s linear;
      }
    </style>
    <div id="em-target" class="box"></div>
    <div id="sibling-container">
      <div id="sibling-target" class="box"></div>
    </div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* em_target = GetElementById("em-target");
  ASSERT_TRUE(em_target);
  EXPECT_NEAR(10.0f, GetTranslateSnapshotX(em_target, 0), kTolerance);
  EXPECT_NEAR(20.0f, GetTranslateSnapshotX(em_target, 1), kTolerance);

  em_target->setAttribute(html_names::kStyleAttr,
                          AtomicString("font-size: 30px"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_NEAR(30.0f, GetTranslateSnapshotX(em_target, 0), kTolerance);
  EXPECT_NEAR(60.0f, GetTranslateSnapshotX(em_target, 1), kTolerance);

  Element* sibling_container = GetElementById("sibling-container");
  Element* sibling_target = GetElementById("sibling-target");
  ASSERT_TRUE(sibling_container);
  ASSERT_TRUE(sibling_target);
  EXPECT_NEAR(10.0f, GetTranslateSnapshotX(sibling_target, 0), kTolerance);
  EXPECT_NEAR(20.0f, GetTranslateSnapshotX(sibling_target, 1), kTolerance);

  sibling_container->insertBefore(
      GetDocument().CreateRawElement(html_names::kDivTag), sibling_target);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_NEAR(20.0f, GetTranslateSnapshotX(sibling_target, 0), kTolerance);
  EXPECT_NEAR(40.0f, GetTranslateSnapshotX(sibling_target, 1), kTolerance);
}

TEST_P(CSSAnimationsTest, FilterConversionCheckersUpdateCompositorSnapshots) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes filter-anim {
        from {
          filter: blur(1em) opacity(calc(0.5 + 0.5 * sign(1em - 20px)))
                  drop-shadow(1em 0px 0px black);
        }
        to {
          filter: blur(2em) opacity(calc(0.5 + 0.5 * sign(1em - 20px)))
                  drop-shadow(2em 0px 0px black);
        }
      }
      #target {
        width: 100px;
        height: 100px;
        font-size: 10px;
        animation: filter-anim 10s linear;
      }
    </style>
    <div id="target"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target");
  ASSERT_TRUE(target);
  ElementAnimations* element_animations = target->GetElementAnimations();
  ASSERT_TRUE(element_animations);
  ASSERT_EQ(1u, element_animations->Animations().size());
  Animation* animation = element_animations->Animations().begin()->key;
  const auto* model = To<KeyframeEffect>(animation->effect())->Model();
  ASSERT_TRUE(model);

  {
    const FilterOperations& ops = GetFilterSnapshot(*model, 0);
    ASSERT_EQ(3u, ops.size());
    EXPECT_NEAR(10.0f,
                To<BlurFilterOperation>(ops.at(0))->StdDeviation().Pixels(),
                kTolerance);
    EXPECT_NEAR(0.0,
                To<BasicComponentTransferFilterOperation>(ops.at(1))->Amount(),
                kTolerance);
    EXPECT_NEAR(10.0f, To<DropShadowFilterOperation>(ops.at(2))->Shadow().X(),
                kTolerance);
  }

  target->setAttribute(html_names::kStyleAttr, AtomicString("font-size: 30px"));
  UpdateAllLifecyclePhasesForTest();

  {
    const FilterOperations& ops = GetFilterSnapshot(*model, 0);
    ASSERT_EQ(3u, ops.size());
    EXPECT_NEAR(30.0f,
                To<BlurFilterOperation>(ops.at(0))->StdDeviation().Pixels(),
                kTolerance);
    EXPECT_NEAR(1.0,
                To<BasicComponentTransferFilterOperation>(ops.at(1))->Amount(),
                kTolerance);
    EXPECT_NEAR(30.0f, To<DropShadowFilterOperation>(ops.at(2))->Shadow().X(),
                kTolerance);
  }
}

}  // namespace blink
