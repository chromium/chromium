/*
 * Copyright (c) 2013, Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/core/animation/compositor_animations.h"

#include <limits>
#include <memory>
#include <utility>

#include "base/auto_reset.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/stringprintf.h"
#include "cc/animation/animation.h"
#include "cc/animation/animation_host.h"
#include "cc/animation/keyframe_effect.h"
#include "cc/animation/keyframe_model.h"
#include "cc/layers/picture_layer.h"
#include "cc/test/animation_test_common.h"
#include "cc/trees/client_layer_tree_host_impl.h"
#include "cc/trees/effect_node.h"
#include "cc/trees/single_thread_proxy.h"
#include "cc/trees/transform_node.h"
#include "content/test/test_blink_web_unit_test_support.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/web/web_settings.h"
#include "third_party/blink/renderer/bindings/core/v8/script_evaluation_result.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_animation_play_state.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_cssnumericvalue_double.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_cssnumericvalue_string_unrestricteddouble.h"
#include "third_party/blink/renderer/core/animation/animation.h"
#include "third_party/blink/renderer/core/animation/animation_clock.h"
#include "third_party/blink/renderer/core/animation/compositing/specific_compositing_decision.h"
#include "third_party/blink/renderer/core/animation/css/compositor_keyframe_double.h"
#include "third_party/blink/renderer/core/animation/document_animations.h"
#include "third_party/blink/renderer/core/animation/document_timeline.h"
#include "third_party/blink/renderer/core/animation/element_animations.h"
#include "third_party/blink/renderer/core/animation/keyframe_effect.h"
#include "third_party/blink/renderer/core/animation/pending_animations.h"
#include "third_party/blink/renderer/core/animation/timeline_trigger.h"
#include "third_party/blink/renderer/core/css/background_color_paint_image_generator.h"
#include "third_party/blink/renderer/core/css/clip_path_paint_image_generator.h"
#include "third_party/blink/renderer/core/css/css_custom_ident_value.h"
#include "third_party/blink/renderer/core/css/css_paint_value.h"
#include "third_party/blink/renderer/core/css/css_syntax_definition.h"
#include "third_party/blink/renderer/core/css/css_test_helpers.h"
#include "third_party/blink/renderer/core/css/mock_css_paint_image_generator.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/dom_token_list.h"
#include "third_party/blink/renderer/core/dom/static_node_list.h"
#include "third_party/blink/renderer/core/execution_context/agent.h"
#include "third_party/blink/renderer/core/execution_context/security_context.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/geometry/dom_rect.h"
#include "third_party/blink/renderer/core/html/forms/html_text_area_element.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/paint/object_paint_properties.h"
#include "third_party/blink/renderer/core/paint/paint_layer.h"
#include "third_party/blink/renderer/core/script/classic_script.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/style/filter_operations.h"
#include "third_party/blink/renderer/core/style/style_generated_image.h"
#include "third_party/blink/renderer/core/svg/svg_element.h"
#include "third_party/blink/renderer/core/svg/svg_length.h"
#include "third_party/blink/renderer/core/svg/svg_use_element.h"
#include "third_party/blink/renderer/core/svg_names.h"
#include "third_party/blink/renderer/core/testing/color_scheme_helper.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/core/testing/null_execution_context.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/platform/animation/compositor_animation.h"
#include "third_party/blink/renderer/platform/graphics/bitmap_image.h"
#include "third_party/blink/renderer/platform/graphics/compositing/paint_artifact_compositor.h"
#include "third_party/blink/renderer/platform/heap/disallow_new_wrapper.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/heap_auto_reset.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/testing/find_cc_layer.h"
#include "third_party/blink/renderer/platform/testing/paint_test_configurations.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/url_test_helpers.h"
#include "third_party/blink/renderer/platform/transforms/transform_operations.h"
#include "third_party/blink/renderer/platform/transforms/translate_transform_operation.h"
#include "third_party/blink/renderer/platform/wtf/hash_functions.h"
#include "third_party/blink/renderer/platform/wtf/text/string_view.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/gfx/animation/keyframe/animation_curve.h"
#include "ui/gfx/animation/keyframe/keyframed_animation_curve.h"
#include "ui/gfx/geometry/size.h"

using testing::_;
using testing::NiceMock;
using testing::Return;
using testing::ReturnRef;
using testing::Values;

namespace blink {

namespace {
// CSSPaintImageGenerator requires that CSSPaintImageGeneratorCreateFunction be
// a static method. As such, it cannot access a class member and so instead we
// store a pointer to the overriding generator globally.
MockCSSPaintImageGenerator* g_override_generator = nullptr;
CSSPaintImageGenerator* ProvideOverrideGenerator(
    const String&,
    const Document&,
    CSSPaintImageGenerator::Observer*) {
  return g_override_generator;
}

Animation* GetAnimation(const Element* element,
                        const PropertyHandle& property) {
  for (auto entry : element->GetElementAnimations()->Animations()) {
    Animation* animation = entry.key;
    KeyframeEffect* keyframe_effect = To<KeyframeEffect>(animation->effect());
    if (keyframe_effect->Affects(property)) {
      return animation;
    }
  }
  return nullptr;
}

}  // namespace

using css_test_helpers::RegisterProperty;

class AnimationCompositorAnimationsTest : public PaintTestConfigurations,
                                          public RenderingTest {
 protected:
  scoped_refptr<TimingFunction> linear_timing_function_;
  scoped_refptr<TimingFunction> cubic_ease_timing_function_;
  scoped_refptr<TimingFunction> cubic_custom_timing_function_;
  scoped_refptr<TimingFunction> step_timing_function_;

  Timing timing_;
  CompositorAnimations::CompositorTiming compositor_timing_;

  using VectorHolder = DisallowNewWrapper<HeapVector<Member<StringKeyframe>>>;

  const HeapVector<Member<StringKeyframe>>& keyframe_vector2() const {
    return keyframe_vector2_->Value();
  }
  const HeapVector<Member<StringKeyframe>>& keyframe_vector5() const {
    return keyframe_vector5_->Value();
  }

  Persistent<VectorHolder> keyframe_vector2_;
  Persistent<StringKeyframeEffectModel> keyframe_animation_effect2_;
  Persistent<VectorHolder> keyframe_vector5_;
  Persistent<StringKeyframeEffectModel> keyframe_animation_effect5_;

  Persistent<Element> element_;
  Persistent<Element> inline_;
  Persistent<DocumentTimeline> timeline_;

  void SetUp() override {
    EnableCompositing();
    RenderingTest::SetUp();
    linear_timing_function_ = LinearTimingFunction::Shared();
    cubic_ease_timing_function_ = CubicBezierTimingFunction::Preset(
        CubicBezierTimingFunction::EaseType::EASE);
    cubic_custom_timing_function_ =
        CubicBezierTimingFunction::Create(1, 2, 3, 4);
    step_timing_function_ =
        StepsTimingFunction::Create(1, StepsTimingFunction::StepPosition::END);

    timing_ = CreateCompositableTiming();
    compositor_timing_ = CompositorAnimations::CompositorTiming();

    keyframe_vector2_ = MakeGarbageCollected<VectorHolder>(
        CreateCompositableFloatKeyframeVector(2));
    keyframe_animation_effect2_ =
        MakeGarbageCollected<StringKeyframeEffectModel>(keyframe_vector2());

    keyframe_vector5_ = MakeGarbageCollected<VectorHolder>(
        CreateCompositableFloatKeyframeVector(5));
    keyframe_animation_effect5_ =
        MakeGarbageCollected<StringKeyframeEffectModel>(keyframe_vector5());

    GetAnimationClock().ResetTimeForTesting();

    timeline_ = GetDocument().Timeline();
    timeline_->ResetForTesting();

    // Make sure the CompositableTiming is really compositable, otherwise
    // most other tests will fail.
    ASSERT_TRUE(ConvertTimingForCompositor(timing_, compositor_timing_));

    // Using will-change ensures that this object will need paint properties.
    // Having an animation would normally ensure this but these tests don't
    // explicitly construct a full animation on the element.
    SetBodyInnerHTML(R"HTML(
      <div id='test' style='will-change: opacity,filter,transform,rotate;
                            height:100px; background: green;'>
      </div>
      <span id='inline' style='will-change: opacity,filter,transform;'>
        text
      </span>
    )HTML");
    element_ = GetElementById("test");
    inline_ = GetElementById("inline");

    helper_.Initialize(nullptr, nullptr, nullptr);
    helper_.Resize(gfx::Size(800, 600));
    base_url_ = "http://www.test.com/";
  }

 public:
  AnimationCompositorAnimationsTest()
      : RenderingTest(MakeGarbageCollected<SingleChildLocalFrameClient>()) {}

  bool ConvertTimingForCompositor(const Timing& t,
                                  CompositorAnimations::CompositorTiming& out,
                                  double playback_rate = 1) {
    return CompositorAnimations::ConvertTimingForCompositor(
        t, NormalizedTiming(t), std::nullopt, out, playback_rate);
  }

  CompositorAnimations::FailureReasons CanStartEffectOnCompositor(
      const Timing& timing,
      const KeyframeEffectModelBase& effect) {
    // TODO(crbug.com/725385): Remove once compositor uses InterpolationTypes.
    const auto* style = GetDocument().GetStyleResolver().ResolveStyle(
        element_, StyleRecalcContext());
    effect.SnapshotAllCompositorKeyframesIfNecessary(*element_.Get(), *style,
                                                     nullptr);
    return CheckCanStartEffectOnCompositor(timing, *element_.Get(), nullptr,
                                           effect);
  }
  CompositorAnimations::FailureReasons CheckCanStartEffectOnCompositor(
      const Timing& timing,
      Element& element,
      Animation* animation,
      const EffectModel& effect_model) {
    // Stands in for attaching an animation to `element`.
    element.EnsureElementAnimations();
    const PaintArtifactCompositor* paint_artifact_compositor =
        GetDocument().View()->GetPaintArtifactCompositor();
    AnimationCompositingDecisionState empty_state;
    AnimationCompositingDecisionState& state =
        animation ? animation->GetCompositingDecisionState() : empty_state;
    state.disposition = CompositorAnimations::kNoFailure;
    return CompositorAnimations::CheckCanStartEffectOnCompositor(
        timing, NormalizedTiming(timing), element, animation, state,
        effect_model, paint_artifact_compositor, 1.0);
  }

  CompositorAnimations::FailureReasons CheckCanStartElementOnCompositor(
      const Element& element,
      const EffectModel& model) {
    AnimationCompositingDecisionState empty_state;
    empty_state.disposition = CompositorAnimations::kNoFailure;
    return CompositorAnimations::CheckCanStartElementOnCompositor(
        element, model, empty_state);
  }

  void GetAnimationOnCompositor(
      Timing& timing,
      StringKeyframeEffectModel& effect,
      Vector<std::unique_ptr<cc::KeyframeModel>>& keyframe_models,
      double animation_playback_rate) {
    CompositorAnimations::GetAnimationOnCompositor(
        *element_, timing, NormalizedTiming(timing), 0, std::nullopt,
        std::nullopt, effect, keyframe_models, animation_playback_rate,
        /*is_monotonic_timeline=*/true, /*is_boundary_aligned=*/false);
  }

  CompositorAnimations::FailureReasons
  CreateKeyframeListAndTestIsCandidateOnResult(StringKeyframe* first_frame,
                                               StringKeyframe* second_frame) {
    EXPECT_EQ(first_frame->CheckedOffset(), 0);
    EXPECT_EQ(second_frame->CheckedOffset(), 1);
    StringKeyframeVector frames;
    frames.push_back(first_frame);
    frames.push_back(second_frame);
    return CanStartEffectOnCompositor(
        timing_, *MakeGarbageCollected<StringKeyframeEffectModel>(frames));
  }

  CompositorAnimations::FailureReasons CheckKeyframeVector(
      const StringKeyframeVector& frames) {
    return CanStartEffectOnCompositor(
        timing_, *MakeGarbageCollected<StringKeyframeEffectModel>(frames));
  }

  // -------------------------------------------------------------------

  Timing CreateCompositableTiming() {
    Timing timing;
    timing.start_delay = Timing::Delay(AnimationTimeDelta());
    timing.fill_mode = Timing::FillMode::NONE;
    timing.iteration_start = 0;
    timing.iteration_count = 1;
    timing.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(1);
    timing.direction = Timing::PlaybackDirection::NORMAL;
    timing.timing_function = linear_timing_function_;
    return timing;
  }

  // Simplified version of what happens in AnimationEffect::NormalizedTiming()
  Timing::NormalizedTiming NormalizedTiming(Timing timing) {
    Timing::NormalizedTiming normalized_timing;

    // Currently, compositor animation tests are using document timelines
    // exclusively. In order to support scroll timelines, the algorithm would
    // need to correct for the intrinsic iteration duration of the timeline.
    EXPECT_TRUE(timeline_->IsDocumentTimeline());

    normalized_timing.start_delay = timing.start_delay.AsTimeValue();
    normalized_timing.end_delay = timing.end_delay.AsTimeValue();

    normalized_timing.iteration_duration =
        timing.iteration_duration.value_or(AnimationTimeDelta());

    normalized_timing.active_duration =
        normalized_timing.iteration_duration * timing.iteration_count;

    normalized_timing.end_time = std::max(
        normalized_timing.start_delay + normalized_timing.active_duration +
            normalized_timing.end_delay,
        AnimationTimeDelta());

    return normalized_timing;
  }

  StringKeyframe* CreateReplaceOpKeyframe(CSSPropertyID id,
                                          const String& value,
                                          double offset = 0) {
    auto* keyframe = MakeGarbageCollected<StringKeyframe>();
    keyframe->SetCSSPropertyValue(id, value,
                                  SecureContextMode::kInsecureContext, nullptr);
    keyframe->SetComposite(EffectModel::kCompositeReplace);
    keyframe->SetOffset(offset);
    keyframe->SetEasing(LinearTimingFunction::Shared());
    return keyframe;
  }

  StringKeyframe* CreateReplaceOpKeyframe(const String& property_name,
                                          const String& value,
                                          double offset = 0) {
    auto* keyframe = MakeGarbageCollected<StringKeyframe>();
    keyframe->SetCSSPropertyValue(
        AtomicString(property_name), value,
        GetDocument().GetExecutionContext()->GetSecureContextMode(),
        GetDocument().ElementSheet().Contents());
    keyframe->SetComposite(EffectModel::kCompositeReplace);
    keyframe->SetOffset(offset);
    keyframe->SetEasing(LinearTimingFunction::Shared());
    return keyframe;
  }

  StringKeyframe* CreateDefaultKeyframe(CSSPropertyID id,
                                        EffectModel::CompositeOperation op,
                                        double offset = 0) {
    String value = "0.1";
    if (id == CSSPropertyID::kTransform)
      value = "none";
    else if (id == CSSPropertyID::kColor)
      value = "red";

    StringKeyframe* keyframe = CreateReplaceOpKeyframe(id, value, offset);
    keyframe->SetComposite(op);
    return keyframe;
  }

  StringKeyframeVector CreateDefaultKeyframeVector(
      CSSPropertyID id,
      EffectModel::CompositeOperation op) {
    StringKeyframeVector results;
    String first, second;
    switch (id) {
      case CSSPropertyID::kOpacity:
        first = "0.1";
        second = "1";
        break;

      case CSSPropertyID::kTransform:
        first = "none";
        second = "scale(1)";
        break;

      case CSSPropertyID::kColor:
        first = "red";
        second = "green";
        break;

      default:
        NOTREACHED();
    }

    StringKeyframe* keyframe = CreateReplaceOpKeyframe(id, first, 0);
    keyframe->SetComposite(op);
    results.push_back(keyframe);
    keyframe = CreateReplaceOpKeyframe(id, second, 1);
    keyframe->SetComposite(op);
    results.push_back(keyframe);
    return results;
  }

  HeapVector<Member<StringKeyframe>> CreateCompositableFloatKeyframeVector(
      size_t n) {
    Vector<double> values;
    for (size_t i = 0; i < n; i++) {
      values.push_back(static_cast<double>(i));
    }
    return CreateCompositableFloatKeyframeVector(values);
  }

  HeapVector<Member<StringKeyframe>> CreateCompositableFloatKeyframeVector(
      Vector<double>& values) {
    HeapVector<Member<StringKeyframe>> frames;
    for (wtf_size_t i = 0; i < values.size(); i++) {
      double offset = 1.0 / (values.size() - 1) * i;
      String value = String::Number(values[i]);
      frames.push_back(
          CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, value, offset));
    }
    return frames;
  }

  void SetCustomProperty(const String& name, const String& value) {
    DummyExceptionStateForTesting exception_state;
    element_->style()->setProperty(GetDocument().GetExecutionContext(), name,
                                   value, g_empty_string, exception_state);
    EXPECT_FALSE(exception_state.HadException());
    EXPECT_TRUE(element_->style()->getPropertyValue(name));
  }

  bool IsUseCounted(mojom::WebFeature feature) {
    return GetDocument().IsUseCounted(feature);
  }

  void ClearUseCounters() {
    GetDocument().ClearUseCounterForTesting(
        WebFeature::kStaticPropertyInAnimation);
    // If other use counters are test, be sure the clear them here.
  }

  // This class exists to dodge the interlock between creating compositor
  // keyframe values iff we can animate them on the compositor, and hence can
  // start their animations on it. i.e. two far away switch statements have
  // matching non-default values, preventing us from testing the default.
  class MockStringKeyframe : public StringKeyframe {
   public:
    static StringKeyframe* Create(double offset) {
      return MakeGarbageCollected<MockStringKeyframe>(offset);
    }

    MockStringKeyframe(double offset)
        : StringKeyframe(),
          property_specific_(
              MakeGarbageCollected<MockPropertySpecificStringKeyframe>(
                  offset)) {
      SetOffset(offset);
    }

    Keyframe::PropertySpecificKeyframe* CreatePropertySpecificKeyframe(
        const PropertyHandle&,
        EffectModel::CompositeOperation,
        double) const final {
      return property_specific_.Get();  // We know a shortcut.
    }

    void Trace(Visitor* visitor) const override {
      visitor->Trace(property_specific_);
      StringKeyframe::Trace(visitor);
    }

   private:
    class MockPropertySpecificStringKeyframe : public PropertySpecificKeyframe {
     public:
      // Pretend to have a compositor keyframe value. Pick the offset for pure
      // convenience: it matters not what it is.
      MockPropertySpecificStringKeyframe(double offset)
          : PropertySpecificKeyframe(offset,
                                     LinearTimingFunction::Shared(),
                                     EffectModel::kCompositeReplace),
            compositor_keyframe_value_(
                MakeGarbageCollected<CompositorKeyframeDouble>(offset)) {}
      bool IsNeutral() const final { return true; }
      bool IsRevert() const final { return false; }
      bool IsRevertLayer() const final { return false; }
      bool IsRevertRule() const final { return false; }
      bool PopulateCompositorKeyframeValue(
          const PropertyHandle&,
          Element&,
          const ComputedStyle& base_style,
          const ComputedStyle* parent_style) const final {
        return true;
      }
      const CompositorKeyframeValue* GetCompositorKeyframeValue() const final {
        return compositor_keyframe_value_.Get();
      }
      PropertySpecificKeyframe* NeutralKeyframe(
          double,
          scoped_refptr<TimingFunction>) const final {
        NOTREACHED();
      }

      void Trace(Visitor* visitor) const override {
        visitor->Trace(compositor_keyframe_value_);
        PropertySpecificKeyframe::Trace(visitor);
      }

     private:
      Member<CompositorKeyframeDouble> compositor_keyframe_value_;
    };

    Member<PropertySpecificKeyframe> property_specific_;
  };

  StringKeyframe* CreateMockReplaceKeyframe(CSSPropertyID id,
                                            const String& value,
                                            double offset) {
    StringKeyframe* keyframe = MockStringKeyframe::Create(offset);
    keyframe->SetCSSPropertyValue(id, value,
                                  SecureContextMode::kInsecureContext, nullptr);
    keyframe->SetComposite(EffectModel::kCompositeReplace);
    keyframe->SetEasing(LinearTimingFunction::Shared());

    return keyframe;
  }

  StringKeyframeEffectModel* CreateKeyframeEffectModel(
      StringKeyframe* from,
      StringKeyframe* to,
      StringKeyframe* c = nullptr,
      StringKeyframe* d = nullptr) {
    EXPECT_EQ(from->CheckedOffset(), 0);
    StringKeyframeVector frames;
    frames.push_back(from);
    EXPECT_LE(from->Offset(), to->Offset());
    frames.push_back(to);
    if (c) {
      EXPECT_LE(to->Offset(), c->Offset());
      frames.push_back(c);
    }
    if (d) {
      frames.push_back(d);
      EXPECT_LE(c->Offset(), d->Offset());
      EXPECT_EQ(d->CheckedOffset(), 1.0);
    } else {
      EXPECT_EQ(to->CheckedOffset(), 1.0);
    }
    if (!HasFatalFailure()) {
      return MakeGarbageCollected<StringKeyframeEffectModel>(frames);
    }
    return nullptr;
  }

  void SimulateMicrotask() {
    GetDocument().GetAgent().event_loop()->PerformMicrotaskCheckpoint();
  }

  void SimulateFrame(double time) {
    GetAnimationClock().UpdateTime(base::TimeTicks() + base::Seconds(time));
    timeline_->ServiceAnimations(kTimingUpdateForAnimationFrame);
    GetPendingAnimations().Update(nullptr, false);

    SimulateMicrotask();
  }

  std::unique_ptr<cc::KeyframeModel> ConvertToCompositorAnimation(
      StringKeyframeEffectModel& effect,
      double animation_playback_rate) {
    // As the compositor code only understands CompositorKeyframeValues, we must
    // snapshot the effect to make those available.
    // TODO(crbug.com/725385): Remove once compositor uses InterpolationTypes.
    const auto* style = GetDocument().GetStyleResolver().ResolveStyle(
        element_, StyleRecalcContext());
    effect.SnapshotAllCompositorKeyframesIfNecessary(*element_.Get(), *style,
                                                     nullptr);

    Vector<std::unique_ptr<cc::KeyframeModel>> result;
    GetAnimationOnCompositor(timing_, effect, result, animation_playback_rate);
    DCHECK_EQ(1U, result.size());
    return std::move(result[0]);
  }

  std::unique_ptr<cc::KeyframeModel> ConvertToCompositorAnimation(
      StringKeyframeEffectModel& effect) {
    return ConvertToCompositorAnimation(effect, 1.0);
  }

  std::unique_ptr<gfx::KeyframedFloatAnimationCurve>
  CreateKeyframedFloatAnimationCurve(cc::KeyframeModel* keyframe_model) {
    const gfx::AnimationCurve* curve = keyframe_model->curve();
    DCHECK_EQ(gfx::AnimationCurve::FLOAT, curve->Type());

    return base::WrapUnique(static_cast<gfx::KeyframedFloatAnimationCurve*>(
        curve->Clone().release()));
  }

  std::unique_ptr<gfx::KeyframedColorAnimationCurve>
  CreateKeyframedColorAnimationCurve(cc::KeyframeModel* keyframe_model) const {
    const gfx::AnimationCurve* curve = keyframe_model->curve();
    DCHECK_EQ(gfx::AnimationCurve::COLOR, curve->Type());

    return base::WrapUnique(static_cast<gfx::KeyframedColorAnimationCurve*>(
        curve->Clone().release()));
  }

  void ExpectKeyframeTimingFunctionCubic(
      const gfx::FloatKeyframe& keyframe,
      const CubicBezierTimingFunction::EaseType ease_type) {
    auto keyframe_timing_function =
        CreateCompositorTimingFunctionFromCC(keyframe.timing_function());
    DCHECK_EQ(keyframe_timing_function->GetType(),
              TimingFunction::Type::CUBIC_BEZIER);
    const auto& cubic_timing_function =
        To<CubicBezierTimingFunction>(*keyframe_timing_function);
    EXPECT_EQ(cubic_timing_function.GetEaseType(), ease_type);
  }

  void LoadTestData(const std::string& file_name) {
    String testing_path =
        test::BlinkRootDir() + "/renderer/core/animation/test_data/";
    WebURL url = url_test_helpers::RegisterMockedURLLoadFromBase(
        WebString::FromUtf8(base_url_), testing_path,
        WebString::FromUtf8(file_name));
    frame_test_helpers::LoadFrame(helper_.GetWebView()->MainFrameImpl(),
                                  base_url_ + file_name);
    ForceFullCompositingUpdate();
    url_test_helpers::RegisterMockedURLUnregister(url);
  }

  LocalFrame* GetFrame() const { return helper_.LocalMainFrame()->GetFrame(); }

  void BeginFrame() {
    helper_.GetWebView()
        ->MainFrameViewWidget()
        ->SynchronouslyCompositeForTesting(base::TimeTicks::Now());
  }

  void ForceFullCompositingUpdate() {
    helper_.GetWebView()->MainFrameWidget()->UpdateAllLifecyclePhases(
        DocumentUpdateReason::kTest);
  }

 private:
  frame_test_helpers::WebViewHelper helper_;
  std::string base_url_;
};

class LayoutObjectProxy : public LayoutObject {
 public:
  static LayoutObjectProxy* Create(Node* node) {
    return MakeGarbageCollected<LayoutObjectProxy>(node);
  }

  static void Dispose(LayoutObjectProxy* proxy) { proxy->Destroy(); }

  const char* GetName() const override { return nullptr; }
  gfx::RectF LocalBoundingBoxRectForAccessibility(
      IncludeDescendants include_descendants) const override {
    return gfx::RectF();
  }

  void EnsureIdForTestingProxy() {
    // We need Ids of proxies to be valid.
    EnsureIdForTesting();
  }

  explicit LayoutObjectProxy(Node* node) : LayoutObject(node) {}
};

// -----------------------------------------------------------------------
// -----------------------------------------------------------------------

INSTANTIATE_PAINT_TEST_SUITE_P(AnimationCompositorAnimationsTest);

// This test guards against one case of crbug.com/40061259. This test passes so
// long as it doesn't crash.
TEST_P(AnimationCompositorAnimationsTest,
       NestedBackdropFilterInWillChangeContentsSubtree) {
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
      #grandparent {
        will-change: contents;
      }
      #parent {
        width: 400px;
        height: 400px;
        background-color: green;
      }
      #parent.animation {
        animation: myanim linear 2s;
      }
      #child {
        backdrop-filter: invert(1);
        width: 200px;
        height: 200px;
      }
      @keyframes myanim {
        0% {
          translate: 10px 10px;
          opacity: 1;
        }
        100% {
          translate: 0px 0px;
          opacity: 0;
        }
      }
    </style>
    <div id="grandparent">
      <div id="parent">
        <div id="child">
        </div>
      </div>
    </div>
  )HTML");
  Element* target = GetElementById("parent");
  target->setAttribute(html_names::kClassAttr, AtomicString("animation"));

  UpdateAllLifecyclePhasesForTest();

  ElementAnimations* ea = target->GetElementAnimations();
  EXPECT_TRUE(ea);
  EXPECT_EQ(ea->Animations().size(), 1u);
  Animation* anim = ea->Animations().begin()->key;

  EXPECT_NE(anim->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric),
            CompositorAnimations::kNoFailure);
}

TEST_P(AnimationCompositorAnimationsTest,
       CanStartEffectOnCompositorKeyframeMultipleCSSProperties) {
  StringKeyframeVector supported_mixed_keyframe_vector;
  auto* keyframe = MakeGarbageCollected<StringKeyframe>();
  keyframe->SetOffset(0);
  keyframe->SetCSSPropertyValue(CSSPropertyID::kOpacity, "0",
                                SecureContextMode::kInsecureContext, nullptr);
  keyframe->SetCSSPropertyValue(CSSPropertyID::kTransform, "none",
                                SecureContextMode::kInsecureContext, nullptr);

  supported_mixed_keyframe_vector.push_back(keyframe);
  keyframe = MakeGarbageCollected<StringKeyframe>();
  keyframe->SetOffset(1);
  keyframe->SetCSSPropertyValue(CSSPropertyID::kOpacity, "1",
                                SecureContextMode::kInsecureContext, nullptr);
  keyframe->SetCSSPropertyValue(CSSPropertyID::kTransform, "scale(1, 1)",
                                SecureContextMode::kInsecureContext, nullptr);
  supported_mixed_keyframe_vector.push_back(keyframe);
  EXPECT_EQ(CheckKeyframeVector(supported_mixed_keyframe_vector),
            CompositorAnimations::kNoFailure);

  StringKeyframeVector unsupported_mixed_keyframe_vector;
  keyframe = MakeGarbageCollected<StringKeyframe>();
  keyframe->SetOffset(0);
  keyframe->SetCSSPropertyValue(CSSPropertyID::kColor, "red",
                                SecureContextMode::kInsecureContext, nullptr);
  keyframe->SetCSSPropertyValue(CSSPropertyID::kOpacity, "0",
                                SecureContextMode::kInsecureContext, nullptr);
  unsupported_mixed_keyframe_vector.push_back(keyframe);
  keyframe = MakeGarbageCollected<StringKeyframe>();
  keyframe->SetOffset(1);
  keyframe->SetCSSPropertyValue(CSSPropertyID::kColor, "green",
                                SecureContextMode::kInsecureContext, nullptr);
  keyframe->SetCSSPropertyValue(CSSPropertyID::kOpacity, "1",
                                SecureContextMode::kInsecureContext, nullptr);
  unsupported_mixed_keyframe_vector.push_back(keyframe);
  EXPECT_TRUE(CheckKeyframeVector(unsupported_mixed_keyframe_vector) &
              CompositorAnimations::kUnsupportedCSSProperty);

  StringKeyframeVector supported_mixed_keyframe_vector_static_color;
  keyframe = MakeGarbageCollected<StringKeyframe>();
  keyframe->SetOffset(0);
  keyframe->SetCSSPropertyValue(CSSPropertyID::kColor, "red",
                                SecureContextMode::kInsecureContext, nullptr);
  keyframe->SetCSSPropertyValue(CSSPropertyID::kOpacity, "0",
                                SecureContextMode::kInsecureContext, nullptr);
  supported_mixed_keyframe_vector_static_color.push_back(keyframe);
  keyframe = MakeGarbageCollected<StringKeyframe>();
  keyframe->SetOffset(1);
  keyframe->SetCSSPropertyValue(CSSPropertyID::kColor, "red",
                                SecureContextMode::kInsecureContext, nullptr);
  keyframe->SetCSSPropertyValue(CSSPropertyID::kOpacity, "1",
                                SecureContextMode::kInsecureContext, nullptr);
  supported_mixed_keyframe_vector_static_color.push_back(keyframe);
  EXPECT_EQ(CheckKeyframeVector(supported_mixed_keyframe_vector_static_color),
            CompositorAnimations::kNoFailure);
}

TEST_P(AnimationCompositorAnimationsTest,
       CanStartEffectOnCompositorKeyframeEffectModel) {
  StringKeyframeVector frames_same;

  frames_same.push_back(CreateDefaultKeyframe(
      CSSPropertyID::kColor, EffectModel::kCompositeReplace, 0.0));
  frames_same.push_back(CreateDefaultKeyframe(
      CSSPropertyID::kColor, EffectModel::kCompositeReplace, 1.0));
  EXPECT_TRUE(CheckKeyframeVector(frames_same) &
              CompositorAnimations::kAnimationHasNoVisibleChange);

  StringKeyframeVector color_keyframes = CreateDefaultKeyframeVector(
      CSSPropertyID::kColor, EffectModel::kCompositeReplace);
  EXPECT_TRUE(CheckKeyframeVector(color_keyframes) &
              CompositorAnimations::kUnsupportedCSSProperty);

  StringKeyframeVector opacity_keyframes = CreateDefaultKeyframeVector(
      CSSPropertyID::kOpacity, EffectModel::kCompositeReplace);
  EXPECT_EQ(CheckKeyframeVector(opacity_keyframes),
            CompositorAnimations::kNoFailure);
}

TEST_P(AnimationCompositorAnimationsTest,
       CanStartEffectOnCompositorCustomCssProperty) {
  RegisterProperty(GetDocument(), "--foo", "<number>", "0", false);
  RegisterProperty(GetDocument(), "--bar", "<length>", "10px", false);
  RegisterProperty(GetDocument(), "--loo", "<color>", "rgb(0, 0, 0)", false);
  RegisterProperty(GetDocument(), "--x", "<number>", "0", false);
  RegisterProperty(GetDocument(), "--y", "<number>", "200", false);
  RegisterProperty(GetDocument(), "--z", "<number>", "200", false);
  SetCustomProperty("--foo", "10");
  SetCustomProperty("--bar", "10px");
  SetCustomProperty("--loo", "rgb(0, 255, 0)");
  SetCustomProperty("--x", "5");

  UpdateAllLifecyclePhasesForTest();
  const auto* style = GetDocument().GetStyleResolver().ResolveStyle(
      element_, StyleRecalcContext());
  EXPECT_FALSE(style->NonInheritedVariables().IsEmpty());
  EXPECT_TRUE(style->NonInheritedVariables()
                  .GetData(AtomicString("--foo"))
                  .value_or(nullptr));
  EXPECT_TRUE(style->NonInheritedVariables()
                  .GetData(AtomicString("--bar"))
                  .value_or(nullptr));
  EXPECT_TRUE(style->NonInheritedVariables()
                  .GetData(AtomicString("--loo"))
                  .value_or(nullptr));
  EXPECT_TRUE(style->NonInheritedVariables()
                  .GetData(AtomicString("--x"))
                  .value_or(nullptr));
  EXPECT_TRUE(style->GetVariableData(AtomicString("--y")));
  EXPECT_TRUE(style->GetVariableData(AtomicString("--z")));

  NiceMock<MockCSSPaintImageGenerator>* mock_generator =
      MakeGarbageCollected<NiceMock<MockCSSPaintImageGenerator>>();
  HeapAutoReset<MockCSSPaintImageGenerator> scoped_override_generator(
      &g_override_generator, mock_generator);
  base::AutoReset<CSSPaintImageGenerator::CSSPaintImageGeneratorCreateFunction>
      scoped_create_function(
          CSSPaintImageGenerator::GetCreateFunctionForTesting(),
          ProvideOverrideGenerator);

  mock_generator->AddCustomProperty(AtomicString("--foo"));
  mock_generator->AddCustomProperty(AtomicString("--bar"));
  mock_generator->AddCustomProperty(AtomicString("--loo"));
  mock_generator->AddCustomProperty(AtomicString("--y"));
  mock_generator->AddCustomProperty(AtomicString("--z"));
  auto* ident =
      MakeGarbageCollected<CSSCustomIdentValue>(AtomicString("foopainter"));
  CSSPaintValue* paint_value = MakeGarbageCollected<CSSPaintValue>(ident);
  paint_value->CreateGeneratorForTesting(GetDocument());
  StyleGeneratedImage* style_image = MakeGarbageCollected<StyleGeneratedImage>(
      *paint_value, StyleGeneratedImage::ContainerSizes(),
      StyleGeneratedImage::ViewportSize());

  ComputedStyleBuilder builder(*style);
  builder.AddPaintImage(style_image);
  element_->GetLayoutObject()->SetStyle(*builder.TakeStyle());

  // The image is added for testing off-thread paint worklet supporting
  // custom property animation case. The style doesn't have a real
  // PaintImage, so we cannot call UpdateAllLifecyclePhasesForTest. But the
  // PaintArtifactCompositor requires NeedsUpdate to be false.
  // In the real world when a PaintImage does exist in the style, the life
  // cycle will be updated automatically and we don't have to worry about
  // this.
  auto* paint_artifact_compositor =
      GetDocument().View()->GetPaintArtifactCompositor();
  paint_artifact_compositor->ClearNeedsUpdateForTesting();

  ON_CALL(*mock_generator, IsImageGeneratorReady()).WillByDefault(Return(true));
  StringKeyframe* keyframe1 = CreateReplaceOpKeyframe("--foo", "10", 0);
  StringKeyframe* keyframe2 = CreateReplaceOpKeyframe("--foo", "20", 1);
  EXPECT_EQ(CreateKeyframeListAndTestIsCandidateOnResult(keyframe1, keyframe2),
            CompositorAnimations::kNoFailure);

  // Color-valued properties are supported
  StringKeyframe* color_keyframe1 =
      CreateReplaceOpKeyframe("--loo", "rgb(0, 255, 0)", 0);
  StringKeyframe* color_keyframe2 =
      CreateReplaceOpKeyframe("--loo", "rgb(0, 0, 255)", 1);
  EXPECT_EQ(CreateKeyframeListAndTestIsCandidateOnResult(color_keyframe1,
                                                         color_keyframe2),
            CompositorAnimations::kNoFailure);

  // Length-valued properties are not compositable.
  StringKeyframe* non_animatable_keyframe1 =
      CreateReplaceOpKeyframe("--bar", "10px", 0);
  StringKeyframe* non_animatable_keyframe2 =
      CreateReplaceOpKeyframe("--bar", "20px", 1);
  EXPECT_TRUE(CreateKeyframeListAndTestIsCandidateOnResult(
                  non_animatable_keyframe1, non_animatable_keyframe2) &
              CompositorAnimations::kUnsupportedCSSProperty);

  // Cannot composite due to side effect.
  SetCustomProperty("opacity", "var(--foo)");
  // We can't run lifecycle, so we clear the needs recalc flag to avoid
  // kAnimationHasNoVisibleChange.
  element_->ClearNeedsStyleRecalc();
  EXPECT_TRUE(
      CreateKeyframeListAndTestIsCandidateOnResult(keyframe1, keyframe2) &
      CompositorAnimations::kUnsupportedCSSProperty);

  // Cannot composite because "--x" is not used by the paint worklet.
  StringKeyframe* non_used_keyframe1 = CreateReplaceOpKeyframe("--x", "5", 0);
  StringKeyframe* non_used_keyframe2 = CreateReplaceOpKeyframe("--x", "15", 1);

  EXPECT_EQ(CreateKeyframeListAndTestIsCandidateOnResult(non_used_keyframe1,
                                                         non_used_keyframe2),
            CompositorAnimations::kUnsupportedCSSProperty);

  // Implicitly initial values are supported.
  StringKeyframe* y_keyframe = CreateReplaceOpKeyframe("--y", "1000", 1);
  StringKeyframeVector keyframe_vector;
  keyframe_vector.push_back(y_keyframe);
  EXPECT_EQ(CheckKeyframeVector(keyframe_vector),
            CompositorAnimations::kNoFailure);

  // Implicitly initial values are not supported when the property
  // has been referenced.
  SetCustomProperty("opacity", "var(--z)");
  // Again, clear flag to avoid kAnimationHasNoVisibleChange.
  element_->ClearNeedsStyleRecalc();

  StringKeyframe* z_keyframe = CreateReplaceOpKeyframe("--z", "1000", 1);
  StringKeyframeVector keyframe_vector2;
  keyframe_vector2.push_back(z_keyframe);
  EXPECT_EQ(CheckKeyframeVector(keyframe_vector2),
            CompositorAnimations::kUnsupportedCSSProperty);
}

TEST_P(AnimationCompositorAnimationsTest,
       ConvertTimingForCompositorStartDelay) {
  const double play_forward = 1;
  const double play_reverse = -1;
  timing_.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(20);

  timing_.start_delay = Timing::Delay(ANIMATION_TIME_DELTA_FROM_SECONDS(2.0));
  EXPECT_TRUE(
      ConvertTimingForCompositor(timing_, compositor_timing_, play_forward));
  EXPECT_DOUBLE_EQ(2.0, compositor_timing_.start_delay.InSecondsF());
  EXPECT_FALSE(compositor_timing_.hold_time.has_value());
  EXPECT_TRUE(
      ConvertTimingForCompositor(timing_, compositor_timing_, play_reverse));
  EXPECT_DOUBLE_EQ(2.0, compositor_timing_.start_delay.InSecondsF());
  EXPECT_FALSE(compositor_timing_.hold_time.has_value());

  timing_.start_delay = Timing::Delay(ANIMATION_TIME_DELTA_FROM_SECONDS(-2.0));
  EXPECT_TRUE(
      ConvertTimingForCompositor(timing_, compositor_timing_, play_forward));
  EXPECT_DOUBLE_EQ(-2.0, compositor_timing_.start_delay.InSecondsF());
  EXPECT_FALSE(compositor_timing_.hold_time.has_value());
  EXPECT_TRUE(
      ConvertTimingForCompositor(timing_, compositor_timing_, play_reverse));
  EXPECT_DOUBLE_EQ(-2.0, compositor_timing_.start_delay.InSecondsF());
  EXPECT_FALSE(compositor_timing_.hold_time.has_value());

  // Stress test with an effectively infinite start delay.
  timing_.start_delay = Timing::Delay(ANIMATION_TIME_DELTA_FROM_SECONDS(1e19));
  EXPECT_FALSE(
      ConvertTimingForCompositor(timing_, compositor_timing_, play_forward));
}

TEST_P(AnimationCompositorAnimationsTest,
       ConvertTimingForCompositorTimeRangeBounds) {
  // 2^52 microseconds ~= 4.5036e9 seconds.
  constexpr double kAboveLimitSeconds = 5e9;
  constexpr double kHalfOverLimitSeconds = 3e9;

  EXPECT_TRUE(CompositorAnimations::IsSupportedTimeValue(0.0));
  EXPECT_TRUE(CompositorAnimations::IsSupportedTimeValue(4.5e9));
  EXPECT_TRUE(CompositorAnimations::IsSupportedTimeValue(-4.5e9));
  EXPECT_FALSE(CompositorAnimations::IsSupportedTimeValue(kAboveLimitSeconds));
  EXPECT_FALSE(CompositorAnimations::IsSupportedTimeValue(-kAboveLimitSeconds));
  EXPECT_FALSE(CompositorAnimations::IsSupportedTimeValue(
      std::numeric_limits<double>::infinity()));
  EXPECT_FALSE(CompositorAnimations::IsSupportedTimeValue(
      std::numeric_limits<double>::quiet_NaN()));

  auto reset_timing = [&]() {
    timing_ = Timing();
    timing_.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(10);
    timing_.iteration_count = 1;
  };

  // Start delay above 52-bit microsecond limit (even though < INT64_MAX us).
  reset_timing();
  timing_.start_delay =
      Timing::Delay(ANIMATION_TIME_DELTA_FROM_SECONDS(kAboveLimitSeconds));
  EXPECT_FALSE(ConvertTimingForCompositor(timing_, compositor_timing_, 1.0));
  timing_.start_delay =
      Timing::Delay(ANIMATION_TIME_DELTA_FROM_SECONDS(-kAboveLimitSeconds));
  EXPECT_FALSE(ConvertTimingForCompositor(timing_, compositor_timing_, 1.0));

  // Start delay divided by small playback rate exceeds limit.
  reset_timing();
  timing_.start_delay = Timing::Delay(ANIMATION_TIME_DELTA_FROM_SECONDS(1e7));
  EXPECT_FALSE(ConvertTimingForCompositor(timing_, compositor_timing_, 1e-3));

  // Iteration duration above 52-bit limit or exceeding limit when scaled.
  reset_timing();
  timing_.iteration_duration =
      ANIMATION_TIME_DELTA_FROM_SECONDS(kAboveLimitSeconds);
  EXPECT_FALSE(ConvertTimingForCompositor(timing_, compositor_timing_, 1.0));
  timing_.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(1e7);
  EXPECT_FALSE(ConvertTimingForCompositor(timing_, compositor_timing_, 1e-3));

  // Finite active duration exceeding limit with positive playback rate.
  reset_timing();
  timing_.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(1e6);
  timing_.iteration_count = 1e4;
  EXPECT_FALSE(ConvertTimingForCompositor(timing_, compositor_timing_, 1.0));

  // Infinite iterations with positive playback rate remains supported, while
  // negative playback rate is rejected.
  reset_timing();
  timing_.iteration_count = std::numeric_limits<double>::infinity();
  EXPECT_TRUE(ConvertTimingForCompositor(timing_, compositor_timing_, 1.0));
  EXPECT_FALSE(ConvertTimingForCompositor(timing_, compositor_timing_, -1.0));

  // start_offset = duration * iteration_start exceeding 52-bit limit.
  reset_timing();
  timing_.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(1e6);
  timing_.iteration_start = 1e4;
  EXPECT_FALSE(ConvertTimingForCompositor(timing_, compositor_timing_, 1.0));

  // Iteration index exceeding 32-bit int limit even with short duration.
  reset_timing();
  timing_.iteration_duration = ANIMATION_TIME_DELTA_FROM_MILLISECONDS(1);
  timing_.iteration_start = 3e9;
  EXPECT_FALSE(ConvertTimingForCompositor(timing_, compositor_timing_, 1.0));
  reset_timing();
  timing_.iteration_duration = ANIMATION_TIME_DELTA_FROM_MILLISECONDS(1);
  timing_.iteration_count = 3e9;
  EXPECT_FALSE(ConvertTimingForCompositor(timing_, compositor_timing_, 1.0));

  // active_duration + start_offset exceeding limit when each fits individually.
  reset_timing();
  timing_.iteration_duration =
      ANIMATION_TIME_DELTA_FROM_SECONDS(kHalfOverLimitSeconds);
  timing_.iteration_count = 1;
  timing_.iteration_start = 1;
  EXPECT_FALSE(ConvertTimingForCompositor(timing_, compositor_timing_, 1.0));

  // end_time = start_delay + active_duration exceeding limit when each fits.
  reset_timing();
  timing_.start_delay =
      Timing::Delay(ANIMATION_TIME_DELTA_FROM_SECONDS(kHalfOverLimitSeconds));
  timing_.iteration_duration =
      ANIMATION_TIME_DELTA_FROM_SECONDS(kHalfOverLimitSeconds);
  EXPECT_FALSE(ConvertTimingForCompositor(timing_, compositor_timing_, 1.0));

  // Hold time above limit, or exceeding limit when divided by playback rate or
  // offset by start_delay.
  reset_timing();
  EXPECT_FALSE(CompositorAnimations::ConvertTimingForCompositor(
      timing_, NormalizedTiming(timing_), base::Seconds(kAboveLimitSeconds),
      compositor_timing_, 1.0));
  EXPECT_FALSE(CompositorAnimations::ConvertTimingForCompositor(
      timing_, NormalizedTiming(timing_), base::Seconds(1e7),
      compositor_timing_, 1e-3));
  timing_.start_delay =
      Timing::Delay(ANIMATION_TIME_DELTA_FROM_SECONDS(-kHalfOverLimitSeconds));
  EXPECT_FALSE(CompositorAnimations::ConvertTimingForCompositor(
      timing_, NormalizedTiming(timing_), base::Seconds(kHalfOverLimitSeconds),
      compositor_timing_, 1.0));

  // Zero and sub-epsilon playback rates are rejected.
  reset_timing();
  EXPECT_FALSE(ConvertTimingForCompositor(timing_, compositor_timing_, 0.0));
  EXPECT_FALSE(ConvertTimingForCompositor(timing_, compositor_timing_, 1e-120));

  // A large playback rate squeezes the timeline range for finite animations,
  // but is rejected for infinite animations where ticking overflows local_time.
  reset_timing();
  EXPECT_TRUE(ConvertTimingForCompositor(timing_, compositor_timing_,
                                         kAboveLimitSeconds));
  EXPECT_TRUE(ConvertTimingForCompositor(timing_, compositor_timing_,
                                         -kAboveLimitSeconds));
  timing_.iteration_count = std::numeric_limits<double>::infinity();
  EXPECT_FALSE(ConvertTimingForCompositor(timing_, compositor_timing_,
                                          kAboveLimitSeconds));
  EXPECT_FALSE(ConvertTimingForCompositor(timing_, compositor_timing_,
                                          std::numeric_limits<double>::max()));
}

TEST_P(AnimationCompositorAnimationsTest,
       ConvertTimingForCompositorIterationStart) {
  timing_.iteration_start = 2.2;
  EXPECT_TRUE(ConvertTimingForCompositor(timing_, compositor_timing_));
}

TEST_P(AnimationCompositorAnimationsTest,
       ConvertTimingForCompositorIterationCount) {
  timing_.iteration_count = 5.0;
  EXPECT_TRUE(ConvertTimingForCompositor(timing_, compositor_timing_));
  EXPECT_EQ(5, compositor_timing_.adjusted_iteration_count);

  timing_.iteration_count = 5.5;
  EXPECT_TRUE(ConvertTimingForCompositor(timing_, compositor_timing_));
  EXPECT_EQ(5.5, compositor_timing_.adjusted_iteration_count);

  timing_.iteration_count = std::numeric_limits<double>::infinity();
  EXPECT_TRUE(ConvertTimingForCompositor(timing_, compositor_timing_));
  EXPECT_EQ(std::numeric_limits<double>::infinity(),
            compositor_timing_.adjusted_iteration_count);

  timing_.iteration_count = std::numeric_limits<double>::infinity();
  timing_.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(5);
  timing_.start_delay = Timing::Delay(ANIMATION_TIME_DELTA_FROM_SECONDS(-6.0));
  EXPECT_TRUE(ConvertTimingForCompositor(timing_, compositor_timing_));
  EXPECT_FALSE(compositor_timing_.hold_time.has_value());
  EXPECT_DOUBLE_EQ(-6.0, compositor_timing_.start_delay.InSecondsF());
  EXPECT_EQ(std::numeric_limits<double>::infinity(),
            compositor_timing_.adjusted_iteration_count);
}

TEST_P(AnimationCompositorAnimationsTest,
       ConvertTimingForCompositorIterationsAndStartDelay) {
  timing_.iteration_count = 4.0;
  timing_.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(5);

  timing_.start_delay = Timing::Delay(ANIMATION_TIME_DELTA_FROM_SECONDS(6.0));
  EXPECT_TRUE(ConvertTimingForCompositor(timing_, compositor_timing_));
  EXPECT_FALSE(compositor_timing_.hold_time.has_value());
  EXPECT_DOUBLE_EQ(6.0, compositor_timing_.start_delay.InSecondsF());
  EXPECT_DOUBLE_EQ(4.0, compositor_timing_.adjusted_iteration_count);

  timing_.start_delay = Timing::Delay(ANIMATION_TIME_DELTA_FROM_SECONDS(-6.0));
  EXPECT_TRUE(ConvertTimingForCompositor(timing_, compositor_timing_));
  EXPECT_FALSE(compositor_timing_.hold_time.has_value());
  EXPECT_DOUBLE_EQ(-6.0, compositor_timing_.start_delay.InSecondsF());
  EXPECT_DOUBLE_EQ(4.0, compositor_timing_.adjusted_iteration_count);

  timing_.start_delay = Timing::Delay(ANIMATION_TIME_DELTA_FROM_SECONDS(21.0));
  EXPECT_TRUE(ConvertTimingForCompositor(timing_, compositor_timing_));
}

TEST_P(AnimationCompositorAnimationsTest, ConvertTimingForCompositorDirection) {
  timing_.direction = Timing::PlaybackDirection::NORMAL;
  EXPECT_TRUE(ConvertTimingForCompositor(timing_, compositor_timing_));
  EXPECT_EQ(compositor_timing_.direction, Timing::PlaybackDirection::NORMAL);

  timing_.direction = Timing::PlaybackDirection::ALTERNATE_NORMAL;
  EXPECT_TRUE(ConvertTimingForCompositor(timing_, compositor_timing_));
  EXPECT_EQ(compositor_timing_.direction,
            Timing::PlaybackDirection::ALTERNATE_NORMAL);

  timing_.direction = Timing::PlaybackDirection::ALTERNATE_REVERSE;
  EXPECT_TRUE(ConvertTimingForCompositor(timing_, compositor_timing_));
  EXPECT_EQ(compositor_timing_.direction,
            Timing::PlaybackDirection::ALTERNATE_REVERSE);

  timing_.direction = Timing::PlaybackDirection::REVERSE;
  EXPECT_TRUE(ConvertTimingForCompositor(timing_, compositor_timing_));
  EXPECT_EQ(compositor_timing_.direction, Timing::PlaybackDirection::REVERSE);
}

TEST_P(AnimationCompositorAnimationsTest,
       ConvertTimingForCompositorDirectionIterationsAndStartDelay) {
  timing_.direction = Timing::PlaybackDirection::ALTERNATE_NORMAL;
  timing_.iteration_count = 4.0;
  timing_.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(5);
  timing_.start_delay = Timing::Delay(ANIMATION_TIME_DELTA_FROM_SECONDS(-6.0));
  EXPECT_TRUE(ConvertTimingForCompositor(timing_, compositor_timing_));
  EXPECT_FALSE(compositor_timing_.hold_time.has_value());
  EXPECT_DOUBLE_EQ(-6.0, compositor_timing_.start_delay.InSecondsF());
  EXPECT_EQ(4, compositor_timing_.adjusted_iteration_count);
  EXPECT_EQ(compositor_timing_.direction,
            Timing::PlaybackDirection::ALTERNATE_NORMAL);

  timing_.direction = Timing::PlaybackDirection::ALTERNATE_NORMAL;
  timing_.iteration_count = 4.0;
  timing_.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(5);
  timing_.start_delay = Timing::Delay(ANIMATION_TIME_DELTA_FROM_SECONDS(-11.0));
  EXPECT_TRUE(ConvertTimingForCompositor(timing_, compositor_timing_));
  EXPECT_FALSE(compositor_timing_.hold_time.has_value());
  EXPECT_DOUBLE_EQ(-11.0, compositor_timing_.start_delay.InSecondsF());
  EXPECT_EQ(4, compositor_timing_.adjusted_iteration_count);
  EXPECT_EQ(compositor_timing_.direction,
            Timing::PlaybackDirection::ALTERNATE_NORMAL);

  timing_.direction = Timing::PlaybackDirection::ALTERNATE_REVERSE;
  timing_.iteration_count = 4.0;
  timing_.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(5);
  timing_.start_delay = Timing::Delay(ANIMATION_TIME_DELTA_FROM_SECONDS(-6.0));
  EXPECT_TRUE(ConvertTimingForCompositor(timing_, compositor_timing_));
  EXPECT_FALSE(compositor_timing_.hold_time.has_value());
  EXPECT_DOUBLE_EQ(-6.0, compositor_timing_.start_delay.InSecondsF());
  EXPECT_EQ(4, compositor_timing_.adjusted_iteration_count);
  EXPECT_EQ(compositor_timing_.direction,
            Timing::PlaybackDirection::ALTERNATE_REVERSE);

  timing_.direction = Timing::PlaybackDirection::ALTERNATE_REVERSE;
  timing_.iteration_count = 4.0;
  timing_.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(5);
  timing_.start_delay = Timing::Delay(ANIMATION_TIME_DELTA_FROM_SECONDS(-11.0));
  EXPECT_TRUE(ConvertTimingForCompositor(timing_, compositor_timing_));
  EXPECT_FALSE(compositor_timing_.hold_time.has_value());
  EXPECT_DOUBLE_EQ(-11.0, compositor_timing_.start_delay.InSecondsF());
  EXPECT_EQ(4, compositor_timing_.adjusted_iteration_count);
  EXPECT_EQ(compositor_timing_.direction,
            Timing::PlaybackDirection::ALTERNATE_REVERSE);
}

TEST_P(AnimationCompositorAnimationsTest,
       CanStartEffectOnCompositorTimingFunctionLinear) {
  timing_.timing_function = linear_timing_function_;
  EXPECT_EQ(CanStartEffectOnCompositor(timing_, *keyframe_animation_effect2_),
            CompositorAnimations::kNoFailure);
  EXPECT_EQ(CanStartEffectOnCompositor(timing_, *keyframe_animation_effect5_),
            CompositorAnimations::kNoFailure);
}

TEST_P(AnimationCompositorAnimationsTest,
       CanStartEffectOnCompositorTimingFunctionCubic) {
  timing_.timing_function = cubic_ease_timing_function_;
  EXPECT_EQ(CanStartEffectOnCompositor(timing_, *keyframe_animation_effect2_),
            CompositorAnimations::kNoFailure);
  EXPECT_EQ(CanStartEffectOnCompositor(timing_, *keyframe_animation_effect5_),
            CompositorAnimations::kNoFailure);

  timing_.timing_function = cubic_custom_timing_function_;
  EXPECT_EQ(CanStartEffectOnCompositor(timing_, *keyframe_animation_effect2_),
            CompositorAnimations::kNoFailure);
  EXPECT_EQ(CanStartEffectOnCompositor(timing_, *keyframe_animation_effect5_),
            CompositorAnimations::kNoFailure);
}

TEST_P(AnimationCompositorAnimationsTest,
       CanStartEffectOnCompositorTimingFunctionSteps) {
  timing_.timing_function = step_timing_function_;
  EXPECT_EQ(CanStartEffectOnCompositor(timing_, *keyframe_animation_effect2_),
            CompositorAnimations::kNoFailure);
  EXPECT_EQ(CanStartEffectOnCompositor(timing_, *keyframe_animation_effect5_),
            CompositorAnimations::kNoFailure);
}

TEST_P(AnimationCompositorAnimationsTest,
       CanStartEffectOnCompositorTimingFunctionChainedLinear) {
  EXPECT_EQ(CanStartEffectOnCompositor(timing_, *keyframe_animation_effect2_),
            CompositorAnimations::kNoFailure);
  EXPECT_EQ(CanStartEffectOnCompositor(timing_, *keyframe_animation_effect5_),
            CompositorAnimations::kNoFailure);
}

TEST_P(AnimationCompositorAnimationsTest,
       CanStartEffectOnCompositorNonLinearTimingFunctionOnFirstOrLastFrame) {
  keyframe_vector2().at(0)->SetEasing(cubic_ease_timing_function_.get());
  keyframe_animation_effect2_ =
      MakeGarbageCollected<StringKeyframeEffectModel>(keyframe_vector2());

  keyframe_vector5().at(3)->SetEasing(cubic_ease_timing_function_.get());
  keyframe_animation_effect5_ =
      MakeGarbageCollected<StringKeyframeEffectModel>(keyframe_vector5());

  timing_.timing_function = cubic_ease_timing_function_;
  EXPECT_EQ(CanStartEffectOnCompositor(timing_, *keyframe_animation_effect2_),
            CompositorAnimations::kNoFailure);
  EXPECT_EQ(CanStartEffectOnCompositor(timing_, *keyframe_animation_effect5_),
            CompositorAnimations::kNoFailure);

  timing_.timing_function = cubic_custom_timing_function_;
  EXPECT_EQ(CanStartEffectOnCompositor(timing_, *keyframe_animation_effect2_),
            CompositorAnimations::kNoFailure);
  EXPECT_EQ(CanStartEffectOnCompositor(timing_, *keyframe_animation_effect5_),
            CompositorAnimations::kNoFailure);
}

TEST_P(AnimationCompositorAnimationsTest,
       CanStartElementOnCompositorEffectOpacity) {
  // Check that we got something effectively different.
  StringKeyframeVector key_frames = CreateDefaultKeyframeVector(
      CSSPropertyID::kOpacity, EffectModel::kCompositeReplace);
  KeyframeEffectModelBase* animation_effect =
      MakeGarbageCollected<StringKeyframeEffectModel>(key_frames);

  Timing timing;
  timing.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(1);

  // The first animation for opacity is ok to run on compositor.
  auto* keyframe_effect1 =
      MakeGarbageCollected<KeyframeEffect>(element_, animation_effect, timing);
  Animation* animation = timeline_->Play(keyframe_effect1);
  UpdateAllLifecyclePhasesForTest();

  // Now we can check that we are set up correctly.
  EXPECT_EQ(CheckCanStartEffectOnCompositor(timing, *element_.Get(), animation,
                                            *animation_effect),
            CompositorAnimations::kNoFailure);

  // Timings have to be convertible for compositor.
  EXPECT_EQ(CheckCanStartEffectOnCompositor(timing, *element_.Get(), animation,
                                            *animation_effect),
            CompositorAnimations::kNoFailure);
  timing.end_delay = Timing::Delay(ANIMATION_TIME_DELTA_FROM_SECONDS(1.0));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(CheckCanStartEffectOnCompositor(timing, *element_.Get(),
                                              animation, *animation_effect) &
              CompositorAnimations::kEffectHasUnsupportedTimingParameters);
  EXPECT_TRUE(CheckCanStartEffectOnCompositor(timing, *element_.Get(),
                                              animation, *animation_effect) &
              (CompositorAnimations::kTargetHasInvalidCompositingState |
               CompositorAnimations::kEffectHasUnsupportedTimingParameters));
}

TEST_P(AnimationCompositorAnimationsTest, ForceReduceMotion) {
  ScopedForceReduceMotionForTest force_reduce_motion(true);
  GetDocument().GetSettings()->SetPrefersReducedMotion(true);
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes slide {
        0% { transform: translateX(100px); }
        50% { transform: translateX(200px); }
        100% { transform: translateX(300px); }
      }
      html, body {
        margin: 0;
      }
    </style>
    <div id='test' style='animation: slide 2s linear'></div>
  )HTML");
  element_ = GetElementById("test");
  Animation* animation = element_->getAnimations()[0];

  // The effect should snap between keyframes at the halfway points.
  animation->setCurrentTime(MakeGarbageCollected<V8CSSNumberish>(450),
                            ASSERT_NO_EXCEPTION);
  EXPECT_NEAR(element_->GetBoundingClientRect()->x(), 100.0, 0.001);
  animation->setCurrentTime(MakeGarbageCollected<V8CSSNumberish>(550),
                            ASSERT_NO_EXCEPTION);
  EXPECT_NEAR(element_->GetBoundingClientRect()->x(), 200.0, 0.001);
  animation->setCurrentTime(MakeGarbageCollected<V8CSSNumberish>(1450),
                            ASSERT_NO_EXCEPTION);
  EXPECT_NEAR(element_->GetBoundingClientRect()->x(), 200.0, 0.001);
  animation->setCurrentTime(MakeGarbageCollected<V8CSSNumberish>(1550),
                            ASSERT_NO_EXCEPTION);
  EXPECT_NEAR(element_->GetBoundingClientRect()->x(), 300.0, 0.001);
}

TEST_P(AnimationCompositorAnimationsTest,
       ForceReduceMotionDocumentSupportsReduce) {
  ScopedForceReduceMotionForTest force_reduce_motion(true);
  GetDocument().GetSettings()->SetPrefersReducedMotion(true);
  SetBodyInnerHTML(R"HTML(
    <meta name='supports-reduced-motion' content='reduce'>
    <style>
      @keyframes slide {
        0% { transform: translateX(100px); }
        100% { transform: translateX(200px); }
      }
      html, body {
        margin: 0;
      }
    </style>
    <div id='test' style='animation: slide 1s linear'></div>
  )HTML");
  element_ = GetElementById("test");
  Animation* animation = element_->getAnimations()[0];

  // As the page has indicated support for reduce motion, the effect should not
  // jump to the nearest keyframe.
  animation->setCurrentTime(MakeGarbageCollected<V8CSSNumberish>(500),
                            ASSERT_NO_EXCEPTION);
  EXPECT_NEAR(element_->GetBoundingClientRect()->x(), 150.0, 0.001);
}

TEST_P(AnimationCompositorAnimationsTest,
       ForceReduceMotionChildDocumentSupportsReduce) {
  ScopedForceReduceMotionForTest force_reduce_motion(true);
  GetDocument().GetSettings()->SetPrefersReducedMotion(true);
  SetBodyInnerHTML(R"HTML(
    <iframe></iframe>
    <style>
      @keyframes slide {
        0% { transform: translateX(100px); }
        100% { transform: translateX(200px); }
      }
      html, body {
        margin: 0;
      }
    </style>
    <div id='parent-anim' style='animation: slide 1s linear'></div>
    )HTML");
  SetChildFrameHTML(R"HTML(
    <meta name='supports-reduced-motion' content='reduce'>
    <style>
      @keyframes slide {
        0% { transform: translateX(100px); }
        100% { transform: translateX(200px); }
      }
      html, body {
        margin: 0;
      }
    </style>
    <div id='child-anim' style='animation: slide 1s linear'></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  element_ = GetElementById("parent-anim");
  Animation* animation = element_->getAnimations()[0];

  // As the parent document does not support reduce motion, the effect will jump
  // to the nearest keyframe.
  animation->setCurrentTime(MakeGarbageCollected<V8CSSNumberish>(400),
                            ASSERT_NO_EXCEPTION);
  EXPECT_NEAR(element_->GetBoundingClientRect()->x(), 100.0, 0.001);

  // As the child document does support reduce motion, its animation will not be
  // snapped.
  Element* child_element =
      ChildDocument().getElementById(AtomicString("child-anim"));
  Animation* child_animation = child_element->getAnimations()[0];
  child_animation->setCurrentTime(MakeGarbageCollected<V8CSSNumberish>(400),
                                  ASSERT_NO_EXCEPTION);
  EXPECT_NEAR(child_element->GetBoundingClientRect()->x(), 140.0, 0.001);
}

TEST_P(AnimationCompositorAnimationsTest, CheckCanStartForceReduceMotion) {
  ScopedForceReduceMotionForTest force_reduce_motion(true);
  GetDocument().GetSettings()->SetPrefersReducedMotion(true);
  StringKeyframeEffectModel* effect = CreateKeyframeEffectModel(
      CreateReplaceOpKeyframe(CSSPropertyID::kTransform, "translateX(100px)"),
      CreateReplaceOpKeyframe(CSSPropertyID::kTransform, "translateX(200px)",
                              1));

  Timing timing;
  timing.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(2);
  auto* keyframe_effect =
      MakeGarbageCollected<KeyframeEffect>(element_, effect, timing);
  Animation* animation = timeline_->Play(keyframe_effect);
  UpdateAllLifecyclePhasesForTest();

  // The animation should not run on the compositor since we are forcing reduced
  // motion.
  EXPECT_EQ(CheckCanStartEffectOnCompositor(timing_, *element_.Get(), animation,
                                            *effect) |
                CheckCanStartElementOnCompositor(*element_.Get(), *effect),
            CompositorAnimations::kAcceleratedAnimationsDisabled);
}

TEST_P(AnimationCompositorAnimationsTest,
       CanStartElementOnCompositorEffectInvalid) {
  const auto& style = GetDocument().GetStyleResolver().InitialStyle();

  // Check that we notice the value is not animatable correctly.
  const CSSProperty& target_property1(GetCSSPropertyOutlineStyle());
  PropertyHandle target_property1h(target_property1);
  StringKeyframeEffectModel* effect1 = CreateKeyframeEffectModel(
      CreateReplaceOpKeyframe(target_property1.PropertyID(), "dotted", 0),
      CreateReplaceOpKeyframe(target_property1.PropertyID(), "dashed", 1.0));

  auto* keyframe_effect1 =
      MakeGarbageCollected<KeyframeEffect>(element_.Get(), effect1, timing_);

  Animation* animation1 = timeline_->Play(keyframe_effect1);
  effect1->SnapshotAllCompositorKeyframesIfNecessary(*element_.Get(), style,
                                                     nullptr);

  const auto& keyframes1 =
      *effect1->GetPropertySpecificKeyframes(target_property1h);
  EXPECT_EQ(2u, keyframes1.size());
  EXPECT_FALSE(keyframes1[0]->GetCompositorKeyframeValue());
  EXPECT_EQ(1u, effect1->Properties().UniqueProperties().size());
  EXPECT_TRUE(CheckCanStartEffectOnCompositor(timing_, *element_.Get(),
                                              animation1, *effect1) &
              CompositorAnimations::kUnsupportedCSSProperty);

  // Check that we notice transform is not animatable correctly on an inline.
  const CSSProperty& target_property2(GetCSSPropertyScale());
  PropertyHandle target_property2h(target_property2);
  StringKeyframeEffectModel* effect2 = CreateKeyframeEffectModel(
      CreateReplaceOpKeyframe(target_property2.PropertyID(), "1", 0),
      CreateReplaceOpKeyframe(target_property2.PropertyID(), "3", 1.0));

  auto* keyframe_effect2 =
      MakeGarbageCollected<KeyframeEffect>(inline_.Get(), effect2, timing_);

  Animation* animation2 = timeline_->Play(keyframe_effect2);
  effect2->SnapshotAllCompositorKeyframesIfNecessary(*inline_.Get(), style,
                                                     nullptr);

  const auto& keyframes2 =
      *effect2->GetPropertySpecificKeyframes(target_property2h);
  EXPECT_EQ(2u, keyframes2.size());
  EXPECT_TRUE(keyframes2[0]->GetCompositorKeyframeValue());
  EXPECT_EQ(1u, effect2->Properties().UniqueProperties().size());
  EXPECT_TRUE(CheckCanStartEffectOnCompositor(timing_, *inline_.Get(),
                                              animation2, *effect2) &
              CompositorAnimations::
                  kTransformRelatedPropertyCannotBeAcceleratedOnTarget);

  // Check that we notice the Property is not animatable correctly.
  // These ones claim to have animatable values, but we can't composite
  // the property. We also don't know the ID domain.
  const CSSProperty& target_property3(GetCSSPropertyWidth());
  PropertyHandle target_property3h(target_property3);
  StringKeyframeEffectModel* effect3 = CreateKeyframeEffectModel(
      CreateMockReplaceKeyframe(target_property3.PropertyID(), "10px", 0.0),
      CreateMockReplaceKeyframe(target_property3.PropertyID(), "20px", 1.0));

  auto* keyframe_effect3 =
      MakeGarbageCollected<KeyframeEffect>(element_.Get(), effect3, timing_);

  Animation* animation3 = timeline_->Play(keyframe_effect3);
  effect3->SnapshotAllCompositorKeyframesIfNecessary(*element_.Get(), style,
                                                     nullptr);

  const auto& keyframes3 =
      *effect3->GetPropertySpecificKeyframes(target_property3h);
  EXPECT_EQ(2u, keyframes3.size());
  EXPECT_TRUE(keyframes3[0]->GetCompositorKeyframeValue());
  EXPECT_EQ(1u, effect3->Properties().UniqueProperties().size());
  EXPECT_TRUE(CheckCanStartEffectOnCompositor(timing_, *element_.Get(),
                                              animation3, *effect3) &
              CompositorAnimations::kUnsupportedCSSProperty);
}

TEST_P(AnimationCompositorAnimationsTest,
       CanStartElementOnCompositorEffectFilter) {
  // Filter Properties use a different ID namespace
  StringKeyframeEffectModel* effect1 = CreateKeyframeEffectModel(
      CreateReplaceOpKeyframe(CSSPropertyID::kFilter, "none", 0),
      CreateReplaceOpKeyframe(CSSPropertyID::kFilter, "sepia(50%)", 1.0));

  auto* keyframe_effect1 =
      MakeGarbageCollected<KeyframeEffect>(element_.Get(), effect1, timing_);

  Animation* animation1 = timeline_->Play(keyframe_effect1);
  UpdateAllLifecyclePhasesForTest();

  // Now we can check that we are set up correctly.
  EXPECT_EQ(CheckCanStartEffectOnCompositor(timing_, *element_.Get(),
                                            animation1, *effect1),
            CompositorAnimations::kNoFailure);

  // Filters that affect neighboring pixels can't be composited.
  StringKeyframeEffectModel* effect2 = CreateKeyframeEffectModel(
      CreateReplaceOpKeyframe(CSSPropertyID::kFilter, "none", 0),
      CreateReplaceOpKeyframe(CSSPropertyID::kFilter, "blur(10px)", 1.0));

  auto* keyframe_effect2 =
      MakeGarbageCollected<KeyframeEffect>(element_.Get(), effect2, timing_);

  Animation* animation2 = timeline_->Play(keyframe_effect2);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(CheckCanStartEffectOnCompositor(timing_, *element_.Get(),
                                              animation2, *effect2) &
              CompositorAnimations::kFilterRelatedPropertyMayMovePixels);

  EXPECT_TRUE(CheckCanStartEffectOnCompositor(timing_, *element_.Get(),
                                              animation2, *effect2) &
              (CompositorAnimations::kFilterRelatedPropertyMayMovePixels |
               CompositorAnimations::kTargetHasInvalidCompositingState));
}

TEST_P(AnimationCompositorAnimationsTest,
       CanStartElementOnCompositorEffectBackdropFilter) {
  // Pixel-moving filters (such as blur) on backdrop-filter do not change layer
  // bounds and can be composited.
  StringKeyframeEffectModel* effect1 = CreateKeyframeEffectModel(
      CreateReplaceOpKeyframe(CSSPropertyID::kBackdropFilter, "none", 0),
      CreateReplaceOpKeyframe(CSSPropertyID::kBackdropFilter, "blur(10px)",
                              1.0));
  auto* keyframe_effect1 =
      MakeGarbageCollected<KeyframeEffect>(element_.Get(), effect1, timing_);
  Animation* animation1 = timeline_->Play(keyframe_effect1);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(CheckCanStartEffectOnCompositor(timing_, *element_.Get(),
                                            animation1, *effect1),
            CompositorAnimations::kNoFailure);

  // Reference filters on backdrop-filter cannot be interpolated or composited.
  StringKeyframeEffectModel* effect2 = CreateKeyframeEffectModel(
      CreateReplaceOpKeyframe(CSSPropertyID::kBackdropFilter, "none", 0),
      CreateReplaceOpKeyframe(CSSPropertyID::kBackdropFilter, "url(#f)", 1.0));
  auto* keyframe_effect2 =
      MakeGarbageCollected<KeyframeEffect>(element_.Get(), effect2, timing_);
  Animation* animation2 = timeline_->Play(keyframe_effect2);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(CheckCanStartEffectOnCompositor(timing_, *element_.Get(),
                                              animation2, *effect2) &
              CompositorAnimations::kUnsupportedCSSProperty);
}

TEST_P(AnimationCompositorAnimationsTest,
       CanStartElementOnCompositorEffectTransform) {
  const auto& style = GetDocument().GetStyleResolver().InitialStyle();

  StringKeyframeEffectModel* effect1 = CreateKeyframeEffectModel(
      CreateReplaceOpKeyframe(CSSPropertyID::kTransform, "none", 0),
      CreateReplaceOpKeyframe(CSSPropertyID::kTransform, "rotate(45deg)", 1.0));

  auto* keyframe_effect1 =
      MakeGarbageCollected<KeyframeEffect>(element_.Get(), effect1, timing_);

  Animation* animation1 = timeline_->Play(keyframe_effect1);
  effect1->SnapshotAllCompositorKeyframesIfNecessary(*element_.Get(), style,
                                                     nullptr);

  // Check if our layout object is not TransformApplicable
  EXPECT_TRUE(CheckCanStartEffectOnCompositor(timing_, *inline_.Get(),
                                              animation1, *effect1) &
              CompositorAnimations::
                  kTransformRelatedPropertyCannotBeAcceleratedOnTarget);
}

TEST_P(AnimationCompositorAnimationsTest,
       CheckCanStartEffectOnCompositorUnsupportedCSSProperties) {
  const auto& style = GetDocument().GetStyleResolver().InitialStyle();

  StringKeyframeEffectModel* effect1 = CreateKeyframeEffectModel(
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0", 0),
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "1", 1));

  auto* keyframe_effect1 =
      MakeGarbageCollected<KeyframeEffect>(element_.Get(), effect1, timing_);

  Animation* animation1 = timeline_->Play(keyframe_effect1);
  AnimationCompositingDecisionState& state =
      animation1->GetCompositingDecisionState();
  state.Reset(true);
  effect1->SnapshotAllCompositorKeyframesIfNecessary(*element_.Get(), style,
                                                     nullptr);

  // Make sure supported properties do not register a failure
  EXPECT_EQ(CheckCanStartEffectOnCompositor(timing_, *inline_.Get(), animation1,
                                            *effect1),
            CompositorAnimations::kNoFailure);
  EXPECT_EQ(state.specific_reasons->Map().find(
                SpecificCompositingDecision::kUnsupportedPropertyName),
            state.specific_reasons->Map().end());

  StringKeyframeEffectModel* effect2 = CreateKeyframeEffectModel(
      CreateReplaceOpKeyframe(CSSPropertyID::kHeight, "100px", 0),
      CreateReplaceOpKeyframe(CSSPropertyID::kHeight, "200px", 1));

  auto* keyframe_effect2 =
      MakeGarbageCollected<KeyframeEffect>(element_.Get(), effect2, timing_);

  Animation* animation2 = timeline_->Play(keyframe_effect2);
  AnimationCompositingDecisionState& state2 =
      animation2->GetCompositingDecisionState();
  state2.Reset(true);
  effect2->SnapshotAllCompositorKeyframesIfNecessary(*element_.Get(), style,
                                                     nullptr);

  // Make sure unsupported properties are reported
  EXPECT_EQ(CheckCanStartEffectOnCompositor(timing_, *inline_.Get(), animation2,
                                            *effect2),
            CompositorAnimations::kUnsupportedCSSProperty);
  auto it = state2.specific_reasons->Map().find(
      SpecificCompositingDecision::kUnsupportedPropertyName);
  ASSERT_NE(it, state2.specific_reasons->Map().end());
  ASSERT_EQ(it->value.size(), 1U);
  EXPECT_EQ(it->value.front().property->GetCSSPropertyName().ToAtomicString(),
            "height");

  StringKeyframeEffectModel* effect3 =
      MakeGarbageCollected<StringKeyframeEffectModel>(StringKeyframeVector({
          CreateReplaceOpKeyframe(CSSPropertyID::kHeight, "100px", 0),
          CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0", 0),
          CreateReplaceOpKeyframe(CSSPropertyID::kTransform, "translateY(0)",
                                  0),
          CreateReplaceOpKeyframe(CSSPropertyID::kFilter, "grayscale(50%)", 0),
          CreateReplaceOpKeyframe(CSSPropertyID::kHeight, "200px", 1),
          CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "1", 1),
          CreateReplaceOpKeyframe(CSSPropertyID::kTransform, "translateY(50px)",
                                  1),
          CreateReplaceOpKeyframe(CSSPropertyID::kFilter, "grayscale(100%)", 1),
      }));

  auto* keyframe_effect3 =
      MakeGarbageCollected<KeyframeEffect>(element_.Get(), effect3, timing_);

  Animation* animation3 = timeline_->Play(keyframe_effect3);
  AnimationCompositingDecisionState& state3 =
      animation3->GetCompositingDecisionState();
  state3.Reset(true);
  effect3->SnapshotAllCompositorKeyframesIfNecessary(*element_.Get(), style,
                                                     nullptr);

  // Make sure none of the supported properties are reported as unsupported
  EXPECT_TRUE(CheckCanStartEffectOnCompositor(timing_, *inline_.Get(),
                                              animation3, *effect3) &
              CompositorAnimations::kUnsupportedCSSProperty);
  it = state3.specific_reasons->Map().find(
      SpecificCompositingDecision::kUnsupportedPropertyName);
  ASSERT_NE(it, state3.specific_reasons->Map().end());
  ASSERT_EQ(it->value.size(), 1U);
  EXPECT_EQ(it->value.front().property->GetCSSPropertyName().ToAtomicString(),
            "height");
}

TEST_P(AnimationCompositorAnimationsTest,
       CanStartEffectOnCompositorTimingFunctionChainedCubicMatchingOffsets) {
  keyframe_vector2().at(0)->SetEasing(cubic_ease_timing_function_.get());
  keyframe_animation_effect2_ =
      MakeGarbageCollected<StringKeyframeEffectModel>(keyframe_vector2());
  EXPECT_EQ(CanStartEffectOnCompositor(timing_, *keyframe_animation_effect2_),
            CompositorAnimations::kNoFailure);

  keyframe_vector2().at(0)->SetEasing(cubic_custom_timing_function_.get());
  keyframe_animation_effect2_ =
      MakeGarbageCollected<StringKeyframeEffectModel>(keyframe_vector2());
  EXPECT_EQ(CanStartEffectOnCompositor(timing_, *keyframe_animation_effect2_),
            CompositorAnimations::kNoFailure);

  keyframe_vector5().at(0)->SetEasing(cubic_ease_timing_function_.get());
  keyframe_vector5().at(1)->SetEasing(cubic_custom_timing_function_.get());
  keyframe_vector5().at(2)->SetEasing(cubic_custom_timing_function_.get());
  keyframe_vector5().at(3)->SetEasing(cubic_custom_timing_function_.get());
  keyframe_animation_effect5_ =
      MakeGarbageCollected<StringKeyframeEffectModel>(keyframe_vector5());
  EXPECT_EQ(CanStartEffectOnCompositor(timing_, *keyframe_animation_effect5_),
            CompositorAnimations::kNoFailure);
}

TEST_P(AnimationCompositorAnimationsTest,
       CanStartEffectOnCompositorTimingFunctionMixedGood) {
  keyframe_vector5().at(0)->SetEasing(linear_timing_function_.get());
  keyframe_vector5().at(1)->SetEasing(cubic_ease_timing_function_.get());
  keyframe_vector5().at(2)->SetEasing(cubic_ease_timing_function_.get());
  keyframe_vector5().at(3)->SetEasing(linear_timing_function_.get());
  keyframe_animation_effect5_ =
      MakeGarbageCollected<StringKeyframeEffectModel>(keyframe_vector5());
  EXPECT_EQ(CanStartEffectOnCompositor(timing_, *keyframe_animation_effect5_),
            CompositorAnimations::kNoFailure);
}

TEST_P(AnimationCompositorAnimationsTest,
       CanStartEffectOnCompositorTimingFunctionWithStepOrFrameOkay) {
  keyframe_vector2().at(0)->SetEasing(step_timing_function_.get());
  keyframe_animation_effect2_ =
      MakeGarbageCollected<StringKeyframeEffectModel>(keyframe_vector2());
  EXPECT_EQ(CanStartEffectOnCompositor(timing_, *keyframe_animation_effect2_),
            CompositorAnimations::kNoFailure);

  keyframe_vector5().at(0)->SetEasing(step_timing_function_.get());
  keyframe_vector5().at(1)->SetEasing(linear_timing_function_.get());
  keyframe_vector5().at(2)->SetEasing(cubic_ease_timing_function_.get());
  keyframe_animation_effect5_ =
      MakeGarbageCollected<StringKeyframeEffectModel>(keyframe_vector5());
  EXPECT_EQ(CanStartEffectOnCompositor(timing_, *keyframe_animation_effect5_),
            CompositorAnimations::kNoFailure);

  keyframe_vector5().at(1)->SetEasing(step_timing_function_.get());
  keyframe_vector5().at(2)->SetEasing(cubic_ease_timing_function_.get());
  keyframe_vector5().at(3)->SetEasing(linear_timing_function_.get());
  keyframe_animation_effect5_ =
      MakeGarbageCollected<StringKeyframeEffectModel>(keyframe_vector5());
  EXPECT_EQ(CanStartEffectOnCompositor(timing_, *keyframe_animation_effect5_),
            CompositorAnimations::kNoFailure);

  keyframe_vector5().at(0)->SetEasing(linear_timing_function_.get());
  keyframe_vector5().at(2)->SetEasing(cubic_ease_timing_function_.get());
  keyframe_vector5().at(3)->SetEasing(step_timing_function_.get());
  keyframe_animation_effect5_ =
      MakeGarbageCollected<StringKeyframeEffectModel>(keyframe_vector5());
  EXPECT_EQ(CanStartEffectOnCompositor(timing_, *keyframe_animation_effect5_),
            CompositorAnimations::kNoFailure);
}

TEST_P(AnimationCompositorAnimationsTest, CanStartEffectOnCompositorBasic) {
  StringKeyframeVector basic_frames_vector = CreateDefaultKeyframeVector(
      CSSPropertyID::kOpacity, EffectModel::kCompositeReplace);

  StringKeyframeVector non_basic_frames_vector;
  non_basic_frames_vector.push_back(
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0", 0));
  non_basic_frames_vector.push_back(
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0.5", 0.5));
  non_basic_frames_vector.push_back(
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "1", 1));

  basic_frames_vector[0]->SetEasing(linear_timing_function_.get());
  auto* basic_frames =
      MakeGarbageCollected<StringKeyframeEffectModel>(basic_frames_vector);
  EXPECT_EQ(CanStartEffectOnCompositor(timing_, *basic_frames),
            CompositorAnimations::kNoFailure);

  basic_frames_vector[0]->SetEasing(CubicBezierTimingFunction::Preset(
      CubicBezierTimingFunction::EaseType::EASE_IN));
  basic_frames =
      MakeGarbageCollected<StringKeyframeEffectModel>(basic_frames_vector);
  EXPECT_EQ(CanStartEffectOnCompositor(timing_, *basic_frames),
            CompositorAnimations::kNoFailure);

  non_basic_frames_vector[0]->SetEasing(linear_timing_function_.get());
  non_basic_frames_vector[1]->SetEasing(CubicBezierTimingFunction::Preset(
      CubicBezierTimingFunction::EaseType::EASE_IN));
  auto* non_basic_frames =
      MakeGarbageCollected<StringKeyframeEffectModel>(non_basic_frames_vector);
  EXPECT_EQ(CanStartEffectOnCompositor(timing_, *non_basic_frames),
            CompositorAnimations::kNoFailure);

  StringKeyframeVector non_allowed_frames_vector = CreateDefaultKeyframeVector(
      CSSPropertyID::kOpacity, EffectModel::kCompositeAdd);
  auto* non_allowed_frames = MakeGarbageCollected<StringKeyframeEffectModel>(
      non_allowed_frames_vector);
  EXPECT_TRUE(CanStartEffectOnCompositor(timing_, *non_allowed_frames) &
              CompositorAnimations::kEffectHasNonReplaceCompositeMode);
}

// -----------------------------------------------------------------------
// -----------------------------------------------------------------------

TEST_P(AnimationCompositorAnimationsTest, CreateSimpleOpacityAnimation) {
  // KeyframeEffect to convert
  StringKeyframeEffectModel* effect = CreateKeyframeEffectModel(
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0.2", 0),
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0.5", 1.0));

  std::unique_ptr<cc::KeyframeModel> keyframe_model =
      ConvertToCompositorAnimation(*effect);
  EXPECT_EQ(cc::TargetProperty::OPACITY, keyframe_model->TargetProperty());
  EXPECT_EQ(1.0, keyframe_model->iterations());
  EXPECT_EQ(base::TimeDelta(), keyframe_model->start_delay());
  EXPECT_FALSE(keyframe_model->hold_time().has_value());
  EXPECT_EQ(cc::KeyframeModel::Direction::NORMAL, keyframe_model->direction());
  EXPECT_EQ(1.0, keyframe_model->playback_rate());

  std::unique_ptr<gfx::KeyframedFloatAnimationCurve> keyframed_float_curve =
      CreateKeyframedFloatAnimationCurve(keyframe_model.get());

  const std::vector<std::unique_ptr<gfx::FloatKeyframe>>& keyframes =
      keyframed_float_curve->keyframes_for_testing();
  ASSERT_EQ(2UL, keyframes.size());

  EXPECT_EQ(0, keyframes[0]->Time().InSecondsF());
  EXPECT_EQ(0.2f, keyframes[0]->Value());
  EXPECT_EQ(TimingFunction::Type::LINEAR, CreateCompositorTimingFunctionFromCC(
                                              keyframes[0]->timing_function())
                                              ->GetType());

  EXPECT_EQ(1.0, keyframes[1]->Time().InSecondsF());
  EXPECT_EQ(0.5f, keyframes[1]->Value());
  EXPECT_EQ(TimingFunction::Type::LINEAR, CreateCompositorTimingFunctionFromCC(
                                              keyframes[1]->timing_function())
                                              ->GetType());
}

TEST_P(AnimationCompositorAnimationsTest,
       CreateSimpleOpacityAnimationDuration) {
  // KeyframeEffect to convert
  StringKeyframeEffectModel* effect = CreateKeyframeEffectModel(
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0.2", 0),
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0.5", 1.0));

  const AnimationTimeDelta kDuration = ANIMATION_TIME_DELTA_FROM_SECONDS(10);
  timing_.iteration_duration = kDuration;

  std::unique_ptr<cc::KeyframeModel> keyframe_model =
      ConvertToCompositorAnimation(*effect);
  std::unique_ptr<gfx::KeyframedFloatAnimationCurve> keyframed_float_curve =
      CreateKeyframedFloatAnimationCurve(keyframe_model.get());

  const std::vector<std::unique_ptr<gfx::FloatKeyframe>>& keyframes =
      keyframed_float_curve->keyframes_for_testing();
  ASSERT_EQ(2UL, keyframes.size());

  EXPECT_EQ(kDuration, keyframes[1]->Time().InSecondsF() * kDuration);
}

TEST_P(AnimationCompositorAnimationsTest,
       CreateMultipleKeyframeOpacityAnimationLinear) {
  // KeyframeEffect to convert
  StringKeyframeEffectModel* effect = CreateKeyframeEffectModel(
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0.2", 0),
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0.0", 0.25),
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0.25", 0.5),
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0.5", 1.0));

  timing_.iteration_count = 5;
  timing_.direction = Timing::PlaybackDirection::ALTERNATE_NORMAL;

  std::unique_ptr<cc::KeyframeModel> keyframe_model =
      ConvertToCompositorAnimation(*effect, 2.0);
  EXPECT_EQ(cc::TargetProperty::OPACITY, keyframe_model->TargetProperty());
  EXPECT_EQ(5.0, keyframe_model->iterations());
  EXPECT_EQ(base::TimeDelta(), keyframe_model->start_delay());
  EXPECT_FALSE(keyframe_model->hold_time().has_value());
  EXPECT_EQ(cc::KeyframeModel::Direction::ALTERNATE_NORMAL,
            keyframe_model->direction());
  EXPECT_EQ(2.0, keyframe_model->playback_rate());

  std::unique_ptr<gfx::KeyframedFloatAnimationCurve> keyframed_float_curve =
      CreateKeyframedFloatAnimationCurve(keyframe_model.get());

  const std::vector<std::unique_ptr<gfx::FloatKeyframe>>& keyframes =
      keyframed_float_curve->keyframes_for_testing();
  ASSERT_EQ(4UL, keyframes.size());

  EXPECT_EQ(0, keyframes[0]->Time().InSecondsF());
  EXPECT_EQ(0.2f, keyframes[0]->Value());
  EXPECT_EQ(TimingFunction::Type::LINEAR, CreateCompositorTimingFunctionFromCC(
                                              keyframes[0]->timing_function())
                                              ->GetType());

  EXPECT_EQ(0.25, keyframes[1]->Time().InSecondsF());
  EXPECT_EQ(0, keyframes[1]->Value());
  EXPECT_EQ(TimingFunction::Type::LINEAR, CreateCompositorTimingFunctionFromCC(
                                              keyframes[1]->timing_function())
                                              ->GetType());

  EXPECT_EQ(0.5, keyframes[2]->Time().InSecondsF());
  EXPECT_EQ(0.25f, keyframes[2]->Value());
  EXPECT_EQ(TimingFunction::Type::LINEAR, CreateCompositorTimingFunctionFromCC(
                                              keyframes[2]->timing_function())
                                              ->GetType());

  EXPECT_EQ(1.0, keyframes[3]->Time().InSecondsF());
  EXPECT_EQ(0.5f, keyframes[3]->Value());
  EXPECT_EQ(TimingFunction::Type::LINEAR, CreateCompositorTimingFunctionFromCC(
                                              keyframes[3]->timing_function())
                                              ->GetType());
}

TEST_P(AnimationCompositorAnimationsTest,
       CreateSimpleOpacityAnimationStartDelay) {
  // KeyframeEffect to convert
  StringKeyframeEffectModel* effect = CreateKeyframeEffectModel(
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0.2", 0),
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0.5", 1.0));

  const double kStartDelay = 3.25;

  timing_.iteration_count = 5.0;
  timing_.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(1.75);
  timing_.start_delay =
      Timing::Delay(ANIMATION_TIME_DELTA_FROM_SECONDS(kStartDelay));

  std::unique_ptr<cc::KeyframeModel> keyframe_model =
      ConvertToCompositorAnimation(*effect);

  EXPECT_EQ(cc::TargetProperty::OPACITY, keyframe_model->TargetProperty());
  EXPECT_EQ(5.0, keyframe_model->iterations());
  EXPECT_EQ(kStartDelay, keyframe_model->start_delay().InSecondsF());
  EXPECT_FALSE(keyframe_model->hold_time().has_value());

  std::unique_ptr<gfx::KeyframedFloatAnimationCurve> keyframed_float_curve =
      CreateKeyframedFloatAnimationCurve(keyframe_model.get());

  const std::vector<std::unique_ptr<gfx::FloatKeyframe>>& keyframes =
      keyframed_float_curve->keyframes_for_testing();
  ASSERT_EQ(2UL, keyframes.size());

  EXPECT_EQ(1.75, keyframes[1]->Time().InSecondsF() *
                      timing_.iteration_duration->InSecondsF());
  EXPECT_EQ(0.5f, keyframes[1]->Value());
}

TEST_P(AnimationCompositorAnimationsTest,
       CreateMultipleKeyframeOpacityAnimationChained) {
  // KeyframeEffect to convert
  StringKeyframeVector frames;
  frames.push_back(CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0.2", 0));
  frames.push_back(
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0.0", 0.25));
  frames.push_back(
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0.35", 0.5));
  frames.push_back(
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0.5", 1.0));
  frames[0]->SetEasing(cubic_ease_timing_function_.get());
  frames[1]->SetEasing(linear_timing_function_.get());
  frames[2]->SetEasing(cubic_custom_timing_function_.get());
  auto* effect = MakeGarbageCollected<StringKeyframeEffectModel>(frames);

  timing_.timing_function = linear_timing_function_.get();
  timing_.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(2);
  timing_.iteration_count = 10;
  timing_.direction = Timing::PlaybackDirection::ALTERNATE_NORMAL;

  std::unique_ptr<cc::KeyframeModel> keyframe_model =
      ConvertToCompositorAnimation(*effect);
  EXPECT_EQ(cc::TargetProperty::OPACITY, keyframe_model->TargetProperty());
  EXPECT_EQ(10.0, keyframe_model->iterations());
  EXPECT_EQ(base::TimeDelta(), keyframe_model->start_delay());
  EXPECT_FALSE(keyframe_model->hold_time().has_value());
  EXPECT_EQ(cc::KeyframeModel::Direction::ALTERNATE_NORMAL,
            keyframe_model->direction());
  EXPECT_EQ(1.0, keyframe_model->playback_rate());

  std::unique_ptr<gfx::KeyframedFloatAnimationCurve> keyframed_float_curve =
      CreateKeyframedFloatAnimationCurve(keyframe_model.get());

  const std::vector<std::unique_ptr<gfx::FloatKeyframe>>& keyframes =
      keyframed_float_curve->keyframes_for_testing();
  ASSERT_EQ(4UL, keyframes.size());

  EXPECT_EQ(0, keyframes[0]->Time().InSecondsF() *
                   timing_.iteration_duration->InSecondsF());
  EXPECT_EQ(0.2f, keyframes[0]->Value());
  ExpectKeyframeTimingFunctionCubic(*keyframes[0],
                                    CubicBezierTimingFunction::EaseType::EASE);

  EXPECT_EQ(0.5, keyframes[1]->Time().InSecondsF() *
                     timing_.iteration_duration->InSecondsF());
  EXPECT_EQ(0, keyframes[1]->Value());
  EXPECT_EQ(TimingFunction::Type::LINEAR, CreateCompositorTimingFunctionFromCC(
                                              keyframes[1]->timing_function())
                                              ->GetType());

  EXPECT_EQ(1.0, keyframes[2]->Time().InSecondsF() *
                     timing_.iteration_duration->InSecondsF());
  EXPECT_EQ(0.35f, keyframes[2]->Value());
  ExpectKeyframeTimingFunctionCubic(
      *keyframes[2], CubicBezierTimingFunction::EaseType::CUSTOM);

  EXPECT_EQ(2.0, keyframes[3]->Time().InSecondsF() *
                     timing_.iteration_duration->InSecondsF());
  EXPECT_EQ(0.5f, keyframes[3]->Value());
  EXPECT_EQ(TimingFunction::Type::LINEAR, CreateCompositorTimingFunctionFromCC(
                                              keyframes[3]->timing_function())
                                              ->GetType());
}

TEST_P(AnimationCompositorAnimationsTest, CreateReversedOpacityAnimation) {
  scoped_refptr<TimingFunction> cubic_easy_flip_timing_function =
      CubicBezierTimingFunction::Create(0.0, 0.0, 0.0, 1.0);

  // KeyframeEffect to convert
  StringKeyframeVector frames;
  frames.push_back(CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0.2", 0));
  frames.push_back(
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0.0", 0.25));
  frames.push_back(
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0.25", 0.5));
  frames.push_back(
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0.5", 1.0));
  frames[0]->SetEasing(CubicBezierTimingFunction::Preset(
      CubicBezierTimingFunction::EaseType::EASE_IN));
  frames[1]->SetEasing(linear_timing_function_.get());
  frames[2]->SetEasing(cubic_easy_flip_timing_function.get());
  auto* effect = MakeGarbageCollected<StringKeyframeEffectModel>(frames);

  timing_.timing_function = linear_timing_function_.get();
  timing_.iteration_count = 10;
  timing_.direction = Timing::PlaybackDirection::ALTERNATE_REVERSE;

  std::unique_ptr<cc::KeyframeModel> keyframe_model =
      ConvertToCompositorAnimation(*effect);
  EXPECT_EQ(cc::TargetProperty::OPACITY, keyframe_model->TargetProperty());
  EXPECT_EQ(10.0, keyframe_model->iterations());
  EXPECT_EQ(base::TimeDelta(), keyframe_model->start_delay());
  EXPECT_FALSE(keyframe_model->hold_time().has_value());
  EXPECT_EQ(cc::KeyframeModel::Direction::ALTERNATE_REVERSE,
            keyframe_model->direction());
  EXPECT_EQ(1.0, keyframe_model->playback_rate());

  std::unique_ptr<gfx::KeyframedFloatAnimationCurve> keyframed_float_curve =
      CreateKeyframedFloatAnimationCurve(keyframe_model.get());

  const std::vector<std::unique_ptr<gfx::FloatKeyframe>>& keyframes =
      keyframed_float_curve->keyframes_for_testing();
  ASSERT_EQ(4UL, keyframes.size());

  EXPECT_EQ(CreateCompositorTimingFunctionFromCC(
                keyframed_float_curve->timing_function_for_testing())
                ->GetType(),
            TimingFunction::Type::LINEAR);

  EXPECT_EQ(0, keyframes[0]->Time().InSecondsF());
  EXPECT_EQ(0.2f, keyframes[0]->Value());
  ExpectKeyframeTimingFunctionCubic(
      *keyframes[0], CubicBezierTimingFunction::EaseType::EASE_IN);

  EXPECT_EQ(0.25, keyframes[1]->Time().InSecondsF());
  EXPECT_EQ(0, keyframes[1]->Value());
  EXPECT_EQ(TimingFunction::Type::LINEAR, CreateCompositorTimingFunctionFromCC(
                                              keyframes[1]->timing_function())
                                              ->GetType());

  EXPECT_EQ(0.5, keyframes[2]->Time().InSecondsF());
  EXPECT_EQ(0.25f, keyframes[2]->Value());
  ExpectKeyframeTimingFunctionCubic(
      *keyframes[2], CubicBezierTimingFunction::EaseType::CUSTOM);

  EXPECT_EQ(1.0, keyframes[3]->Time().InSecondsF());
  EXPECT_EQ(0.5f, keyframes[3]->Value());
  EXPECT_EQ(TimingFunction::Type::LINEAR, CreateCompositorTimingFunctionFromCC(
                                              keyframes[3]->timing_function())
                                              ->GetType());
}

TEST_P(AnimationCompositorAnimationsTest,
       CreateReversedOpacityAnimationNegativeStartDelay) {
  // KeyframeEffect to convert
  StringKeyframeEffectModel* effect = CreateKeyframeEffectModel(
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0.2", 0),
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0.5", 1.0));

  const double kNegativeStartDelay = -3;

  timing_.iteration_count = 5.0;
  timing_.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(1.5);
  timing_.start_delay =
      Timing::Delay(ANIMATION_TIME_DELTA_FROM_SECONDS(kNegativeStartDelay));
  timing_.direction = Timing::PlaybackDirection::ALTERNATE_REVERSE;

  std::unique_ptr<cc::KeyframeModel> keyframe_model =
      ConvertToCompositorAnimation(*effect);
  EXPECT_EQ(cc::TargetProperty::OPACITY, keyframe_model->TargetProperty());
  EXPECT_EQ(5.0, keyframe_model->iterations());
  EXPECT_EQ(kNegativeStartDelay, keyframe_model->start_delay().InSecondsF());
  EXPECT_FALSE(keyframe_model->hold_time().has_value());
  EXPECT_EQ(cc::KeyframeModel::Direction::ALTERNATE_REVERSE,
            keyframe_model->direction());
  EXPECT_EQ(1.0, keyframe_model->playback_rate());

  std::unique_ptr<gfx::KeyframedFloatAnimationCurve> keyframed_float_curve =
      CreateKeyframedFloatAnimationCurve(keyframe_model.get());

  const std::vector<std::unique_ptr<gfx::FloatKeyframe>>& keyframes =
      keyframed_float_curve->keyframes_for_testing();
  ASSERT_EQ(2UL, keyframes.size());
}

TEST_P(AnimationCompositorAnimationsTest,
       CreateSimpleOpacityAnimationFillModeNone) {
  // KeyframeEffect to convert
  StringKeyframeEffectModel* effect = CreateKeyframeEffectModel(
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0.2", 0),
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0.5", 1.0));

  timing_.fill_mode = Timing::FillMode::NONE;

  std::unique_ptr<cc::KeyframeModel> keyframe_model =
      ConvertToCompositorAnimation(*effect);
  EXPECT_EQ(cc::KeyframeModel::FillMode::NONE, keyframe_model->fill_mode());
}

TEST_P(AnimationCompositorAnimationsTest,
       CreateSimpleOpacityAnimationFillModeAuto) {
  // KeyframeEffect to convert
  StringKeyframeEffectModel* effect = CreateKeyframeEffectModel(
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0.2", 0),
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0.5", 1.0));

  timing_.fill_mode = Timing::FillMode::AUTO;

  std::unique_ptr<cc::KeyframeModel> keyframe_model =
      ConvertToCompositorAnimation(*effect);
  EXPECT_EQ(cc::TargetProperty::OPACITY, keyframe_model->TargetProperty());
  EXPECT_EQ(1.0, keyframe_model->iterations());
  EXPECT_EQ(base::TimeDelta(), keyframe_model->start_delay());
  EXPECT_FALSE(keyframe_model->hold_time().has_value());
  EXPECT_EQ(cc::KeyframeModel::Direction::NORMAL, keyframe_model->direction());
  EXPECT_EQ(1.0, keyframe_model->playback_rate());
  EXPECT_EQ(cc::KeyframeModel::FillMode::NONE, keyframe_model->fill_mode());
}

TEST_P(AnimationCompositorAnimationsTest,
       CreateSimpleOpacityAnimationWithTimingFunction) {
  // KeyframeEffect to convert
  StringKeyframeEffectModel* effect = CreateKeyframeEffectModel(
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0.2", 0),
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0.5", 1.0));

  timing_.timing_function = cubic_custom_timing_function_;

  std::unique_ptr<cc::KeyframeModel> keyframe_model =
      ConvertToCompositorAnimation(*effect);

  std::unique_ptr<gfx::KeyframedFloatAnimationCurve> keyframed_float_curve =
      CreateKeyframedFloatAnimationCurve(keyframe_model.get());

  auto curve_timing_function = CreateCompositorTimingFunctionFromCC(
      keyframed_float_curve->timing_function_for_testing());
  EXPECT_EQ(curve_timing_function->GetType(),
            TimingFunction::Type::CUBIC_BEZIER);
  const auto& cubic_timing_function =
      To<CubicBezierTimingFunction>(*curve_timing_function);
  EXPECT_EQ(cubic_timing_function.GetEaseType(),
            CubicBezierTimingFunction::EaseType::CUSTOM);
  EXPECT_EQ(cubic_timing_function.X1(), 1.0);
  EXPECT_EQ(cubic_timing_function.Y1(), 2.0);
  EXPECT_EQ(cubic_timing_function.X2(), 3.0);
  EXPECT_EQ(cubic_timing_function.Y2(), 4.0);

  const std::vector<std::unique_ptr<gfx::FloatKeyframe>>& keyframes =
      keyframed_float_curve->keyframes_for_testing();
  ASSERT_EQ(2UL, keyframes.size());

  EXPECT_EQ(0, keyframes[0]->Time().InSecondsF());
  EXPECT_EQ(0.2f, keyframes[0]->Value());
  EXPECT_EQ(TimingFunction::Type::LINEAR, CreateCompositorTimingFunctionFromCC(
                                              keyframes[0]->timing_function())
                                              ->GetType());

  EXPECT_EQ(1.0, keyframes[1]->Time().InSecondsF());
  EXPECT_EQ(0.5f, keyframes[1]->Value());
  EXPECT_EQ(TimingFunction::Type::LINEAR, CreateCompositorTimingFunctionFromCC(
                                              keyframes[1]->timing_function())
                                              ->GetType());
}

TEST_P(AnimationCompositorAnimationsTest,
       CreateCustomFloatPropertyAnimationWithNonAsciiName) {
  String property_name = "--東京都";
  RegisterProperty(GetDocument(), property_name, "<number>", "0", false);
  SetCustomProperty(property_name, "10");

  StringKeyframeEffectModel* effect = CreateKeyframeEffectModel(
      CreateReplaceOpKeyframe(property_name, "10", 0),
      CreateReplaceOpKeyframe(property_name, "20", 1.0));

  std::unique_ptr<cc::KeyframeModel> keyframe_model =
      ConvertToCompositorAnimation(*effect);
  EXPECT_EQ(cc::TargetProperty::CSS_CUSTOM_PROPERTY,
            keyframe_model->TargetProperty());
  EXPECT_EQ(keyframe_model->custom_property_name(),
            property_name.Utf8().data());
  EXPECT_FALSE(effect->RequiresPropertyNode());
}

TEST_P(AnimationCompositorAnimationsTest,
       CreateSimpleCustomFloatPropertyAnimation) {
  RegisterProperty(GetDocument(), "--foo", "<number>", "0", false);
  SetCustomProperty("--foo", "10");

  StringKeyframeEffectModel* effect =
      CreateKeyframeEffectModel(CreateReplaceOpKeyframe("--foo", "10", 0),
                                CreateReplaceOpKeyframe("--foo", "20", 1.0));

  std::unique_ptr<cc::KeyframeModel> keyframe_model =
      ConvertToCompositorAnimation(*effect);
  EXPECT_EQ(cc::TargetProperty::CSS_CUSTOM_PROPERTY,
            keyframe_model->TargetProperty());

  std::unique_ptr<gfx::KeyframedFloatAnimationCurve> keyframed_float_curve =
      CreateKeyframedFloatAnimationCurve(keyframe_model.get());

  const std::vector<std::unique_ptr<gfx::FloatKeyframe>>& keyframes =
      keyframed_float_curve->keyframes_for_testing();
  ASSERT_EQ(2UL, keyframes.size());

  EXPECT_EQ(0, keyframes[0]->Time().InSecondsF());
  EXPECT_EQ(10, keyframes[0]->Value());
  EXPECT_EQ(TimingFunction::Type::LINEAR, CreateCompositorTimingFunctionFromCC(
                                              keyframes[0]->timing_function())
                                              ->GetType());

  EXPECT_EQ(1.0, keyframes[1]->Time().InSecondsF());
  EXPECT_EQ(20, keyframes[1]->Value());
  EXPECT_EQ(TimingFunction::Type::LINEAR, CreateCompositorTimingFunctionFromCC(
                                              keyframes[1]->timing_function())
                                              ->GetType());
}

TEST_P(AnimationCompositorAnimationsTest,
       CreateSimpleCustomColorPropertyAnimation) {
  RegisterProperty(GetDocument(), "--foo", "<color>", "rgb(0, 0, 0)", false);
  SetCustomProperty("--foo", "rgb(0, 0, 0)");

  StringKeyframeEffectModel* effect = CreateKeyframeEffectModel(
      CreateReplaceOpKeyframe("--foo", "rgb(0, 0, 0)", 0),
      CreateReplaceOpKeyframe("--foo", "rgb(0, 255, 0)", 1.0));

  std::unique_ptr<cc::KeyframeModel> keyframe_model =
      ConvertToCompositorAnimation(*effect);
  EXPECT_EQ(cc::TargetProperty::CSS_CUSTOM_PROPERTY,
            keyframe_model->TargetProperty());

  std::unique_ptr<gfx::KeyframedColorAnimationCurve> keyframed_color_curve =
      CreateKeyframedColorAnimationCurve(keyframe_model.get());

  const std::vector<std::unique_ptr<gfx::ColorKeyframe>>& keyframes =
      keyframed_color_curve->keyframes_for_testing();
  ASSERT_EQ(2UL, keyframes.size());

  EXPECT_EQ(0, keyframes[0]->Time().InSecondsF());
  EXPECT_EQ(SkColorSetRGB(0, 0, 0), keyframes[0]->Value());
  EXPECT_EQ(TimingFunction::Type::LINEAR, CreateCompositorTimingFunctionFromCC(
                                              keyframes[0]->timing_function())
                                              ->GetType());

  EXPECT_EQ(1.0, keyframes[1]->Time().InSecondsF());
  EXPECT_EQ(SkColorSetRGB(0, 0xFF, 0), keyframes[1]->Value());
  EXPECT_EQ(TimingFunction::Type::LINEAR, CreateCompositorTimingFunctionFromCC(
                                              keyframes[1]->timing_function())
                                              ->GetType());
}

TEST_P(AnimationCompositorAnimationsTest, MixedCustomPropertyAnimation) {
  RegisterProperty(GetDocument(), "--foo", "<number> | <color>", "0", false);
  SetCustomProperty("--foo", "0");

  StringKeyframeEffectModel* effect = CreateKeyframeEffectModel(
      CreateReplaceOpKeyframe("--foo", "20", 0),
      CreateReplaceOpKeyframe("--foo", "rgb(0, 255, 0)", 1.0));

  EXPECT_TRUE(CanStartEffectOnCompositor(timing_, *effect) &
              CompositorAnimations::kMixedKeyframeValueTypes);
}

TEST_P(AnimationCompositorAnimationsTest,
       CancelIncompatibleCompositorAnimations) {
  Persistent<GCedHeapVector<Member<StringKeyframe>>> key_frames =
      MakeGarbageCollected<GCedHeapVector<Member<StringKeyframe>>>(
          CreateDefaultKeyframeVector(CSSPropertyID::kOpacity,
                                      EffectModel::kCompositeReplace));
  KeyframeEffectModelBase* animation_effect1 =
      MakeGarbageCollected<StringKeyframeEffectModel>(
          StringKeyframeEffectModel::KeyframeVector(*key_frames.Get()));
  KeyframeEffectModelBase* animation_effect2 =
      MakeGarbageCollected<StringKeyframeEffectModel>(
          StringKeyframeEffectModel::KeyframeVector(*key_frames.Get()));

  Timing timing;
  timing.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(1);

  // The first animation for opacity is ok to run on compositor.
  auto* keyframe_effect1 = MakeGarbageCollected<KeyframeEffect>(
      element_.Get(), animation_effect1, timing);
  Animation* animation1 = timeline_->Play(keyframe_effect1);
  const auto& style = GetDocument().GetStyleResolver().InitialStyle();
  animation_effect1->SnapshotAllCompositorKeyframesIfNecessary(*element_.Get(),
                                                               style, nullptr);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(CheckCanStartEffectOnCompositor(timing, *element_.Get(), animation1,
                                            *animation_effect1),
            CompositorAnimations::kNoFailure);
  animation1->NotifyReady(ANIMATION_TIME_DELTA_FROM_MILLISECONDS(0));

  // The second animation for opacity is not ok to run on compositor.
  auto* keyframe_effect2 = MakeGarbageCollected<KeyframeEffect>(
      element_.Get(), animation_effect2, timing);
  Animation* animation2 = timeline_->Play(keyframe_effect2);
  animation_effect2->SnapshotAllCompositorKeyframesIfNecessary(*element_.Get(),
                                                               style, nullptr);
  EXPECT_TRUE(CheckCanStartEffectOnCompositor(timing, *element_.Get(),
                                              animation2, *animation_effect2) &
              CompositorAnimations::kTargetHasIncompatibleAnimations);
  EXPECT_FALSE(animation2->HasActiveAnimationsOnCompositor());

  // A fallback to blink implementation needed, so cancel all compositor-side
  // opacity animations for this element.
  animation2->CancelIncompatibleAnimationsOnCompositor();

  EXPECT_FALSE(animation1->HasActiveAnimationsOnCompositor());
  EXPECT_FALSE(animation2->HasActiveAnimationsOnCompositor());

  SimulateFrame(0);
  EXPECT_EQ(2U, element_->GetElementAnimations()->Animations().size());

  // After finishing and collecting garbage there should be no
  // ElementAnimations on the element.
  SimulateFrame(1.);
  ThreadState::Current()->CollectAllGarbageForTesting();
  EXPECT_TRUE(element_->GetElementAnimations()->Animations().empty());
}

namespace {

void UpdateDummyTransformNode(ObjectPaintProperties& properties,
                              CompositingReasons reasons) {
  TransformPaintPropertyNode::State state;
  state.direct_compositing_reasons = reasons;
  properties.UpdateTransform(TransformPaintPropertyNode::Root(),
                             std::move(state));
}

void UpdateDummyEffectNode(ObjectPaintProperties& properties,
                           CompositingReasons reasons) {
  EffectPaintPropertyNode::State state;
  state.direct_compositing_reasons = reasons;
  properties.UpdateEffect(EffectPaintPropertyNode::Root(), std::move(state));
}

}  // namespace

TEST_P(AnimationCompositorAnimationsTest,
       CanStartElementOnCompositorTransformBasedOnPaintProperties) {
  Persistent<Element> element =
      GetDocument().CreateElementForBinding(AtomicString("shared"));
  LayoutObjectProxy* layout_object = LayoutObjectProxy::Create(element.Get());
  layout_object->EnsureIdForTestingProxy();
  element->SetLayoutObject(layout_object);

  auto& properties = layout_object->GetMutableForPainting()
                         .FirstFragment()
                         .EnsurePaintProperties();

  // Add a transform with a compositing reason, which should allow starting
  // animation.
  UpdateDummyTransformNode(properties,
                           {CompositingReason::kActiveTransformAnimation});
  EXPECT_EQ(
      CheckCanStartElementOnCompositor(*element, *keyframe_animation_effect2_),
      CompositorAnimations::kNoFailure);

  // Setting to CompositingReasonNone should produce false.
  UpdateDummyTransformNode(properties, {});
  EXPECT_TRUE(
      CheckCanStartElementOnCompositor(*element, *keyframe_animation_effect2_) &
      CompositorAnimations::kTargetHasInvalidCompositingState);

  // Clearing the transform node entirely should also produce false.
  properties.ClearTransform();
  EXPECT_TRUE(
      CheckCanStartElementOnCompositor(*element, *keyframe_animation_effect2_) &
      CompositorAnimations::kTargetHasInvalidCompositingState);

  element->SetLayoutObject(nullptr);
  LayoutObjectProxy::Dispose(layout_object);
}

TEST_P(AnimationCompositorAnimationsTest,
       CanStartElementOnCompositorEffectBasedOnPaintProperties) {
  Persistent<Element> element =
      GetDocument().CreateElementForBinding(AtomicString("shared"));
  LayoutObjectProxy* layout_object = LayoutObjectProxy::Create(element.Get());
  layout_object->EnsureIdForTestingProxy();
  element->SetLayoutObject(layout_object);

  auto& properties = layout_object->GetMutableForPainting()
                         .FirstFragment()
                         .EnsurePaintProperties();

  // Add an effect with a compositing reason, which should allow starting
  // animation.
  UpdateDummyEffectNode(properties,
                        {CompositingReason::kActiveTransformAnimation});
  EXPECT_EQ(
      CheckCanStartElementOnCompositor(*element, *keyframe_animation_effect2_),
      CompositorAnimations::kNoFailure);

  // Setting to CompositingReasonNone should produce false.
  UpdateDummyEffectNode(properties, {});
  EXPECT_TRUE(
      CheckCanStartElementOnCompositor(*element, *keyframe_animation_effect2_) &
      CompositorAnimations::kTargetHasInvalidCompositingState);

  // Clearing the effect node entirely should also produce false.
  properties.ClearEffect();
  EXPECT_TRUE(
      CheckCanStartElementOnCompositor(*element, *keyframe_animation_effect2_) &
      CompositorAnimations::kTargetHasInvalidCompositingState);

  element->SetLayoutObject(nullptr);
  LayoutObjectProxy::Dispose(layout_object);
}

TEST_P(AnimationCompositorAnimationsTest, TrackRafAnimation) {
  LoadTestData("raf-countdown.html");

  cc::AnimationHost* host =
      GetFrame()->GetDocument()->View()->GetCompositorAnimationHost();

  // The test file registers two rAF 'animations'; one which ends after 5
  // iterations and the other that ends after 10.
  for (int i = 0; i < 9; i++) {
    BeginFrame();
    EXPECT_TRUE(host->CurrentFrameHadRAF());
    EXPECT_TRUE(host->NextFrameHasPendingRAF());
  }

  // On the 10th iteration, there should be a current rAF, but no more pending
  // rAFs.
  BeginFrame();
  EXPECT_TRUE(host->CurrentFrameHadRAF());
  EXPECT_FALSE(host->NextFrameHasPendingRAF());

  // On the 11th iteration, there should be no more rAFs firing.
  BeginFrame();
  EXPECT_FALSE(host->CurrentFrameHadRAF());
  EXPECT_FALSE(host->NextFrameHasPendingRAF());
}

TEST_P(AnimationCompositorAnimationsTest, TrackRafAnimationTimeout) {
  LoadTestData("raf-timeout.html");

  cc::AnimationHost* host =
      GetFrame()->GetDocument()->View()->GetCompositorAnimationHost();

  // The test file executes a rAF, which fires a setTimeout for the next rAF.
  // Even with setTimeout(func, 0), the next rAF is not considered pending.
  BeginFrame();
  EXPECT_TRUE(host->CurrentFrameHadRAF());
  EXPECT_FALSE(host->NextFrameHasPendingRAF());
}

TEST_P(AnimationCompositorAnimationsTest, TrackSVGAnimation) {
  LoadTestData("svg-smil-animation.html");

  cc::AnimationHost* host = GetFrame()->View()->GetCompositorAnimationHost();

  BeginFrame();
  EXPECT_TRUE(host->HasSmilAnimation());
}

TEST_P(AnimationCompositorAnimationsTest, TrackRafAnimationNoneRegistered) {
  SetBodyInnerHTML("<div id='box'></div>");

  // Run a full frame after loading the test data so that scripted animations
  // are serviced and data propagated.
  BeginFrame();

  // The HTML does not have any rAFs.
  cc::AnimationHost* host =
      GetFrame()->GetDocument()->View()->GetCompositorAnimationHost();
  EXPECT_FALSE(host->CurrentFrameHadRAF());
  EXPECT_FALSE(host->NextFrameHasPendingRAF());

  // And still shouldn't after another frame.
  BeginFrame();
  EXPECT_FALSE(host->CurrentFrameHadRAF());
  EXPECT_FALSE(host->NextFrameHasPendingRAF());
}

TEST_P(AnimationCompositorAnimationsTest, CompositedCustomProperty) {
  RegisterProperty(GetDocument(), "--foo", "<number>", "0", false);
  SetCustomProperty("--foo", "0");
  StringKeyframeEffectModel* effect =
      CreateKeyframeEffectModel(CreateReplaceOpKeyframe("--foo", "20", 0),
                                CreateReplaceOpKeyframe("--foo", "100", 1.0));
  LoadTestData("custom-property.html");
  Document* document = GetFrame()->GetDocument();
  Element* target = document->getElementById(AtomicString("target"));
  // Make sure the animation is started on the compositor.
  EXPECT_EQ(CheckCanStartElementOnCompositor(*target, *effect),
            CompositorAnimations::kNoFailure);
}

TEST_P(AnimationCompositorAnimationsTest, CompositedTransformAnimation) {
  LoadTestData("transform-animation.html");
  Document* document = GetFrame()->GetDocument();
  Element* target = document->getElementById(AtomicString("target"));
  const ObjectPaintProperties* properties =
      target->GetLayoutObject()->FirstFragment().PaintProperties();
  ASSERT_NE(nullptr, properties);
  const auto* transform = properties->Transform();
  ASSERT_NE(nullptr, transform);
  EXPECT_TRUE(transform->HasDirectCompositingReasons());
  EXPECT_TRUE(transform->HasActiveTransformAnimation());

  // Make sure the animation state is initialized in paint properties.
  auto* property_trees =
      document->View()->RootCcLayer()->layer_tree_host()->property_trees();
  const auto* cc_transform =
      property_trees->transform_tree().FindNodeFromElementId(
          transform->GetCompositorElementId());
  ASSERT_NE(nullptr, cc_transform);
  EXPECT_TRUE(cc_transform->has_potential_animation);
  EXPECT_TRUE(cc_transform->is_currently_animating);
  EXPECT_EQ(1.f, cc_transform->maximum_animation_scale);

  // Make sure the animation is started on the compositor.
  EXPECT_EQ(
      CheckCanStartElementOnCompositor(*target, *keyframe_animation_effect2_),
      CompositorAnimations::kNoFailure);
  EXPECT_EQ(document->Timeline().AnimationsNeedingUpdateCount(), 1u);
}

TEST_P(AnimationCompositorAnimationsTest, CompositedScaleAnimation) {
  LoadTestData("scale-animation.html");
  Document* document = GetFrame()->GetDocument();
  Element* target = document->getElementById(AtomicString("target"));
  const ObjectPaintProperties* properties =
      target->GetLayoutObject()->FirstFragment().PaintProperties();
  ASSERT_NE(nullptr, properties);
  const auto* transform = properties->Transform();
  ASSERT_NE(nullptr, transform);
  EXPECT_TRUE(transform->HasDirectCompositingReasons());
  EXPECT_TRUE(transform->HasActiveTransformAnimation());

  // Make sure the animation state is initialized in paint properties.
  auto* property_trees =
      document->View()->RootCcLayer()->layer_tree_host()->property_trees();
  const auto* cc_transform =
      property_trees->transform_tree().FindNodeFromElementId(
          transform->GetCompositorElementId());
  ASSERT_NE(nullptr, cc_transform);
  EXPECT_TRUE(cc_transform->has_potential_animation);
  EXPECT_TRUE(cc_transform->is_currently_animating);
  EXPECT_EQ(5.f, cc_transform->maximum_animation_scale);

  // Make sure the animation is started on the compositor.
  EXPECT_EQ(
      CheckCanStartElementOnCompositor(*target, *keyframe_animation_effect2_),
      CompositorAnimations::kNoFailure);
  EXPECT_EQ(document->Timeline().AnimationsNeedingUpdateCount(), 1u);
}

TEST_P(AnimationCompositorAnimationsTest,
       NonAnimatedTransformPropertyChangeGetsUpdated) {
  LoadTestData("transform-animation-update.html");
  Document* document = GetFrame()->GetDocument();
  Element* target = document->getElementById(AtomicString("target"));
  const ObjectPaintProperties* properties =
      target->GetLayoutObject()->FirstFragment().PaintProperties();
  ASSERT_NE(nullptr, properties);
  const auto* transform = properties->Transform();
  ASSERT_NE(nullptr, transform);
  // Make sure composited animation is running on #target.
  EXPECT_TRUE(transform->HasDirectCompositingReasons());
  EXPECT_TRUE(transform->HasActiveTransformAnimation());
  EXPECT_EQ(
      CheckCanStartElementOnCompositor(*target, *keyframe_animation_effect2_),
      CompositorAnimations::kNoFailure);
  // Make sure the animation state is initialized in paint properties.
  auto* property_trees =
      document->View()->RootCcLayer()->layer_tree_host()->property_trees();
  const auto* cc_transform =
      property_trees->transform_tree().FindNodeFromElementId(
          transform->GetCompositorElementId());
  ASSERT_NE(nullptr, cc_transform);
  EXPECT_TRUE(cc_transform->has_potential_animation);
  EXPECT_TRUE(cc_transform->is_currently_animating);
  // Make sure the animation is started on the compositor.
  EXPECT_EQ(document->Timeline().AnimationsNeedingUpdateCount(), 1u);
  // Make sure the backface-visibility is correctly set, both in blink and on
  // the cc::Layer.
  EXPECT_FALSE(transform->Matrix().IsIdentity());  // Rotated
  EXPECT_EQ(transform->GetBackfaceVisibilityForTesting(),
            TransformPaintPropertyNode::BackfaceVisibility::kVisible);
  const auto& layer =
      *CcLayersByDOMElementId(document->View()->RootCcLayer(), "target")[0];
  EXPECT_FALSE(layer.should_check_backface_visibility());

  // Change the backface visibility, while the compositor animation is
  // happening.
  target->setAttribute(html_names::kClassAttr, AtomicString("backface-hidden"));
  ForceFullCompositingUpdate();
  // Make sure the setting made it to both blink and all the way to CC.
  EXPECT_EQ(transform->GetBackfaceVisibilityForTesting(),
            TransformPaintPropertyNode::BackfaceVisibility::kHidden);
  EXPECT_TRUE(layer.should_check_backface_visibility())
      << "Change to hidden did not get propagated to CC";
  // Make sure the animation state is initialized in paint properties after
  // blink pushing new paint properties without animation state change.
  property_trees =
      document->View()->RootCcLayer()->layer_tree_host()->property_trees();
  cc_transform = property_trees->transform_tree().FindNodeFromElementId(
      transform->GetCompositorElementId());
  ASSERT_NE(nullptr, cc_transform);
  EXPECT_TRUE(cc_transform->has_potential_animation);
  EXPECT_TRUE(cc_transform->is_currently_animating);
}

TEST_P(AnimationCompositorAnimationsTest,
       ContentVisibilityHiddenChildElementIsNOOP) {
  SetBodyInnerHTML(R"HTML(
    <style>
      body {
        content-visibility: hidden;
      }
    </style>
    <div>
      <div id="target"></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  Element* target = GetElementById("target");

  // We will not get a layout object if our parent has content-visibility:
  // hidden.
  EXPECT_EQ(target->GetLayoutObject(), nullptr);

  // Page may force layout anyway, for example by polling clientHeight in
  // javascript, or other layout properties.
  GetDocument().UpdateStyleAndLayoutForNode(target,
                                            DocumentUpdateReason::kTest);
  UpdateAllLifecyclePhasesForTest();

  // Our LO will attach at this point.
  EXPECT_NE(target->GetLayoutObject(), nullptr);

  // Typical animation started by WAAPI.
  StringKeyframeEffectModel* effect = CreateKeyframeEffectModel(
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0", 0),
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "1", 1.0));
  Timing timing;
  timing.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(2);
  auto* keyframe_effect =
      MakeGarbageCollected<KeyframeEffect>(element_, effect, timing);
  Animation* animation = timeline_->Play(keyframe_effect);
  UpdateAllLifecyclePhasesForTest();

  // The animation should not start because it is no-op.
  // TODO(clchambers): Invalid compositing state should be removed from here.
  EXPECT_EQ(CompositorAnimations::kAnimationHasNoVisibleChange |
                CompositorAnimations::kTargetHasInvalidCompositingState,
            animation->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric));
}

TEST_P(AnimationCompositorAnimationsTest,
       TransformsOnSVGChildrenStartOnCompositor) {
  LoadTestData("transform-animation-on-svg.html");
  Document* document = GetFrame()->GetDocument();
  EXPECT_EQ(document->Timeline().AnimationsNeedingUpdateCount(), 4u);
  StaticElementList* rects = document->QuerySelectorAll(AtomicString("rect"));
  for (unsigned i = 0; i < rects->length(); ++i) {
    Element* rect = rects->item(i);
    Animation* animation =
        rect->GetElementAnimations()->Animations().begin()->key;
    EXPECT_EQ(CompositorAnimations::kNoFailure,
              animation->CheckCanStartAnimationOnCompositor(
                  document->View()->GetPaintArtifactCompositor(),
                  StartOnCompositorReason::kGeneric));
    EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());
  }
}

// Regression test for https://crbug.com/999333. We were relying on the Document
// always having Settings, which will not be the case if it is not attached to a
// Frame.
TEST_P(AnimationCompositorAnimationsTest,
       DocumentWithoutSettingShouldNotCauseCrash) {
  SetBodyInnerHTML("<div id='target'></div>");
  Element* target = GetElementById("target");
  ASSERT_TRUE(target);

  ScopedNullExecutionContext execution_context;
  // Move the target element to another Document, that does not have a frame
  // (and thus no Settings).
  Document* another_document =
      Document::CreateForTest(execution_context.GetExecutionContext());
  ASSERT_FALSE(another_document->GetSettings());

  another_document->adoptNode(target, ASSERT_NO_EXCEPTION);

  // This should not crash.
  EXPECT_NE(
      CheckCanStartElementOnCompositor(*target, *keyframe_animation_effect2_),
      CompositorAnimations::kNoFailure);
}

TEST_P(AnimationCompositorAnimationsTest, DetachCompositorTimelinesTest) {
  LoadTestData("transform-animation.html");
  Document* document = GetFrame()->GetDocument();
  cc::AnimationHost* host = document->View()->GetCompositorAnimationHost();

  Element* target = document->getElementById(AtomicString("target"));
  const Animation& animation =
      *target->GetElementAnimations()->Animations().begin()->key;
  EXPECT_TRUE(animation.GetCompositorAnimation());

  cc::AnimationTimeline* compositor_timeline =
      animation.TimelineInternal()->CompositorTimeline();
  ASSERT_TRUE(compositor_timeline);
  int id = compositor_timeline->id();
  ASSERT_TRUE(host->GetTimelineById(id));
  document->GetDocumentAnimations().DetachCompositorTimelines();
  ASSERT_FALSE(host->GetTimelineById(id));
}

TEST_P(AnimationCompositorAnimationsTest,
       CanStartTransformAnimationOnCompositorForSVG) {
  SetBodyInnerHTML(R"HTML(
    <style>
      .animate {
        width: 100px;
        height: 100px;
        animation: wave 1s infinite;
      }
      @keyframes wave {
        0% { transform: rotate(-5deg); }
        100% { transform: rotate(5deg); }
      }
    </style>
    <svg id="svg" class="animate">
      <rect id="rect" class="animate"/>
      <rect id="rect-useref" class="animate"/>
      <rect id="rect-smil" class="animate">
        <animateMotion dur="10s" repeatCount="indefinite"
                       path="M0,0 L100,100 z"/>
      </rect>
      <rect id="rect-effect" class="animate"
            vector-effect="non-scaling-stroke"/>
      <g id="g-effect" class="animate">
        <rect class="animate" vector-effect="non-scaling-stroke"/>
      </g>
      <svg id="nested-svg" class="animate"/>
      <svg id="nested-svg-offset" class="animate" x="10"/>
      <svg id="nested-svg-viewbox" class="animate" viewBox="0 0 50 50"/>
      <svg id="nested-svg-identity-viewbox" class="animate"
           viewBox="0 0 100 100"/>
      <svg id="nested-svg-zoomed" class="animate" style="zoom: 1.5"/>
      <svg id="nested-svg-vector-effect" class="animate">
        <rect class="animate" vector-effect="non-scaling-stroke"/>
      </svg>
      <foreignObject id="foreign" class="animate"/>
      <foreignObject id="foreign-zoomed" class="animate"
                     style="zoom: 1.5; will-change: opacity"/>
      <use id="use" href="#rect-useref" class="animate"/>
      <use id="use-offset" href="#rect-useref" x="10" class="animate"/>
    </svg>
    <svg id="svg-zoomed" class="animate" style="zoom: 1.5">
      <rect id="rect-zoomed" class="animate"/>
    </svg>
  )HTML");

  auto CanStartAnimation = [&](const char* id) -> bool {
    return CompositorAnimations::CanStartTransformAnimationOnCompositorForSVG(
        To<SVGElement>(*GetElementById(id)));
  };

  EXPECT_TRUE(CanStartAnimation("svg"));
  EXPECT_TRUE(CanStartAnimation("rect"));
  EXPECT_TRUE(CanStartAnimation("rect-useref"));
  EXPECT_FALSE(CanStartAnimation("rect-smil"));
  EXPECT_FALSE(CanStartAnimation("rect-effect"));
  EXPECT_FALSE(CanStartAnimation("g-effect"));
  EXPECT_TRUE(CanStartAnimation("nested-svg"));
  EXPECT_FALSE(CanStartAnimation("nested-svg-offset"));
  EXPECT_FALSE(CanStartAnimation("nested-svg-viewbox"));
  EXPECT_TRUE(CanStartAnimation("nested-svg-identity-viewbox"));
  EXPECT_TRUE(CanStartAnimation("nested-svg-zoomed"));
  EXPECT_FALSE(CanStartAnimation("nested-svg-vector-effect"));
  EXPECT_TRUE(CanStartAnimation("foreign"));
  EXPECT_FALSE(CanStartAnimation("foreign-zoomed"));
  EXPECT_TRUE(CanStartAnimation("use"));
  EXPECT_FALSE(CanStartAnimation("use-offset"));

  EXPECT_TRUE(CanStartAnimation("svg-zoomed"));
  EXPECT_TRUE(CanStartAnimation("rect-zoomed"));
}

TEST_P(AnimationCompositorAnimationsTest,
       ZoomedSVGTransformAnimationKeyframesAndOrigin) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes move {
        0% { transform: translate(10px, 20px); }
        50% { transform: translate(calc(10px + 50%), 20px) matrix(1, 0, 0, 1, 30, 40); }
        100% { transform: translate(50%, 50%) rotate(90deg); }
      }
      #rect {
        transform-box: fill-box;
        transform-origin: 50% 50%;
        animation: move 10s linear infinite;
      }
      #foreign {
        animation: move 10s linear infinite;
      }
    </style>
    <svg id="svg" style="zoom: 2" width="100" height="100">
      <rect id="rect" x="20" y="30" width="40" height="50" fill="green"/>
    </svg>
    <svg width="100" height="100">
      <foreignObject id="foreign" width="40" height="50">
        <div style="width: 40px; height: 50px"></div>
      </foreignObject>
    </svg>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  // Zoomed SVG child should run on the compositor with unzoomed SVG user-unit
  // origin and keyframes.
  Element* rect = GetElementById("rect");
  Animation* rect_animation =
      rect->GetElementAnimations()->Animations().begin()->key;
  EXPECT_TRUE(rect_animation->HasActiveAnimationsOnCompositor());

  const ObjectPaintProperties* rect_properties =
      rect->GetLayoutObject()->FirstFragment().PaintProperties();
  ASSERT_NE(nullptr, rect_properties);
  const auto* rect_transform = rect_properties->Transform();
  ASSERT_NE(nullptr, rect_transform);
  EXPECT_TRUE(rect_transform->HasActiveTransformAnimation());
  // fill-box is (20, 30, 40, 50) in SVG user units -> 50% 50% is (40, 55, 0).
  EXPECT_EQ(gfx::Point3F(40, 55, 0), rect_transform->Origin());

  const cc::KeyframeModel* keyframe_model =
      cc::KeyframeModel::ToCcKeyframeModel(
          rect_animation->GetCompositorAnimation()
              ->CcAnimation()
              ->keyframe_effect()
              ->GetKeyframeModel(cc::TargetProperty::TRANSFORM));
  ASSERT_NE(nullptr, keyframe_model);
  const gfx::TransformAnimationCurve* curve =
      gfx::TransformAnimationCurve::ToTransformAnimationCurve(
          keyframe_model->curve());
  ASSERT_NE(nullptr, curve);

  // Keyframe 0: translate(10px, 20px) unzoomed to (10, 20) in SVG user units.
  gfx::Transform t0 =
      curve
          ->GetTransformedValue(base::Seconds(0),
                                gfx::TimingFunction::LimitDirection::RIGHT)
          .Apply();
  EXPECT_EQ(gfx::Vector2dF(10, 20), t0.To2dTranslation());

  // Keyframe 50%: translate(calc(10px + 50%), 20px) matrix(1, 0, 0, 1, 30, 40)
  // -> (10 + 20, 20) + (30, 40) = (60, 60) in SVG user units.
  gfx::Transform t50 =
      curve
          ->GetTransformedValue(base::Seconds(5),
                                gfx::TimingFunction::LimitDirection::RIGHT)
          .Apply();
  EXPECT_EQ(gfx::Vector2dF(60, 60), t50.To2dTranslation());

  // Keyframe 100%: translate(50%, 50%) rotate(90deg) -> translate(20, 25) *
  // R(90).
  gfx::Transform t1 =
      curve
          ->GetTransformedValue(base::Seconds(10),
                                gfx::TimingFunction::LimitDirection::RIGHT)
          .Apply();
  gfx::Transform expected_t1;
  expected_t1.Translate(20, 25);
  expected_t1.Rotate(90);
  EXPECT_NEAR(expected_t1.rc(0, 0), t1.rc(0, 0), 1e-4f);
  EXPECT_NEAR(expected_t1.rc(0, 1), t1.rc(0, 1), 1e-4f);
  EXPECT_NEAR(expected_t1.rc(1, 0), t1.rc(1, 0), 1e-4f);
  EXPECT_NEAR(expected_t1.rc(1, 1), t1.rc(1, 1), 1e-4f);
  EXPECT_NEAR(expected_t1.rc(0, 3), t1.rc(0, 3), 1e-4f);
  EXPECT_NEAR(expected_t1.rc(1, 3), t1.rc(1, 3), 1e-4f);

  // <foreignObject> starts composited at zoom: 1, but cancels when zoomed.
  Element* foreign = GetElementById("foreign");
  Animation* foreign_animation =
      foreign->GetElementAnimations()->Animations().begin()->key;
  EXPECT_TRUE(foreign_animation->HasActiveAnimationsOnCompositor());

  foreign->setAttribute(html_names::kStyleAttr, AtomicString("zoom: 2"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(foreign_animation->HasActiveAnimationsOnCompositor());
}

TEST_P(AnimationCompositorAnimationsTest,
       TranslateTransitionUpdatesCompositorKeyframesOnZoomChange) {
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
      #simultaneous {
        width: 100px;
        height: 100px;
        translate: 50px 0px;
        transition: translate 10s linear;
      }
      #simultaneous.moved-and-zoomed {
        translate: 100px 0px;
        zoom: 2;
      }
    </style>
    <div id="target"></div>
    <div id="simultaneous"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  auto get_translate_curve = [](Animation* animation) {
    const cc::KeyframeModel* keyframe_model =
        cc::KeyframeModel::ToCcKeyframeModel(
            animation->GetCompositorAnimation()
                ->CcAnimation()
                ->keyframe_effect()
                ->GetKeyframeModel(cc::TargetProperty::TRANSLATE));
    return keyframe_model
               ? gfx::TransformAnimationCurve::ToTransformAnimationCurve(
                     keyframe_model->curve())
               : nullptr;
  };

  Element* target = GetElementById("target");
  target->setAttribute(html_names::kClassAttr, AtomicString("moved"));
  UpdateAllLifecyclePhasesForTest();

  ASSERT_TRUE(target->GetElementAnimations());
  ASSERT_EQ(1u, target->GetElementAnimations()->Animations().size());
  Animation* animation =
      target->GetElementAnimations()->Animations().begin()->key;
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());

  const gfx::TransformAnimationCurve* curve = get_translate_curve(animation);
  ASSERT_NE(nullptr, curve);
  EXPECT_EQ(
      gfx::Vector2dF(10, 0),
      curve
          ->GetTransformedValue(base::Seconds(0),
                                gfx::TimingFunction::LimitDirection::RIGHT)
          .Apply()
          .To2dTranslation());
  EXPECT_EQ(
      gfx::Vector2dF(100, 0),
      curve
          ->GetTransformedValue(base::Seconds(10),
                                gfx::TimingFunction::LimitDirection::RIGHT)
          .Apply()
          .To2dTranslation());

  // Changing zoom mid-transition must re-snapshot TransitionKeyframe
  // compositor values and update the compositor curve to match main-thread
  // zoomed translate geometry.
  target->setAttribute(html_names::kClassAttr, AtomicString("moved zoomed"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());

  curve = get_translate_curve(animation);
  ASSERT_NE(nullptr, curve);
  EXPECT_EQ(
      gfx::Vector2dF(20, 0),
      curve
          ->GetTransformedValue(base::Seconds(0),
                                gfx::TimingFunction::LimitDirection::RIGHT)
          .Apply()
          .To2dTranslation());
  EXPECT_EQ(
      gfx::Vector2dF(200, 0),
      curve
          ->GetTransformedValue(base::Seconds(10),
                                gfx::TimingFunction::LimitDirection::RIGHT)
          .Apply()
          .To2dTranslation());

  // Starting a translate transition in the same style update as a zoom change
  // must snapshot both start and end keyframes at the new zoom.
  Element* simultaneous = GetElementById("simultaneous");
  simultaneous->setAttribute(html_names::kClassAttr,
                             AtomicString("moved-and-zoomed"));
  UpdateAllLifecyclePhasesForTest();

  ASSERT_TRUE(simultaneous->GetElementAnimations());
  ASSERT_EQ(1u, simultaneous->GetElementAnimations()->Animations().size());
  Animation* simultaneous_animation =
      simultaneous->GetElementAnimations()->Animations().begin()->key;
  EXPECT_TRUE(simultaneous_animation->HasActiveAnimationsOnCompositor());

  curve = get_translate_curve(simultaneous_animation);
  ASSERT_NE(nullptr, curve);
  EXPECT_EQ(
      gfx::Vector2dF(100, 0),
      curve
          ->GetTransformedValue(base::Seconds(0),
                                gfx::TimingFunction::LimitDirection::RIGHT)
          .Apply()
          .To2dTranslation());
  EXPECT_EQ(
      gfx::Vector2dF(200, 0),
      curve
          ->GetTransformedValue(base::Seconds(10),
                                gfx::TimingFunction::LimitDirection::RIGHT)
          .Apply()
          .To2dTranslation());
}

TEST_P(AnimationCompositorAnimationsTest,
       ZoomedSVGTransformTransitionUpdatesAndCancelsOnZoomChange) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #rect, #foreign {
        transform: translateX(0px);
        transition: transform 10s linear;
      }
      #rect.moved, #foreign.moved {
        transform: translateX(100px);
      }
      #rect.zoomed, #foreign.zoomed {
        zoom: 2;
      }
    </style>
    <svg width="200" height="200">
      <rect id="rect" x="0" y="0" width="40" height="50" fill="green"/>
      <foreignObject id="foreign" width="40" height="50">
        <div style="width: 40px; height: 50px"></div>
      </foreignObject>
    </svg>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* rect = GetElementById("rect");
  Element* foreign = GetElementById("foreign");
  rect->setAttribute(html_names::kClassAttr, AtomicString("moved"));
  foreign->setAttribute(html_names::kClassAttr, AtomicString("moved"));
  UpdateAllLifecyclePhasesForTest();

  ASSERT_TRUE(rect->GetElementAnimations());
  ASSERT_EQ(1u, rect->GetElementAnimations()->Animations().size());
  Animation* rect_animation =
      rect->GetElementAnimations()->Animations().begin()->key;
  EXPECT_TRUE(rect_animation->HasActiveAnimationsOnCompositor());

  ASSERT_TRUE(foreign->GetElementAnimations());
  ASSERT_EQ(1u, foreign->GetElementAnimations()->Animations().size());
  Animation* foreign_animation =
      foreign->GetElementAnimations()->Animations().begin()->key;
  EXPECT_TRUE(foreign_animation->HasActiveAnimationsOnCompositor());

  auto get_rect_end_translation = [&]() {
    const cc::KeyframeModel* keyframe_model =
        cc::KeyframeModel::ToCcKeyframeModel(
            rect_animation->GetCompositorAnimation()
                ->CcAnimation()
                ->keyframe_effect()
                ->GetKeyframeModel(cc::TargetProperty::TRANSFORM));
    EXPECT_NE(nullptr, keyframe_model);
    const gfx::TransformAnimationCurve* curve =
        gfx::TransformAnimationCurve::ToTransformAnimationCurve(
            keyframe_model->curve());
    EXPECT_NE(nullptr, curve);
    return curve
        ->GetTransformedValue(base::Seconds(10),
                              gfx::TimingFunction::LimitDirection::RIGHT)
        .Apply()
        .To2dTranslation();
  };

  EXPECT_EQ(gfx::Vector2dF(100, 0), get_rect_end_translation());

  // Changing zoom mid-transition must rescale the SVG <rect> compositor curve
  // into SVG user units and cancel the composited <foreignObject> transition.
  rect->setAttribute(html_names::kClassAttr, AtomicString("moved zoomed"));
  foreign->setAttribute(html_names::kClassAttr, AtomicString("moved zoomed"));
  UpdateAllLifecyclePhasesForTest();

  EXPECT_TRUE(rect_animation->HasActiveAnimationsOnCompositor());
  EXPECT_EQ(gfx::Vector2dF(50, 0), get_rect_end_translation());
  EXPECT_FALSE(foreign_animation->HasActiveAnimationsOnCompositor());
}

TEST_P(AnimationCompositorAnimationsTest,
       CancelIncompatibleSVGTransformCompositorAnimation) {
  SetBodyInnerHTML(R"HTML(
    <style>
      .animate {
        width: 100px;
        height: 100px;
        animation: move 100s linear infinite;
      }
      @keyframes move {
        0% { transform: translateX(0px); }
        100% { transform: translateX(10px); }
      }
    </style>
    <svg width="200" height="200">
      <defs>
        <rect id="rect-useref" width="100" height="100" fill="green"/>
      </defs>
      <use id="use" href="#rect-useref" x="0" y="0" class="animate"/>
    </svg>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* use = GetElementById("use");
  Animation* use_animation =
      use->GetElementAnimations()->Animations().begin()->key;
  EXPECT_TRUE(use_animation->HasActiveAnimationsOnCompositor());

  const ObjectPaintProperties* use_properties =
      use->GetLayoutObject()->FirstFragment().PaintProperties();
  ASSERT_NE(nullptr, use_properties);
  const auto* use_transform = use_properties->Transform();
  ASSERT_NE(nullptr, use_transform);
  auto* property_trees =
      GetDocument().View()->RootCcLayer()->layer_tree_host()->property_trees();
  const auto* cc_transform =
      property_trees->transform_tree().FindNodeFromElementId(
          use_transform->GetCompositorElementId());
  ASSERT_NE(nullptr, cc_transform);
  EXPECT_TRUE(use_transform->HasActiveTransformAnimation());
  EXPECT_EQ(gfx::Vector2dF(0, 0), cc_transform->local.To2dTranslation());

  // Setting a non-zero x offset on <use> introduces an additional transform
  // that cannot be represented alongside a composited transform animation on a
  // single TransformPaintPropertyNode.
  use->setAttribute(svg_names::kXAttr, AtomicString("-500"));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(use_animation->HasActiveAnimationsOnCompositor());

  use_properties = use->GetLayoutObject()->FirstFragment().PaintProperties();
  ASSERT_NE(nullptr, use_properties);
  use_transform = use_properties->Transform();
  ASSERT_NE(nullptr, use_transform);
  EXPECT_FALSE(use_transform->HasActiveTransformAnimation());
  EXPECT_EQ(gfx::Vector2dF(-500, 0), use_transform->Matrix().To2dTranslation());
  cc_transform = property_trees->transform_tree().FindNodeFromElementId(
      use_transform->GetCompositorElementId());
  EXPECT_EQ(nullptr, cc_transform);
}

TEST_P(AnimationCompositorAnimationsTest,
       IncompatibleSVGTransformWithOpacityCompositorAnimation) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes move-and-fade {
        0% { transform: translateX(0px); opacity: 1; }
        100% { transform: translateX(10px); opacity: 0.5; }
      }
      .animate {
        width: 100px;
        height: 100px;
        animation: move-and-fade 100s linear infinite;
      }
    </style>
    <svg width="200" height="200">
      <rect id="rect" fill="green" vector-effect="non-scaling-stroke"
            class="animate"/>
    </svg>
  )HTML");

  UpdateAllLifecyclePhasesForTest();
  Element* rect = GetElementById("rect");
  Animation* rect_animation =
      rect->GetElementAnimations()->Animations().begin()->key;
  EXPECT_FALSE(rect_animation->HasActiveAnimationsOnCompositor());
}

TEST_P(AnimationCompositorAnimationsTest,
       SVGUseInstancesIndependentlyAnimate) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes wave {
        0% { transform: rotate(-5deg); }
        100% { transform: rotate(5deg); }
      }
      .animate {
        transform-origin: 50px 50px;
        animation: wave 1s infinite;
      }
    </style>
    <svg>
      <g id="reference" class="animate">
        <rect width="100" height="100"/>
      </g>
      <use id="use-1" href="#reference"/>
      <use id="use-2" href="#reference" x="120"/>
    </svg>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  const SVGElement* reference = To<SVGElement>(GetElementById("reference"));
  const SVGUseElement* use_1 = To<SVGUseElement>(GetElementById("use-1"));
  const SVGUseElement* use_2 = To<SVGUseElement>(GetElementById("use-2"));
  const SVGElement* instance_1 = use_1->InstanceRoot();
  const SVGElement* instance_2 = use_2->InstanceRoot();

  Animation* reference_animation =
      reference->GetElementAnimations()->Animations().begin()->key;
  Animation* instance_1_animation =
      instance_1->GetElementAnimations()->Animations().begin()->key;
  Animation* instance_2_animation =
      instance_2->GetElementAnimations()->Animations().begin()->key;

  // The animations all run on compositor
  EXPECT_EQ(CompositorAnimations::kNoFailure,
            reference_animation->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric));
  EXPECT_EQ(CompositorAnimations::kNoFailure,
            instance_1_animation->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric));
  EXPECT_EQ(CompositorAnimations::kNoFailure,
            instance_2_animation->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric));

  // The animations are all different
  EXPECT_NE(reference_animation, instance_1_animation);
  EXPECT_NE(reference_animation, instance_2_animation);
  EXPECT_NE(instance_1_animation, instance_2_animation);
}

TEST_P(AnimationCompositorAnimationsTest, UnsupportedSVGCSSProperty) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes mixed {
        0% { transform: rotate(-5deg); stroke-dashoffset: 0; }
        100% { transform: rotate(5deg); stroke-dashoffset: 180; }
      }
    </style>
    <svg>
      <rect id="rect"
            style="width: 100px; height: 100px; animation: mixed 1s infinite"/>
    </svg>
  )HTML");

  Element* element = GetElementById("rect");
  Animation& animation =
      *element->GetElementAnimations()->Animations().begin()->key;
  EXPECT_EQ(CompositorAnimations::kUnsupportedCSSProperty,
            animation.CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric));
}

TEST_P(AnimationCompositorAnimationsTest, UnsupportedSVGResource) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes slide {
        0% { transform: translateX(-100%); }
        100% { transform: translateX(-10%); }
      }
      svg * {
        animation: slide 4s linear infinite;
      }
    </style>
    <svg id="root">
      <linearGradient>
        <stop/>
      </linearGradient>
      <pattern>
        <rect width="100" height="100"/>
      </pattern>
    </svg>
  )HTML");

  for (Element& child :
       ElementTraversal::DescendantsOf(*GetElementById("root"))) {
    Animation& animation =
        *child.GetElementAnimations()->Animations().begin()->key;
    EXPECT_TRUE(animation.CheckCanStartAnimationOnCompositor(
                    GetDocument().View()->GetPaintArtifactCompositor(),
                    StartOnCompositorReason::kGeneric) &
                CompositorAnimations::kTargetHasInvalidCompositingState)
        << child.localName();
  }
}

TEST_P(AnimationCompositorAnimationsTest,
       TotalAnimationCountAcrossAllDocuments) {
  LoadTestData("animation-in-main-frame.html");

  cc::AnimationHost* host =
      GetFrame()->GetDocument()->View()->GetCompositorAnimationHost();

  // We are checking that the animation count for all documents is 1 for every
  // frame.
  for (int i = 0; i < 9; i++) {
    BeginFrame();
    EXPECT_EQ(1U, host->MainThreadAnimationsCount());
  }
}

TEST_P(AnimationCompositorAnimationsTest,
       MainAnimationCountExcludesInactiveAnimations) {
  LoadTestData("inactive-animations.html");

  cc::AnimationHost* host =
      GetFrame()->GetDocument()->View()->GetCompositorAnimationHost();

  // Verify that the paused animation does not count as a running main thread
  // animation.
  EXPECT_EQ(0U, host->MainThreadAnimationsCount());
}

TEST_P(AnimationCompositorAnimationsTest, TrackRafAnimationAcrossAllDocuments) {
  LoadTestData("raf-countdown-in-main-frame.html");

  cc::AnimationHost* host =
      GetFrame()->GetDocument()->View()->GetCompositorAnimationHost();

  // The test file registers two rAF 'animations'; one which ends after 5
  // iterations and the other that ends after 10.
  for (int i = 0; i < 9; i++) {
    BeginFrame();
    EXPECT_TRUE(host->CurrentFrameHadRAF());
    EXPECT_TRUE(host->NextFrameHasPendingRAF());
  }

  // On the 10th iteration, there should be a current rAF, but no more pending
  // rAFs.
  BeginFrame();
  EXPECT_TRUE(host->CurrentFrameHadRAF());
  EXPECT_FALSE(host->NextFrameHasPendingRAF());

  // On the 11th iteration, there should be no more rAFs firing.
  BeginFrame();
  EXPECT_FALSE(host->CurrentFrameHadRAF());
  EXPECT_FALSE(host->NextFrameHasPendingRAF());
}

TEST_P(AnimationCompositorAnimationsTest, Fragmented) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes move {
        0% { transform: translateX(10px); }
        100% { transform: translateX(20px); }
      }
      #target {
        width: 10px;
        height: 150px;
        background: green;
      }
    </style>
    <div style="columns: 2; height: 100px">
      <div id="target" style="animation: move 1s infinite">
      </div>
    </div>
  )HTML");

  Element* target = GetElementById("target");
  Animation& animation =
      *target->GetElementAnimations()->Animations().begin()->key;
  EXPECT_TRUE(target->GetLayoutObject()->IsFragmented());
  EXPECT_EQ(CompositorAnimations::kTargetHasInvalidCompositingState,
            animation.CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric));
}

TEST_P(AnimationCompositorAnimationsTest,
       CancelIncompatibleTransformCompositorAnimation) {
  // The first animation for transform is ok to run on the compositor.
  StringKeyframeEffectModel* effect1 = CreateKeyframeEffectModel(
      CreateReplaceOpKeyframe(CSSPropertyID::kTransform, "none", 0.0),
      CreateReplaceOpKeyframe(CSSPropertyID::kTransform, "scale(2)", 1.0));
  auto* keyframe_effect1 =
      MakeGarbageCollected<KeyframeEffect>(element_.Get(), effect1, timing_);
  Animation* animation1 = timeline_->Play(keyframe_effect1);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(CheckCanStartEffectOnCompositor(timing_, *element_.Get(),
                                            animation1, *effect1),
            CompositorAnimations::kNoFailure);
  EXPECT_TRUE(animation1->HasActiveAnimationsOnCompositor());

  // The animation for rotation is ok to run on the compositor as it is a
  // different transformation property.
  StringKeyframeEffectModel* effect2 = CreateKeyframeEffectModel(
      CreateReplaceOpKeyframe(CSSPropertyID::kRotate, "0deg", 0.0),
      CreateReplaceOpKeyframe(CSSPropertyID::kRotate, "90deg", 1.0));
  KeyframeEffect* keyframe_effect2 =
      MakeGarbageCollected<KeyframeEffect>(element_.Get(), effect2, timing_);
  Animation* animation2 = timeline_->Play(keyframe_effect2);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(CheckCanStartEffectOnCompositor(timing_, *element_.Get(),
                                            animation2, *effect2),
            CompositorAnimations::kNoFailure);
  EXPECT_TRUE(animation1->HasActiveAnimationsOnCompositor());
  EXPECT_TRUE(animation2->HasActiveAnimationsOnCompositor());

  // The second animation for transform is not ok to run on the compositor.
  StringKeyframeEffectModel* effect3 = CreateKeyframeEffectModel(
      CreateReplaceOpKeyframe(CSSPropertyID::kTransform, "none", 0.0),
      CreateReplaceOpKeyframe(CSSPropertyID::kTransform, "translateX(10px)",
                              1.0));
  KeyframeEffect* keyframe_effect3 =
      MakeGarbageCollected<KeyframeEffect>(element_.Get(), effect3, timing_);
  Animation* animation3 = timeline_->Play(keyframe_effect3);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(CheckCanStartEffectOnCompositor(timing_, *element_.Get(),
                                            animation3, *effect3),
            CompositorAnimations::kTargetHasIncompatibleAnimations);
  EXPECT_FALSE(animation1->HasActiveAnimationsOnCompositor());
  EXPECT_TRUE(animation2->HasActiveAnimationsOnCompositor());
  EXPECT_FALSE(animation3->HasActiveAnimationsOnCompositor());
}

TEST_P(AnimationCompositorAnimationsTest,
       LongActiveDurationWithNegativePlaybackRate) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes move {
        0% { transform: translateX(10px); }
        100% { transform: translateX(20px); }
      }
      #target {
        width: 10px;
        height: 150px;
        background: green;
        animation: move 1s 2000000000;
      }
    </style>
    <div id="target"></div>
  )HTML");
  Element* target = GetElementById("target");
  Animation* animation =
      target->GetElementAnimations()->Animations().begin()->key;
  EXPECT_EQ(CompositorAnimations::kNoFailure,
            animation->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric));
  // Setting a small negative playback rate scales the active duration beyond
  // the 52-bit double-mantissa microsecond limit (~4.50e9 s). Since the
  // playback rate is negative we also need to jump to the end and play
  // backwards, so this must not be composited.
  animation->setPlaybackRate(-0.01);
  CompositorAnimations::FailureReasons reasons =
      animation->CheckCanStartAnimationOnCompositor(
          GetDocument().View()->GetPaintArtifactCompositor(),
          StartOnCompositorReason::kGeneric);
  EXPECT_TRUE(CompositorAnimations::kInvalidAnimationOrEffect & reasons);
  EXPECT_TRUE(CompositorAnimations::kEffectHasUnsupportedTimingParameters &
              reasons);
}

class ScopedBackgroundColorPaintImageGenerator {
 public:
  explicit ScopedBackgroundColorPaintImageGenerator(LocalFrame* frame)
      : paint_image_generator_(
            MakeGarbageCollected<FakeBackgroundColorPaintImageGenerator>()),
        frame_(frame) {
    frame_->SetBackgroundColorPaintImageGeneratorForTesting(
        paint_image_generator_);
  }

  ~ScopedBackgroundColorPaintImageGenerator() {
    frame_->SetBackgroundColorPaintImageGeneratorForTesting(nullptr);
  }

 private:
  class FakeBackgroundColorPaintImageGenerator
      : public BackgroundColorPaintImageGenerator {
    scoped_refptr<Image> Paint(const gfx::SizeF& container_size,
                               const Node* node) override {
      LayoutObject* layout_object = node->GetLayoutObject();
      layout_object->GetMutableForPainting().FirstFragment().EnsureId();
      return BitmapImage::CreateForTesting();
    }

    Animation* GetAnimationIfCompositable(const Element* element) override {
      // Note that the complete test for determining eligibility to run on the
      // compositor is in modules code. It is a layering violation to include
      // here. Instead, we assume that no paint definition specific constraints
      // are violated. These additional constraints should be tested in
      // *_paint_definitiion_test.cc.
      return GetAnimation(element,
                          PropertyHandle(GetCSSPropertyBackgroundColor()));
    }

    void Shutdown() override {}
  };

  Persistent<FakeBackgroundColorPaintImageGenerator> paint_image_generator_;
  Persistent<LocalFrame> frame_;
};

class ScopedClipPathPaintImageGenerator {
 public:
  explicit ScopedClipPathPaintImageGenerator(LocalFrame* frame)
      : paint_image_generator_(
            MakeGarbageCollected<FakeClipPathPaintImageGenerator>()),
        frame_(frame) {
    frame_->SetClipPathPaintImageGeneratorForTesting(paint_image_generator_);
  }

  ~ScopedClipPathPaintImageGenerator() {
    frame_->SetClipPathPaintImageGeneratorForTesting(nullptr);
  }

 private:
  class FakeClipPathPaintImageGenerator : public ClipPathPaintImageGenerator {
    scoped_refptr<Image> Paint(float zoom,
                               const gfx::RectF& reference_box,
                               const gfx::RectF& clip_area_rect,
                               const Node& node) override {
      LayoutObject* layout_object = node.GetLayoutObject();
      layout_object->GetMutableForPainting().FirstFragment().EnsureId();
      return BitmapImage::CreateForTesting();
    }

    Animation* GetAnimationIfCompositable(const Element* element) override {
      // Note that the complete test for determining eligibility to run on the
      // compositor is in modules code. It is a layering violation to include
      // here. Instead, we assume that no paint definition specific constraints
      // are violated. These additional constraints should be tested in
      // *_paint_definitiion_test.cc.
      return GetAnimation(element, PropertyHandle(GetCSSPropertyClipPath()));
    }

    std::optional<gfx::RectF> GetAnimationBoundingRect(
        const LayoutObject& obj) override {
      return gfx::RectF(InfiniteIntRect());
    }

    void Shutdown() override {}
  };

  Persistent<FakeClipPathPaintImageGenerator> paint_image_generator_;
  Persistent<LocalFrame> frame_;
};

TEST_P(AnimationCompositorAnimationsTest, NativePaintWorkletProperties) {
  std::unique_ptr<ScopedCompositeClipPathAnimationForTest>
      scoped_composite_clip_path_animation =
          std::make_unique<ScopedCompositeClipPathAnimationForTest>(true);

  // Normally, we don't get image generators set up in a testing environment.
  // Construct fake ones to allow us to test that we are making the correct
  // compositing decision.
  ScopedBackgroundColorPaintImageGenerator background_image_generator(
      GetDocument().GetFrame());
  ScopedClipPathPaintImageGenerator clip_path_image_generator(
      GetDocument().GetFrame());

  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes anim1 {
        0% {
          background-color: red;
          clip-path: circle(50% at 50% 50%);
        }
        100% {
          background-color: green;
          clip-path: circle(30% at 30% 30%);
        }
      }
      @keyframes anim2 {
        0% {
          background-color: red;
        }
        100% {
          background-color: green;
        }
      }
      @keyframes anim3 {
        0% {
          clip-path: circle(50% at 50% 50%);
        }
        100% {
          clip-path: circle(30% at 30% 30%);
        }
      }

      #target1, #target2, #target3, #target4 {
        width: 20vw;
        height: 20vw;
        display: inline-block;
      }
      #target1 {
        animation: anim1 1s linear;
      }
      #target2 {
        animation: anim2 1s linear;
      }
      #target3 {
        animation: anim3 1s linear;
      }
      #target4 {
        animation: anim2 1s linear, anim3 1s linear;
      }
    }
    </style>
    <div id="target1"></div>
    <div id="target2"></div>
    <div id="target3"></div>
    <div id="target4"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target1");
  Animation* animation =
      target->GetElementAnimations()->Animations().begin()->key;
  EXPECT_EQ(
      Animation::DeferredCompositingProperty::kBackgroundColorPaintWorklet |
          Animation::DeferredCompositingProperty::kClipPathPaintWorklet,
      animation->GetDeferredCompositingReasons());
  // Support multiple NPW-based properties on the same animation.
  EXPECT_EQ(CompositorAnimations::kNoFailure,
            animation->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric));
  EXPECT_EQ(ElementAnimations::CompositedPaintStatus::kComposited,
            target->GetElementAnimations()->CompositedBackgroundColorStatus());
  EXPECT_EQ(ElementAnimations::CompositedPaintStatus::kComposited,
            target->GetElementAnimations()->CompositedClipPathStatus());

  target = GetElementById("target2");
  animation = target->GetElementAnimations()->Animations().begin()->key;
  EXPECT_EQ(
      Animation::DeferredCompositingProperty::kBackgroundColorPaintWorklet,
      animation->GetDeferredCompositingReasons());
  EXPECT_EQ(CompositorAnimations::kNoFailure,
            animation->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric));
  EXPECT_EQ(ElementAnimations::CompositedPaintStatus::kComposited,
            target->GetElementAnimations()->CompositedBackgroundColorStatus());
  EXPECT_EQ(ElementAnimations::CompositedPaintStatus::kNoAnimation,
            target->GetElementAnimations()->CompositedClipPathStatus());

  target = GetElementById("target3");
  animation = target->GetElementAnimations()->Animations().begin()->key;
  EXPECT_EQ(Animation::DeferredCompositingProperty::kClipPathPaintWorklet,
            animation->GetDeferredCompositingReasons());
  EXPECT_EQ(CompositorAnimations::kNoFailure,
            animation->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric));
  EXPECT_EQ(ElementAnimations::CompositedPaintStatus::kNoAnimation,
            target->GetElementAnimations()->CompositedBackgroundColorStatus());
  EXPECT_EQ(ElementAnimations::CompositedPaintStatus::kComposited,
            target->GetElementAnimations()->CompositedClipPathStatus());

  target = GetElementById("target4");

  EXPECT_EQ(2U, target->GetElementAnimations()->Animations().size());
  auto it = target->GetElementAnimations()->Animations().begin();
  EXPECT_EQ(CompositorAnimations::kNoFailure,
            it->key->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric));
  EXPECT_TRUE(it->key->HasActiveAnimationsOnCompositor());
  // Intentionally flattening the traversal of the animations so that in the
  // event of a failure, we know which animation was problematic.
  it++;
  EXPECT_EQ(CompositorAnimations::kNoFailure,
            it->key->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric));

  EXPECT_EQ(ElementAnimations::CompositedPaintStatus::kComposited,
            target->GetElementAnimations()->CompositedBackgroundColorStatus());
  EXPECT_EQ(ElementAnimations::CompositedPaintStatus::kComposited,
            target->GetElementAnimations()->CompositedClipPathStatus());
}

TEST_P(AnimationCompositorAnimationsTest, NativePaintWorkletForcedColorsMode) {
  // Setting forced color mode suppresses background-color as a valid native
  // paint worklet property.
  ColorSchemeHelper color_scheme_helper(GetDocument());
  color_scheme_helper.SetInForcedColors(GetDocument(),
                                        /*in_forced_colors=*/true);


  // Normally, we don't get image generators set up in a testing environment.
  // Construct fake ones to allow us to test that we are making the correct
  // compositing decision.
  ScopedBackgroundColorPaintImageGenerator background_image_generator(
      GetDocument().GetFrame());

  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes anim {
        0% {
          background-color: red;
        }
        100% {
          background-color: green;
        }
      }

      #target {
        width: 20vw;
        height: 20vw;
        display: inline-block;
        animation: anim 1s linear;
      }
    }
    </style>
    <div id="target"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* target = GetElementById("target");
  Animation* animation =
      target->GetElementAnimations()->Animations().begin()->key;
  EXPECT_EQ(Animation::DeferredCompositingProperty::kNoPaintWorklet,
            animation->GetDeferredCompositingReasons());
  EXPECT_EQ(CompositorAnimations::kUnsupportedCSSProperty,
            animation->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric));
  EXPECT_EQ(ElementAnimations::CompositedPaintStatus::kNoAnimation,
            target->GetElementAnimations()->CompositedBackgroundColorStatus());
}

TEST_P(AnimationCompositorAnimationsTest, BackgroundShorthand) {

  // Normally, we don't get image generators set up in a testing environment.
  // Construct a fake one to allow us to test that we are making the correct
  // compositing decision.
  ScopedBackgroundColorPaintImageGenerator image_generator(
      GetDocument().GetFrame());

  ClearUseCounters();
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes colorize {
        0% { background: red; }
        100% { background: green; }
      }
      #target {
        width: 100px;
        height: 100px;
        animation: colorize 1s linear;
      }
    </style>
    <div id="target"></div>
  )HTML");

  Element* target = GetElementById("target");
  Animation* animation =
      target->GetElementAnimations()->Animations().begin()->key;

  EXPECT_EQ(CompositorAnimations::kNoFailure,
            animation->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric));

  EXPECT_TRUE(IsUseCounted(WebFeature::kStaticPropertyInAnimation));
}

TEST_P(AnimationCompositorAnimationsTest, ClipPathWithViewTimeline) {
  std::unique_ptr<ScopedCompositeClipPathAnimationForTest>
      scoped_composite_clip_path_animation =
          std::make_unique<ScopedCompositeClipPathAnimationForTest>(true);

  // Normally, we don't get image generators set up in a testing environment.
  // Construct a fake one to allow us to test that we are making the correct
  // compositing decision.
  ScopedClipPathPaintImageGenerator image_generator(GetDocument().GetFrame());

  SetBodyInnerHTML(R"HTML(
    <style>
      .spacer {
        height: 200vh;
      }
      .spacer.thin {
        height: 16vh;
      }
      @keyframes clip {
        0% { clip-path: circle(70% at 50% 50%); }
        50% { clip-path: circle(30% at 50% 50%); }
        100% { clip-path: circle(70% at 50% 50%); }
      }
      #target {
        height: 100px;
        width: 100px;
        background-color: blue;
        animation: clip auto linear;
        animation-timeline: --t1;
        view-timeline: --t1;
        animation-range-start: contain 15%;
        animation-range-end: contain 85%;
      }
    </style>
    <div id="adjustable-spacer" class="spacer"></div>
    <div id="target"></div>
    <div class="spacer"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  Element* element = GetElementById("target");
  EXPECT_TRUE(element->GetElementAnimations());
  EXPECT_EQ(element->GetElementAnimations()->Animations().size(), 1u);
  // TODO(crbug.com/403708813): Native paint worklets do not presently support
  // non-monotonic timelines. Once fixed, we may get fresh compositing decisions
  // when entering and leaving the active phase. For now, the compositing
  // decision remains kNotComposited.
  EXPECT_EQ(element->GetElementAnimations()->CompositedClipPathStatus(),
            ElementAnimations::CompositedPaintStatus::kNotComposited);
  Animation* animation =
      element->GetElementAnimations()->Animations().begin()->key;
  EXPECT_FALSE(animation->HasActiveAnimationsOnCompositor());
  EXPECT_EQ(CompositorAnimations::kUnsupportedCSSProperty,
            animation->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric) &
                CompositorAnimations::kUnsupportedCSSProperty);

  GetElementById("adjustable-spacer")
      ->classList()
      .add({"thin"}, ASSERT_NO_EXCEPTION);

  GetDocument().View()->UpdateLifecycleToLayoutClean(
      DocumentUpdateReason::kTest);
  // Run post-layout snapshot steps (normally invoked between layout and
  // pre-paint) so the view-timeline updates and invalidates the clip-path
  // compositing status before pre-paint runs.
  EXPECT_FALSE(GetDocument().GetFrame()->UpdatePostLayoutSnapshotClients());
  GetDocument().View()->UpdateLifecycleToLayoutClean(
      DocumentUpdateReason::kTest);

  EXPECT_EQ(element->GetElementAnimations()->CompositedClipPathStatus(),
            ElementAnimations::CompositedPaintStatus::kNeedsRepaint);

  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(element->GetElementAnimations()->CompositedClipPathStatus(),
            ElementAnimations::CompositedPaintStatus::kNotComposited);
  EXPECT_FALSE(animation->HasActiveAnimationsOnCompositor());

  GetElementById("adjustable-spacer")
      ->classList()
      .remove({"thin"}, ASSERT_NO_EXCEPTION);

  GetDocument().View()->UpdateLifecycleToLayoutClean(
      DocumentUpdateReason::kTest);
  EXPECT_FALSE(GetDocument().GetFrame()->UpdatePostLayoutSnapshotClients());
  GetDocument().View()->UpdateLifecycleToLayoutClean(
      DocumentUpdateReason::kTest);

  EXPECT_EQ(element->GetElementAnimations()->CompositedClipPathStatus(),
            ElementAnimations::CompositedPaintStatus::kNeedsRepaint);

  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(element->GetElementAnimations()->CompositedClipPathStatus(),
            ElementAnimations::CompositedPaintStatus::kNotComposited);
  EXPECT_FALSE(animation->HasActiveAnimationsOnCompositor());
}

TEST_P(AnimationCompositorAnimationsTest,
       CompositedPaintStatusWithTargetChange) {
  std::unique_ptr<ScopedCompositeClipPathAnimationForTest>
      scoped_composite_clip_path_animation =
          std::make_unique<ScopedCompositeClipPathAnimationForTest>(true);
  ScopedClipPathPaintImageGenerator clip_image_generator(
      GetDocument().GetFrame());
  ScopedBackgroundColorPaintImageGenerator background_image_generator(
      GetDocument().GetFrame());

  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes colorize {
        0% { background-color: red; }
        100% { background-color: green; }
      }
      @keyframes fade-in {
        0% { opacity: 0; }
        100% { opacity: 1; }
      }
      @keyframes clip {
        0% { clip-path: circle(50% at 50% 50%); }
        100% { clip-path: circle(30% at 30% 30%); }
      }
      #target {
        width: 100px;
        height: 100px;
        animation: colorize 1s linear;
      }
      #target2 {
        background-color: blue;
        width: 100px;
        height: 100px;
        animation: fade-in 1s linear;
      }
      #target3 {
        background-color: pink;
        width: 100px;
        height: 100px;
        animation: clip 1s linear;
      }
    </style>
    <div id="target"></div>
    <div id="target2"></div>
    <div id="target3"></div>
  )HTML");

  Element* target = GetElementById("target");
  Animation* animation =
      target->GetElementAnimations()->Animations().begin()->key;
  Element* target2 = GetElementById("target2");
  Animation* animation2 =
      target2->GetElementAnimations()->Animations().begin()->key;
  Element* target3 = GetElementById("target3");
  Animation* animation3 =
      target3->GetElementAnimations()->Animations().begin()->key;

  EXPECT_EQ(
      Animation::DeferredCompositingProperty::kBackgroundColorPaintWorklet,
      animation->GetDeferredCompositingReasons());
  EXPECT_EQ(Animation::DeferredCompositingProperty::kNoPaintWorklet,
            animation2->GetDeferredCompositingReasons());
  EXPECT_EQ(Animation::DeferredCompositingProperty::kClipPathPaintWorklet,
            animation3->GetDeferredCompositingReasons());

  EXPECT_EQ(CompositorAnimations::kNoFailure,
            animation->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric));
  EXPECT_EQ(ElementAnimations::CompositedPaintStatus::kComposited,
            target->GetElementAnimations()->CompositedBackgroundColorStatus());
  EXPECT_EQ(ElementAnimations::CompositedPaintStatus::kNoAnimation,
            target->GetElementAnimations()->CompositedClipPathStatus());
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());

  EXPECT_EQ(CompositorAnimations::kNoFailure,
            animation2->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric));
  EXPECT_EQ(ElementAnimations::CompositedPaintStatus::kNoAnimation,
            target2->GetElementAnimations()->CompositedBackgroundColorStatus());
  EXPECT_EQ(ElementAnimations::CompositedPaintStatus::kNoAnimation,
            target2->GetElementAnimations()->CompositedClipPathStatus());
  EXPECT_TRUE(animation2->HasActiveAnimationsOnCompositor());

  EXPECT_EQ(CompositorAnimations::kNoFailure,
            animation3->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric));
  EXPECT_EQ(ElementAnimations::CompositedPaintStatus::kNoAnimation,
            target3->GetElementAnimations()->CompositedBackgroundColorStatus());
  EXPECT_EQ(ElementAnimations::CompositedPaintStatus::kComposited,
            target3->GetElementAnimations()->CompositedClipPathStatus());
  EXPECT_TRUE(animation3->HasActiveAnimationsOnCompositor());

  animation->setEffect(animation2->effect());

  // The first animation is now a fade-in on target2
  // The second animation no longer has an effect.
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(ElementAnimations::CompositedPaintStatus::kNoAnimation,
            target->GetElementAnimations()->CompositedBackgroundColorStatus());
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());
  EXPECT_TRUE(To<KeyframeEffect>(animation->effect())
                  ->HasActiveAnimationsOnCompositor(
                      PropertyHandle(GetCSSPropertyOpacity())));
  EXPECT_EQ(nullptr, animation2->effect());
  EXPECT_FALSE(animation2->HasActiveAnimationsOnCompositor());

  animation3->setEffect(animation->effect());

  // The first animation no longer has an effect.
  // The third animation is now a fade-in on target2
  UpdateAllLifecyclePhasesForTest();

  EXPECT_EQ(nullptr, animation->effect());
  EXPECT_FALSE(animation->HasActiveAnimationsOnCompositor());
  EXPECT_EQ(ElementAnimations::CompositedPaintStatus::kNoAnimation,
            target3->GetElementAnimations()->CompositedClipPathStatus());
  EXPECT_TRUE(animation3->HasActiveAnimationsOnCompositor());
  EXPECT_TRUE(To<KeyframeEffect>(animation3->effect())
                  ->HasActiveAnimationsOnCompositor(
                      PropertyHandle(GetCSSPropertyOpacity())));
}

TEST_P(AnimationCompositorAnimationsTest,
       CompositedPaintStatusWithTargetChangeToNull) {
  std::unique_ptr<ScopedCompositeClipPathAnimationForTest>
      scoped_composite_clip_path_animation =
          std::make_unique<ScopedCompositeClipPathAnimationForTest>(true);
  ScopedClipPathPaintImageGenerator clip_image_generator(
      GetDocument().GetFrame());
  ScopedBackgroundColorPaintImageGenerator background_image_generator(
      GetDocument().GetFrame());

  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes anim {
        0% {
          background-color: red;
          clip-path: circle(50% at 50% 50%);
        }
        100% {
          background-color: green;
          clip-path: circle(30% at 30% 30%);
        }
      }
      @keyframes clip {
        0% { clip-path: circle(50% at 50% 50%); }
        100% { clip-path: circle(30% at 30% 30%); }
      }
      #target {
        width: 100px;
        height: 100px;
        animation: clip 1s linear, anim 1s linear;
      }
    </style>
    <div id="target"></div>
  )HTML");

  // The clip animation being lower in composite order can't be composited.
  // The multi-property animation also can't be composited due to the overlap
  // of affected properties.
  Element* target = GetElementById("target");
  EXPECT_EQ(2U, target->GetElementAnimations()->Animations().size());
  HeapVector<Member<Animation>> animations = target->getAnimations();
  EXPECT_EQ(CompositorAnimations::kTargetHasIncompatibleAnimations,
            animations[0]->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric));
  EXPECT_FALSE(animations[0]->HasActiveAnimationsOnCompositor());
  EXPECT_EQ(CompositorAnimations::kTargetHasIncompatibleAnimations,
            animations[1]->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric));
  EXPECT_FALSE(animations[1]->HasActiveAnimationsOnCompositor());

  EXPECT_EQ(ElementAnimations::CompositedPaintStatus::kNotComposited,
            target->GetElementAnimations()->CompositedBackgroundColorStatus());
  EXPECT_EQ(ElementAnimations::CompositedPaintStatus::kNotComposited,
            target->GetElementAnimations()->CompositedClipPathStatus());

  // Clear the effect of the multi-property animation. Now we only have a
  // single compositable animation on the target.
  Animation* multi_prop_animation =
      GetAnimation(target, PropertyHandle(GetCSSPropertyBackgroundColor()));
  ASSERT_TRUE(multi_prop_animation);
  AnimationEffect* effect = multi_prop_animation->effect();
  multi_prop_animation->setEffect(nullptr);

  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(1U, target->GetElementAnimations()->Animations().size());
  EXPECT_FALSE(multi_prop_animation->HasActiveAnimationsOnCompositor());
  Animation* clip_path_animation =
      GetAnimation(target, PropertyHandle(GetCSSPropertyClipPath()));
  ASSERT_TRUE(clip_path_animation);
  EXPECT_TRUE(clip_path_animation->HasActiveAnimationsOnCompositor());
  EXPECT_EQ(ElementAnimations::CompositedPaintStatus::kNoAnimation,
            target->GetElementAnimations()->CompositedBackgroundColorStatus());
  EXPECT_EQ(ElementAnimations::CompositedPaintStatus::kComposited,
            target->GetElementAnimations()->CompositedClipPathStatus());

  // restore the effect on the multi-property animations and clear on the
  // clip-path animation.
  multi_prop_animation->setEffect(effect);
  clip_path_animation->setEffect(nullptr);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(clip_path_animation->HasActiveAnimationsOnCompositor());
  EXPECT_TRUE(multi_prop_animation->HasActiveAnimationsOnCompositor());
  EXPECT_EQ(ElementAnimations::CompositedPaintStatus::kComposited,
            target->GetElementAnimations()->CompositedBackgroundColorStatus());
  EXPECT_EQ(ElementAnimations::CompositedPaintStatus::kComposited,
            target->GetElementAnimations()->CompositedClipPathStatus());
}

TEST_P(AnimationCompositorAnimationsTest, StaticNonCompositableProperty) {
  ClearUseCounters();
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes fade-in {
        0% { opacity: 0; left: 0px; }
        100% { opacity: 1; left: 0px; }
      }
      #target {
        width: 100px;
        height: 100px;
        animation: fade-in 1s linear;
      }
    </style>
    <div id="target"></div>
  )HTML");

  Element* target = GetElementById("target");
  Animation* animation =
      target->GetElementAnimations()->Animations().begin()->key;
  EXPECT_EQ(CompositorAnimations::kNoFailure,
            animation->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric));
  EXPECT_TRUE(IsUseCounted(WebFeature::kStaticPropertyInAnimation));
}

TEST_P(AnimationCompositorAnimationsTest, StaticCompositableProperty) {
  ClearUseCounters();
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes static {
        0% { opacity: 1; }
        100% { opacity: 1; }
      }
      #target {
        width: 100px;
        height: 100px;
        animation: static 1s linear;
      }
    </style>
    <div id="target"></div>
  )HTML");

  Element* target = GetElementById("target");
  Animation* animation =
      target->GetElementAnimations()->Animations().begin()->key;
  EXPECT_TRUE(CompositorAnimations::kAnimationHasNoVisibleChange &
              animation->CheckCanStartAnimationOnCompositor(
                  GetDocument().View()->GetPaintArtifactCompositor(),
                  StartOnCompositorReason::kGeneric));
  EXPECT_TRUE(IsUseCounted(WebFeature::kStaticPropertyInAnimation));
}

TEST_P(AnimationCompositorAnimationsTest, EmptyKeyframes) {
  ClearUseCounters();
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes no-op {
      }
      #target {
        width: 100px;
        height: 100px;
        animation: no-op 1s linear;
      }
    </style>
    <div id="target"></div>
  )HTML");
  Element* target = GetElementById("target");
  Animation* animation =
      target->GetElementAnimations()->Animations().begin()->key;
  EXPECT_TRUE(CompositorAnimations::kAnimationHasNoVisibleChange &
              animation->CheckCanStartAnimationOnCompositor(
                  GetDocument().View()->GetPaintArtifactCompositor(),
                  StartOnCompositorReason::kGeneric));
  EXPECT_FALSE(IsUseCounted(WebFeature::kStaticPropertyInAnimation));
}

TEST_P(AnimationCompositorAnimationsTest, StaticPropertiesPlusStartDelay) {
  ClearUseCounters();
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes fade_in {
        0% { opacity: 0; color: red; transform: none; }
        100% { opacity: 1; color: red; transform: none; }
      }
      #target {
        width: 100px;
        height: 100px;
        animation: fade_in 1s linear;
        animation-delay: 0.5s;
      }
    </style>
    <div id="target"></div>
  )HTML");
  Element* target = GetElementById("target");
  Animation* animation =
      target->GetElementAnimations()->Animations().begin()->key;
  EXPECT_EQ(CompositorAnimations::kNoFailure,
            animation->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());
  EXPECT_TRUE(IsUseCounted(WebFeature::kStaticPropertyInAnimation));

  UpdateAllLifecyclePhasesForTest();
  KeyframeEffect* keyframe_effect =
      DynamicTo<KeyframeEffect>(animation->effect());
  EXPECT_TRUE(target->ComputedStyleRef().HasCurrentOpacityAnimation());
  EXPECT_TRUE(target->ComputedStyleRef().HasCurrentTransformAnimation());
  EXPECT_TRUE(keyframe_effect->HasActiveAnimationsOnCompositor(
      PropertyHandle(GetCSSPropertyOpacity())));
  EXPECT_FALSE(keyframe_effect->HasActiveAnimationsOnCompositor(
      PropertyHandle(GetCSSPropertyTransform())));
}

TEST_P(AnimationCompositorAnimationsTest,
       ProvisionallyStaticWithNeutralKeyframe) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes resize-from {
        from {
          height: 200px;
          width: 200px;
        }
      }
      @keyframes resize-to {
        to {
          height: 200px;
          width: 200px;
        }
      }
      #target1, #target2 {
        height: 200px;
        width: 200px;
      }
      #target1 {
        animation: resize-from 1s;
      }
      #target2 {
        animation: resize-to 1s;
      }
      #target1.tweak, #target2.tweak {
        height: 100px;
        width: 100px;
      }
    </style>
    <div id="target1"></div>
    <div id="target2"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  Element* target1 = GetElementById("target1");
  Element* target2 = GetElementById("target2");
  Animation* animation1 =
      target1->GetElementAnimations()->Animations().begin()->key;
  Animation* animation2 =
      target2->GetElementAnimations()->Animations().begin()->key;

  // Presently static as the underlying height and width match the keyframe
  // values.
  EXPECT_EQ(CompositorAnimations::kAnimationHasNoVisibleChange,
            animation1->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric));
  EXPECT_EQ(CompositorAnimations::kAnimationHasNoVisibleChange,
            animation2->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric));

  target1->classList().add({"tweak"}, ASSERT_NO_EXCEPTION);
  target2->classList().add({"tweak"}, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();

  // Start ticking the animation on the main thread.
  EXPECT_EQ(animation1->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric) &
                CompositorAnimations::kUnsupportedCSSProperty,
            CompositorAnimations::kUnsupportedCSSProperty);
  EXPECT_EQ(animation2->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric) &
                CompositorAnimations::kUnsupportedCSSProperty,
            CompositorAnimations::kUnsupportedCSSProperty);
}

TEST_P(AnimationCompositorAnimationsTest,
       ProvisionallyStaticWithNeutralKeyframeInheritedProerty) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes resize {
        to {
          height: 160px;
          width: 160px;
        }
      }
      #container {
        font-size: 16px;
      }
      #container.tweak {
        font-size: 10px;
      }
      #target {
        height: 10em;
        width: 10em;
        animation: resize 1s;
      }
    </style>
    <div id="container">
      <div id="target"></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  Element* container = GetElementById("container");
  Element* target = GetElementById("target");
  Animation* animation =
      target->GetElementAnimations()->Animations().begin()->key;

  // Presently static as the underlying values matches the keyframe values.
  EXPECT_EQ(CompositorAnimations::kAnimationHasNoVisibleChange,
            animation->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric));

  container->classList().add({"tweak"}, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();

  // Start ticking the animation on the main thread.
  EXPECT_EQ(animation->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric) &
                CompositorAnimations::kUnsupportedCSSProperty,
            CompositorAnimations::kUnsupportedCSSProperty);
}

TEST_P(AnimationCompositorAnimationsTest, NeutralKeyframeCompositeAdd) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes resize-from {
        from {
          height: 200px;
          width: 200px;
        }
      }
      #target {
        height: 200px;
        width: 200px;
        animation: resize-from 1s;
        animation-composition: add;
      }
    </style>
    <div id="target"></div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
  Element* target = GetElementById("target");
  Animation* animation =
      target->GetElementAnimations()->Animations().begin()->key;

  // Not static due to composite mode.
  EXPECT_EQ(animation->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric) &
                CompositorAnimations::kUnsupportedCSSProperty,
            CompositorAnimations::kUnsupportedCSSProperty);
}

TEST_P(AnimationCompositorAnimationsTest,
       WebKitPrefixedPlusUnprefixedProperty) {
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes test {
        from {
          -webkit-filter: saturate(0.25);
          filter: saturate(0.25);
        }
        to {
          -webkit-filter: saturate(0.75);
          filter: saturate(0.75);
        }
      }
      #target {
        animation: test 1e3s;
        height: 100px;
        width: 100px;
        background: green;
      }
    </style>
    <div id="target"></div>
  )HTML");
  Element* target = GetElementById("target");
  Animation* animation =
      target->GetElementAnimations()->Animations().begin()->key;
  EXPECT_EQ(CompositorAnimations::kNoFailure,
            animation->CheckCanStartAnimationOnCompositor(
                GetDocument().View()->GetPaintArtifactCompositor(),
                StartOnCompositorReason::kGeneric));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(animation->HasActiveAnimationsOnCompositor());
}

class CompositorAnimationTriggerTest : public SimTest {
 public:
  CompositorAnimationTriggerTest() {
    scoped_composited_timeline_triggers_ =
        std::make_unique<ScopedCompositorTimelineTriggerForTest>(true);
  }
  void SetUp() override {
    was_threaded_animation_enabled_ =
        content::TestBlinkWebUnitTestSupport::SetThreadedAnimationEnabled(true);
    SimTest::SetUp();
  }

  void TearDown() override {
    SimTest::TearDown();

    content::TestBlinkWebUnitTestSupport::SetThreadedAnimationEnabled(
        was_threaded_animation_enabled_);
  }

  cc::LayerTreeHostImpl* GetLayerTreeHostImpl() {
    return static_cast<cc::SingleThreadProxy*>(
               GetWebFrameWidget().LayerTreeHostForTesting()->proxy())
        ->LayerTreeHostImplForTesting();
  }

  cc::AnimationHost* GetAnimationHostImpl() {
    return static_cast<cc::AnimationHost*>(
        GetLayerTreeHostImpl()->mutator_host());
  }

  Element* GetElement(String id) {
    return GetDocument().getElementById(AtomicString(id));
  }

  bool HasClipAxisAlignment() {
    for (const auto& effect_node : GetWebFrameWidget()
                                       .LayerTreeHostForTesting()
                                       ->property_trees()
                                       ->effect_tree()
                                       .nodes()) {
      if (effect_node.render_surface_reason ==
          cc::RenderSurfaceReason::kClipAxisAlignment) {
        return true;
      }
    }
    return false;
  }

  const TransformPaintPropertyNode* GetTransformNode(Element* element) {
    return element->GetLayoutObject()
        ->FirstFragment()
        .PaintProperties()
        ->Transform();
  }

  void RunScript(const StringView& script) {
    ClassicScript::CreateUnspecifiedScript(script.ToString())
        ->RunScript(&Window());
  }

  struct ExpectedValue {
    int property;
    double float_val = 0.0;
    cc::FilterOperations filter_val;
  };

  void VerifyCompositorOpacity(const gfx::KeyframeModel* km,
                               base::TimeTicks time,
                               double expected_value) {
    base::TimeDelta iteration_time = km->TrimTimeToCurrentIteration(time);
    const gfx::FloatAnimationCurve* opacity_curve =
        gfx::FloatAnimationCurve::ToFloatAnimationCurve(km->curve());
    EXPECT_NEAR(expected_value,
                opacity_curve->GetTransformedValue(
                    iteration_time, gfx::TimingFunction::LimitDirection::RIGHT),
                0.001);
  }

  void VerifyCompositorScaleX(const gfx::KeyframeModel* km,
                              base::TimeTicks time,
                              double expected_scale_x) {
    base::TimeDelta iteration_time = km->TrimTimeToCurrentIteration(time);
    const gfx::TransformAnimationCurve* transform_curve =
        gfx::TransformAnimationCurve::ToTransformAnimationCurve(km->curve());
    gfx::TransformOperations ops = transform_curve->GetTransformedValue(
        iteration_time, gfx::TimingFunction::LimitDirection::RIGHT);
    gfx::Transform transform = ops.Apply();
    EXPECT_NEAR(expected_scale_x, transform.rc(0, 0), 0.001);
  }

  void VerifyCompositorBackdropFilter(
      const gfx::KeyframeModel* km,
      base::TimeTicks time,
      const cc::FilterOperations& expected_value) {
    base::TimeDelta iteration_time = km->TrimTimeToCurrentIteration(time);
    const cc::FilterAnimationCurve* filter_curve =
        static_cast<const cc::FilterAnimationCurve*>(km->curve());
    cc::FilterOperations filter = filter_curve->GetTransformedValue(
        iteration_time, gfx::TimingFunction::LimitDirection::RIGHT);
    EXPECT_EQ(expected_value, filter);
  }

  void VerifyCompositorKeyframeInBeforePhase(
      const gfx::KeyframeModel* km,
      const std::vector<ExpectedValue>& expected_values) {
    EXPECT_EQ(km->run_state(), gfx::KeyframeModel::RunState::PAUSED_EXCLUSIVE);

    bool has_backwards_fill =
        (km->fill_mode() == gfx::KeyframeModel::FillMode::BACKWARDS ||
         km->fill_mode() == gfx::KeyframeModel::FillMode::BOTH);
    base::TimeTicks time =
        GetLayerTreeHostImpl()->CurrentBeginFrameArgs().frame_time;
    bool has_active_time = km->HasActiveTime(time);

    EXPECT_EQ(has_active_time, has_backwards_fill);
    if (!has_backwards_fill) {
      return;
    }

    std::optional<ExpectedValue> expected;
    for (const auto& ev : expected_values) {
      if (ev.property == km->TargetProperty()) {
        expected = ev;
        break;
      }
    }
    EXPECT_TRUE(expected.has_value());

    switch (km->TargetProperty()) {
      case cc::TargetProperty::TRANSFORM:
        VerifyCompositorScaleX(km, time, expected->float_val);
        break;
      case cc::TargetProperty::OPACITY:
        VerifyCompositorOpacity(km, time, expected->float_val);
        break;
      case cc::TargetProperty::BACKDROP_FILTER:
        VerifyCompositorBackdropFilter(km, time, expected->filter_val);
        break;
    }
  }

 private:
  std::unique_ptr<ScopedCompositorTimelineTriggerForTest>
      scoped_composited_timeline_triggers_;
  bool was_threaded_animation_enabled_;
};

TEST_F(CompositorAnimationTriggerTest, AddTimelineTriggers) {
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      @keyframes expand {
        from { transform: scaleX(2); }
        to { transform: scaleX(5); }
      }
      @keyframes fadein {
        from { opacity: 0.5; }
        to { opacity: 1; }
      }
      @keyframes blur {
        from { backdrop-filter: blur(5px); }
      }

      .single-animation {
        timeline-trigger: --trigger view();
        animation: expand .5s both;
        animation-trigger: --trigger play;
      }
      .multiple-animations {
        timeline-trigger: --trigger view(), --trigger2 view(),
                          --trigger3 view();
        animation: expand .5s both, fadein .4s backwards, blur .3s forwards;
        animation-trigger: --trigger play, --trigger2 play, --trigger3 play;
      }

      #scroller {
        overflow: scroll;
        height: 100px;
      }
      #spacer {
        height: 1000px;
      }
      #target {
        background: green;
        height: 100px;
        width: 100px;
      }
    </style>
    <div id="scroller">
      <div id="spacer"></div>
      <div id="target"></div>
    </div>
  )HTML");
  Compositor().BeginFrame();

  Element* target = GetElement("target");

  cc::AnimationHost* host = GetAnimationHostImpl();
  const cc::AnimationHost::IdToTriggerMap& triggers =
      host->GetTriggersForTesting();

  // Test for the presence of n triggers, each of which is associated with a
  // separate animation.
  // NOTE(crbug.com/474398437): Currently, a trigger may be associated with
  // multiple animations but an animation may only be associated with a single
  // trigger. We will eventually support associating an animation with multiple
  // triggers.
  auto test_for_n_triggers =
      [&](int n, const std::vector<ExpectedValue>& expected_values) {
        EXPECT_EQ(triggers.size(), n);
        for (auto& it : triggers) {
          cc::AnimationTrigger* trigger = it.second.get();
          EXPECT_TRUE(trigger->IsTimelineTrigger());
          EXPECT_FALSE(trigger->IsEventTrigger());
          EXPECT_EQ(trigger->GetAnimationDataForTest().size(), 1);
          int timeline_id =
              trigger->GetAnimationDataForTest().begin()->timeline_id;
          cc::AnimationTimeline* timeline = host->GetTimelineById(timeline_id);
          int animation_id =
              trigger->GetAnimationDataForTest().begin()->animation_id;
          cc::Animation* cc_animation =
              timeline->GetAnimationById(animation_id);
          cc::KeyframeEffect* effect = cc_animation->keyframe_effect();
          EXPECT_EQ(effect->keyframe_models().size(), 1);
          const auto& km = effect->keyframe_models().front();
          VerifyCompositorKeyframeInBeforePhase(km.get(), expected_values);
        }
      };

  test_for_n_triggers(0, {});

  target->classList().add({"single-animation"}, ASSERT_NO_EXCEPTION);
  Compositor().BeginFrame();
  test_for_n_triggers(1, {{cc::TargetProperty::TRANSFORM, 2.0}});

  target->classList().remove({"single-animation"}, ASSERT_NO_EXCEPTION);
  Compositor().BeginFrame();
  test_for_n_triggers(0, {});

  // This tests multiple animations, each with a single trigger.
  target->classList().add({"multiple-animations"}, ASSERT_NO_EXCEPTION);
  Compositor().BeginFrame();
  // n=3 case: expand (both), fadein (backwards), blur (forwards - inactive)
  test_for_n_triggers(3, {{cc::TargetProperty::TRANSFORM, 2.0},
                          {cc::TargetProperty::OPACITY, 0.5}});

  target->classList().remove({"multiple-animations"}, ASSERT_NO_EXCEPTION);
  Compositor().BeginFrame();
  test_for_n_triggers(0, {});
}

TEST_F(CompositorAnimationTriggerTest, PausedExclusiveFillMode) {
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      @keyframes expand {
        from { transform: scaleX(1); }
        to { transform: scaleX(5); }
      }
      .fill-both {
        timeline-trigger: --trigger view();
        animation: expand .5s both;
        animation-trigger: --trigger none;
      }
      .fill-none {
        timeline-trigger: --trigger2 view();
        animation: expand .5s none;
        animation-trigger: --trigger2 none;
      }
      div {
        background: green;
        height: 100px;
        width: 100px;
      }
    </style>
    <div id="fill_both_target" class="fill-both"></div>
    <div id="fill_none_target" class="fill-none"></div>
  )HTML");
  Compositor().BeginFrame();

  // Grab the Blink animations.
  Element* fill_both_target = GetElement("fill_both_target");
  Animation* fill_both_animation =
      fill_both_target->GetElementAnimations()->Animations().begin()->key;
  ASSERT_TRUE(fill_both_animation);

  Element* fill_none_target = GetElement("fill_none_target");
  Animation* fill_none_animation =
      fill_none_target->GetElementAnimations()->Animations().begin()->key;
  ASSERT_TRUE(fill_none_animation);

  cc::AnimationHost* host = GetAnimationHostImpl();
  const cc::AnimationHost::IdToTriggerMap& triggers =
      host->GetTriggersForTesting();

  EXPECT_EQ(triggers.size(), 2);

  auto get_km = [&](Animation* animation) {
    int timeline_id = (*animation->GetTriggers().begin())
                          ->CompositorTrigger()
                          ->GetAnimationDataForTest()
                          .begin()
                          ->timeline_id;
    cc::AnimationTimeline* timeline = host->GetTimelineById(timeline_id);

    cc::Animation* cc_animation = timeline->GetAnimationById(
        animation->GetCompositorAnimation()->CcAnimation()->id());
    return cc::KeyframeModel::ToCcKeyframeModel(
        cc_animation->keyframe_effect()->keyframe_models().front().get());
  };

  auto verify_state = [&](bool expect_finished) {
    cc::KeyframeModel* fill_both_km = get_km(fill_both_animation);
    cc::KeyframeModel* fill_none_km = get_km(fill_none_animation);

    EXPECT_EQ(fill_both_km->run_state(),
              expect_finished ? gfx::KeyframeModel::RunState::PAUSED
                              : gfx::KeyframeModel::RunState::PAUSED_EXCLUSIVE);
    EXPECT_EQ(fill_none_km->run_state(),
              expect_finished ? gfx::KeyframeModel::RunState::PAUSED
                              : gfx::KeyframeModel::RunState::PAUSED_EXCLUSIVE);

    base::TimeTicks monotonic_time =
        GetLayerTreeHostImpl()->CurrentBeginFrameArgs().frame_time;

    EXPECT_EQ(fill_both_km->IsFinishedAtMonotonicTime(monotonic_time),
              expect_finished);
    EXPECT_EQ(fill_none_km->IsFinishedAtMonotonicTime(monotonic_time),
              expect_finished);

    // fill_both_km has fill mode BOTH, so it should always be in effect.
    EXPECT_TRUE(fill_both_km->InEffect(monotonic_time));

    // fill_none_km has fill mode NONE, so it should not be in effect in
    // before/after phases.
    EXPECT_FALSE(fill_none_km->InEffect(monotonic_time));
  };

  // Verify state before the animation is played.
  verify_state(/*expect_finished=*/false);

  // Finish the blink animations, the trigger should cause cc animations to be
  // created for the cc animations.
  fill_both_animation->finish(ASSERT_NO_EXCEPTION);
  fill_none_animation->finish(ASSERT_NO_EXCEPTION);

  // Run another frame to commit.
  Compositor().BeginFrame();

  // Verify state after the animation is finished.
  verify_state(/*expect_finished=*/true);
}

TEST_F(CompositorAnimationTriggerTest, ChangeTimelineTrigger) {
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      @keyframes expand {
        from { transform: scaleX(1); }
        to { transform: scaleX(5); }
      }

      .source1 {
        timeline-trigger: --trigger --timeline;
      }
      .source2 {
        timeline-trigger: --trigger scroll();
      }
      .source3 {
        timeline-trigger: --trigger view() contain 0%;
      }

      #target {
        animation: expand .5s;
        animation-trigger: --trigger play;
        background: green;
        height: 100px;
        width: 100px;
        view-timeline: --timeline;
      }
    </style>
    <div id="target" class="source1"></div>
  )HTML");
  Compositor().BeginFrame();

  Element* target = GetElement("target");

  cc::AnimationHost* host = GetAnimationHostImpl();
  const cc::AnimationHost::IdToTriggerMap& triggers =
      host->GetTriggersForTesting();
  scoped_refptr<cc::AnimationTrigger> trigger1 = triggers.begin()->second;

  target->classList().remove({"source1"}, ASSERT_NO_EXCEPTION);
  Compositor().BeginFrame();
  EXPECT_TRUE(triggers.empty());

  target->classList().add({"source2"}, ASSERT_NO_EXCEPTION);
  Compositor().BeginFrame();
  scoped_refptr<cc::AnimationTrigger> trigger2 = triggers.begin()->second.get();
  EXPECT_NE(trigger1, trigger2);
  EXPECT_NE(trigger1->id(), trigger2->id());

  target->classList().remove({"source2"}, ASSERT_NO_EXCEPTION);
  Compositor().BeginFrame();
  EXPECT_TRUE(triggers.empty());

  target->classList().add({"source3"}, ASSERT_NO_EXCEPTION);
  Compositor().BeginFrame();
  scoped_refptr<cc::AnimationTrigger> trigger3 = triggers.begin()->second.get();
  EXPECT_NE(trigger1, trigger3);
  EXPECT_NE(trigger1->id(), trigger2->id());
  EXPECT_NE(trigger2, trigger3);
  EXPECT_NE(trigger2->id(), trigger3->id());
}

TEST_F(CompositorAnimationTriggerTest, MultipleAnimationsPerTimelineTrigger) {
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      #scroller {
        overflow: scroll;
        height: 100px;
      }
      #spacer {
        height: 1000px;
      }
      @keyframes expand {
        from { transform: scaleX(2); }
        to { transform: scaleX(5); }
      }
      @keyframes fadein {
        from { opacity: 0.5; }
        to { opacity: 1; }
      }
      @keyframes blur {
        from { backdrop-filter: blur(5px); }
      }

      .one {
        timeline-trigger: --trigger view();
        animation: expand .5s both;
        animation-trigger: --trigger play;
      }
      .two {
        timeline-trigger: --trigger view();
        animation: expand .5s both, fadein .4s forwards;
        animation-trigger: --trigger play, --trigger play;
      }
      .three {
        timeline-trigger: --trigger view();
        animation: expand .5s both, fadein .4s forwards, blur .3s backwards;
        animation-trigger: --trigger play, --trigger play, --trigger play;
      }

      #target {
        background: green;
        height: 100px;
        width: 100px;
      }
    </style>
    <div id="scroller">
      <div id="spacer"></div>
      <div id="target"></div>
    </div>
  )HTML");
  Compositor().BeginFrame();

  Element* target = GetElement("target");

  const cc::AnimationHost::IdToTriggerMap& trigger_map =
      GetAnimationHostImpl()->GetTriggersForTesting();

  EXPECT_EQ(trigger_map.size(), 0);

  cc::FilterOperations expected_blur_5px;
  expected_blur_5px.Append(cc::FilterOperation::CreateBlurFilter(5.0f));

  auto test_for_n_animations = [&](int n, const std::vector<ExpectedValue>&
                                              expected_values) {
    EXPECT_EQ(GetAnimationHostImpl()->GetTriggersForTesting().size(), 1);
    cc::AnimationTrigger* trigger =
        GetAnimationHostImpl()->GetTriggersForTesting().begin()->second.get();
    EXPECT_TRUE(trigger->IsTimelineTrigger());
    EXPECT_FALSE(trigger->IsEventTrigger());
    EXPECT_EQ(trigger->GetAnimationDataForTest().size(), n);

    for (const auto& data : trigger->GetAnimationDataForTest()) {
      cc::AnimationTimeline* timeline =
          GetAnimationHostImpl()->GetTimelineById(data.timeline_id);
      cc::Animation* cc_animation =
          timeline->GetAnimationById(data.animation_id);
      cc::KeyframeEffect* effect = cc_animation->keyframe_effect();
      EXPECT_EQ(effect->keyframe_models().size(), 1);
      const auto& km = effect->keyframe_models().front();
      VerifyCompositorKeyframeInBeforePhase(km.get(), expected_values);
    }
  };

  target->classList().add({"one"}, ASSERT_NO_EXCEPTION);
  Compositor().BeginFrame();
  test_for_n_animations(1, {{cc::TargetProperty::TRANSFORM, 2.0}});

  target->classList().remove({"one"}, ASSERT_NO_EXCEPTION);
  Compositor().BeginFrame();
  EXPECT_EQ(trigger_map.size(), 0);

  target->classList().add({"two"}, ASSERT_NO_EXCEPTION);
  Compositor().BeginFrame();
  // .two case: expand (both - active), fadein (forwards - inactive)
  test_for_n_animations(2, {{cc::TargetProperty::TRANSFORM, 2.0}});

  target->classList().remove({"two"}, ASSERT_NO_EXCEPTION);
  Compositor().BeginFrame();
  EXPECT_EQ(trigger_map.size(), 0);

  target->classList().add({"three"}, ASSERT_NO_EXCEPTION);
  Compositor().BeginFrame();
  // .three case: expand (both), fadein (forwards - inactive), blur (backwards -
  // active)
  test_for_n_animations(
      3, {{cc::TargetProperty::TRANSFORM, 2.0},
          {cc::TargetProperty::BACKDROP_FILTER, 0.0, expected_blur_5px}});

  target->classList().remove({"three"}, ASSERT_NO_EXCEPTION);
  Compositor().BeginFrame();
  EXPECT_EQ(trigger_map.size(), 0);
}

TEST_F(CompositorAnimationTriggerTest, NonCompositedAnimation) {
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      @keyframes expand_composited {
        0% { transform: scaleX(1); }
        100% { transform: scaleX(5); }
      }

      @keyframes expand_noncomposited {
        0% { width: 100%; }
        100% { width: 200%; }
      }

      .source {
        timeline-trigger: --trigger view();
      }

      .target, .source {
        background: green;
        height: 100px;
        width: 100px;
      }

      .composited {
        animation: expand_composited .5s;
        animation-trigger: --trigger play;
      }

      .noncomposited {
        animation: expand_noncomposited .5s;
        animation-trigger: --trigger play;
      }

      .long {
        height: 200%;
        width: 50%;
      }
      .scroller {
        height: 500px;
        width: 500px;
        overflow-y: scroll;
      }
    </style>
    <div id="composited_target" class="composited target"></div>
    <div class="scroller">
      <div class="long"></div>
      <div id="source" class="source"></div>
      <div class="long"></div>
    </div>
    <div id="noncomposited_target" class="noncomposited target"></div>
  )HTML");
  Compositor().BeginFrame();

  Element* source = GetElement("source");
  // The blink trigger should have 2 animations.
  AnimationTrigger* blink_trigger = source->NamedTriggers()->begin()->value;
  EXPECT_EQ(blink_trigger->BehaviorMapForTest().size(), 2);

  Element* composited_target = GetElement("composited_target");
  Element* noncomposited_target = GetElement("noncomposited_target");

  Animation* composited_animation =
      composited_target->GetElementAnimations()->Animations().begin()->key;
  Animation* noncomposited_animation =
      noncomposited_target->GetElementAnimations()->Animations().begin()->key;

  EXPECT_EQ(composited_animation->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kPaused);
  EXPECT_EQ(noncomposited_animation->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kPaused);
  GetAnimationHostImpl()->PromoteScrollTimelinesPendingToActive();
  double time_delta_in_seconds = 0.016;
  double frame_count = 1;
  Compositor().BeginFrame();

  const cc::AnimationHost::IdToTriggerMap& trigger_map =
      GetAnimationHostImpl()->GetTriggersForTesting();
  // There should be one composited trigger.
  EXPECT_EQ(trigger_map.size(), 1);
  // That composited trigger should have 1 animation.
  cc::AnimationTrigger* impl_trigger = trigger_map.begin()->second.get();
  EXPECT_EQ(impl_trigger->GetAnimationDataForTest().size(), 1);

  // Instigate the trigger condition.
  source->scrollIntoView(nullptr);
  // We need one frame to commit the main thread scroll offset to cc and one
  // frame to get the updated cc trigger state to main.
  Compositor().BeginFrame(frame_count++ * time_delta_in_seconds,
                          /*raster=*/true);
  Compositor().BeginFrame(frame_count++ * time_delta_in_seconds,
                          /*raster=*/true);

  EXPECT_EQ(composited_animation->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kRunning);
  EXPECT_EQ(noncomposited_animation->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kRunning);
}

TEST_P(AnimationCompositorAnimationsTest, ClipExpanderUpdate) {
  std::unique_ptr<ScopedCompositeClipPathAnimationForTest>
      scoped_composite_clip_path_animation =
          std::make_unique<ScopedCompositeClipPathAnimationForTest>(true);

  // Negative insets expand the clip rect.
  // inset(-0.1px) on 100x100 -> 100.2x100.2. Enclosing int rect: 101x101.
  // inset(-0.2px) on 100x100 -> 100.4x100.4. Enclosing int rect: 101x101.
  // The enclosing int rect (paint_clip_rect) remains unchanged, but the
  // float rect (expanded_layout_clip_rect) changes.
  SetBodyInnerHTML(R"HTML(
    <style>
      @keyframes anim1 {
        from { clip-path: inset(0px); }
        to { clip-path: inset(-0.1px); }
      }
      @keyframes anim2 {
        from { clip-path: inset(0px); }
        to { clip-path: inset(-0.2px); }
      }
      #target {
        width: 100px;
        height: 100px;
        animation: anim1 1000s infinite alternate;
        will-change: clip-path;
      }
    </style>
    <div id="target"></div>
  )HTML");

  UpdateAllLifecyclePhasesForTest();

  auto* target = GetElementById("target");
  const auto* properties =
      target->GetLayoutObject()->FirstFragment().PaintProperties();
  gfx::RectF rect = properties->MaskClip()->LayoutClipRect().Rect();
  // inset(-0.1px) on 100x100 -> 100.2x100.2
  EXPECT_FLOAT_EQ(-0.1f, rect.x());
  EXPECT_FLOAT_EQ(-0.1f, rect.y());
  EXPECT_FLOAT_EQ(100.2f, rect.width());
  EXPECT_FLOAT_EQ(100.2f, rect.height());

  // Switch to anim2 to trigger a change in the animation bounds.
  target->setAttribute(html_names::kStyleAttr,
                       AtomicString("animation-name: anim2"));
  UpdateAllLifecyclePhasesForTest();

  // After updating to the new animation, the bounds should change.
  rect = properties->MaskClip()->LayoutClipRect().Rect();
  // inset(-0.2px) on 100x100 -> 100.4x100.4
  EXPECT_FLOAT_EQ(-0.2f, rect.x());
  EXPECT_FLOAT_EQ(-0.2f, rect.y());
  EXPECT_FLOAT_EQ(100.4f, rect.width());
  EXPECT_FLOAT_EQ(100.4f, rect.height());
}

TEST_F(CompositorAnimationTriggerTest, SyncTimelineTriggerStateOnMain) {
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      @keyframes swell {
        0% { transform: scaleX(1); }
        50% { transform: scaleX(5); }
        100% { transform: scaleX(1); }
      }

      .long {
        height: 300px;
        width: 100px;
      }
      .scroller {
        overflow: scroll;
        height: 150px;
        width: 100px;
      }

      #target {
        timeline-trigger: --trigger view() contain 0% contain 100%;
        animation: swell .5s both;
        animation-trigger: --trigger play;

        background: green;
        height: 100px;
        width: 100px;
      }
    </style>
    <div id="scroller" class="scroller">
      <div class="long"></div>
      <div id="target"></div>
      <div class="long"></div>
    </div>
  )HTML");
  Compositor().BeginFrame();

  Element* target = GetElement("target");
  Element* scroller = GetElement("scroller");

  TimelineTrigger* trigger =
      DynamicTo<TimelineTrigger>(target->NamedTriggers()->begin()->value.Get());
  EXPECT_EQ(trigger->GetState(), TimelineTrigger::State::kIdle);

  double scroller_size = 150;
  double long_size = 300;
  double target_size = 100;

  double contain0 = long_size + target_size - scroller_size;
  double contain100 = long_size;

  double time_delta_in_seconds = 0.016;
  double frame_count = 1;
  auto commit = [&]() {
    // For the tests that follow, we need one commit to have the compositor pick
    // up the scroll offset update from main and another commit for the main
    // thread trigger to sync with the updated compositor trigger.
    Compositor().BeginFrame(frame_count++ * time_delta_in_seconds,
                            /*raster=*/true);
    Compositor().BeginFrame(frame_count++ * time_delta_in_seconds,
                            /*raster=*/true);
  };

  GetAnimationHostImpl()->PromoteScrollTimelinesPendingToActive();

  scroller->setScrollTop((contain0 + contain100) / 2);

  // Our cc::AnimationTrigger is the source of truth for the trigger state.
  // We shouldn't change state until a commit has occurred and we receive the
  // state update.
  EXPECT_EQ(trigger->GetState(), TimelineTrigger::State::kIdle);

  commit();
  EXPECT_EQ(trigger->GetState(), TimelineTrigger::State::kPrimary);

  scroller->setScrollTop(contain100 + 50);

  //  No commit yet, not state change expected.
  EXPECT_EQ(trigger->GetState(), TimelineTrigger::State::kPrimary);
  //  Post-commit, new state should be visible.
  commit();
  EXPECT_EQ(trigger->GetState(), TimelineTrigger::State::kInverse);

  // Go back into the trigger range.
  scroller->setScrollTop((contain0 + contain100) / 2);
  EXPECT_EQ(trigger->GetState(), TimelineTrigger::State::kInverse);

  commit();
  EXPECT_EQ(trigger->GetState(), TimelineTrigger::State::kPrimary);

  // Go back out of the trigger range.
  scroller->setScrollTop(contain0 - 50);
  EXPECT_EQ(trigger->GetState(), TimelineTrigger::State::kPrimary);

  commit();
  EXPECT_EQ(trigger->GetState(), TimelineTrigger::State::kInverse);
}

class CompositorTimelineTriggerBehaviorTest
    : public CompositorAnimationTriggerTest {
 public:
  CompositorTimelineTriggerBehaviorTest() = default;

  const double kAnimationDurationMilliSeconds = 500;
  static constexpr char kTestHtmlTemplate[] = R"HTML(
       <!DOCTYPE html>
        <style>
          @keyframes expand {
            from { transform: scaleX(1); }
            to { transform: scaleX(5); }
          }

        .source {
          timeline-trigger: --trigger view();
        }

        .target, .source {
          background: green;
          height: 100px;
          width: 100px;
        }

        .target {
          animation: expand .5s;
                                       /* activate */ /* deactivate */
          animation-trigger: --trigger       %s              %s;
        }

        .long {
          height: 1000px;
          width: 250px;
        }
        .scroller {
          height: 500px;
          width: 500px;
          overflow-y: scroll;
        }
      </style>
      <div id="target" class="target"></div>
      <div id="scroller" class="scroller">
        <div class="long"></div>
        <div id="source" class="source"></div>
        <div class="long"></div>
      </div>
        )HTML";

  std::string ConstructTestHTML(const char* activate, const char* deactivate) {
    return base::StringPrintf(kTestHtmlTemplate, activate, deactivate);
  }

  cc::TimelineTrigger* GetImplCcTrigger() {
    const cc::AnimationHost::IdToTriggerMap& triggers =
        impl_animation_host_->GetTriggersForTesting();
    EXPECT_EQ(triggers.size(), 1);
    cc::AnimationTrigger* trigger = triggers.begin()->second.get();
    EXPECT_TRUE(trigger->IsTimelineTrigger());
    return static_cast<cc::TimelineTrigger*>(trigger);
  }

  cc::Animation* GetImplCcAnimation() {
    cc::TimelineTrigger* trigger = GetImplCcTrigger();
    EXPECT_EQ(trigger->GetAnimationDataForTest().size(), 1);
    int timeline_id = trigger->GetAnimationDataForTest().begin()->timeline_id;
    cc::AnimationTimeline* timeline =
        impl_animation_host_->GetTimelineById(timeline_id);
    int animation_id = trigger->GetAnimationDataForTest().begin()->animation_id;
    return timeline->GetAnimationById(animation_id);
  }

  cc::KeyframeModel* GetImplKeyframeModel() {
    return cc::KeyframeModel::ToCcKeyframeModel(GetImplCcAnimation()
                                                    ->keyframe_effect()
                                                    ->keyframe_models()
                                                    .front()
                                                    .get());
  }

  cc::TimelineTrigger* GetMainCcTrigger() {
    return static_cast<cc::TimelineTrigger*>(
        blink_trigger_->CompositorTrigger());
  }

  cc::Animation* GetMainCcAnimation() {
    return blink_animation_->GetCompositorAnimation()->CcAnimation();
  }

  cc::KeyframeModel* GetMainKeyframeModel() {
    return cc::KeyframeModel::ToCcKeyframeModel(GetMainCcAnimation()
                                                    ->keyframe_effect()
                                                    ->keyframe_models()
                                                    .front()
                                                    .get());
  }

  void Initialize(const char* activate, const char* deactivate) {
    SimRequest request("https://example.com/test.html", "text/html");
    LoadURL("https://example.com/test.html");
    request.Complete(String(ConstructTestHTML(activate, deactivate)));
    Compositor().BeginFrame();

    source_ = GetElement("source");
    target_ = GetElement("target");
    scroller_ = GetElement("scroller");

    // The blink trigger should have 1 animation.
    blink_trigger_ = source_->NamedTriggers()->begin()->value;
    EXPECT_EQ(blink_trigger_->BehaviorMapForTest().size(), 1);

    impl_animation_host_ = GetAnimationHostImpl();
    impl_animation_host_->PromoteScrollTimelinesPendingToActive();

    blink_animation_ =
        target_->GetElementAnimations()->Animations().begin()->key;
    EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
              V8AnimationPlayState::Enum::kPaused);

    Compositor().BeginFrame();
  }

  void DoBeginFrame() {
    Compositor().BeginFrame(frame_count_++ * time_delta_in_seconds_,
                            /*raster=*/true);
  }

  bool ExpectImplAnimation(
      const cc::Animation* animation,
      std::optional<gfx::KeyframeModel::RunState> expected_run_state) {
    const cc::AnimationHost::AnimationsList& ticking_animations =
        impl_animation_host_->ticking_animations_for_testing();
    bool has_expected_animation =
        ticking_animations.size() == 1 && ticking_animations.at(0) == animation;
    bool has_expected_run_state =
        animation->GetRunState() == expected_run_state;
    return has_expected_animation && has_expected_run_state;
  }

  bool ExpectMainAnimation(
      const cc::Animation* animation,
      std::optional<gfx::KeyframeModel::RunState> expected_run_state) {
    bool has_expected_animation = GetMainCcAnimation() == animation;
    bool has_expected_run_state =
        animation->GetRunState() == expected_run_state;
    return has_expected_animation && has_expected_run_state;
  }

  void VerifyAnimationStates(
      const cc::Animation* impl_animation,
      gfx::KeyframeModel::RunState expected_impl_run_state,
      base::TimeDelta expected_impl_current_time,
      const cc::Animation* main_animation,
      gfx::KeyframeModel::RunState expected_main_run_state,
      base::TimeDelta expected_main_current_time,
      V8AnimationPlayState::Enum expected_blink_state) {
    EXPECT_TRUE(ExpectImplAnimation(impl_animation, expected_impl_run_state));
    EXPECT_TRUE(ExpectMainAnimation(main_animation, expected_main_run_state));
    EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
              expected_blink_state);
    EXPECT_NEAR(
        impl_animation->CalculateCurrentTime(Compositor().LastFrameTime())
            .InSecondsF(),
        expected_impl_current_time.InSecondsF(), 0.001);
    EXPECT_NEAR(
        main_animation->CalculateCurrentTime(Compositor().LastFrameTime())
            .InSecondsF(),
        expected_main_current_time.InSecondsF(), 0.001);
  }

  void TestKeyframeModel(cc::KeyframeModel* keyframe_model,
                         gfx::KeyframeModel::RunState run_state,
                         std::optional<base::TimeDelta> hold_time,
                         std::optional<base::TimeTicks> start_time) {
    EXPECT_EQ(keyframe_model->run_state(), run_state);
    EXPECT_EQ(keyframe_model->hold_time().has_value(), hold_time.has_value());
    if (hold_time.has_value()) {
      EXPECT_NEAR(keyframe_model->hold_time()->InSecondsF(),
                  hold_time->InSecondsF(), 0.001);
    }
    EXPECT_EQ(keyframe_model->has_set_start_time(), start_time.has_value());
    if (start_time.has_value()) {
      EXPECT_NEAR(cc::ToMilliseconds(keyframe_model->start_time()),
                  cc::ToMilliseconds(*start_time), 0.001);
    }
  }


  const double time_delta_in_seconds_ = 0.016;
  double frame_count_ = 1;

  Persistent<Element> source_;
  Persistent<Element> target_;
  Persistent<Element> scroller_;
  raw_ptr<cc::AnimationHost, DanglingUntriaged> impl_animation_host_;
  Persistent<Animation> blink_animation_;
  Persistent<AnimationTrigger> blink_trigger_;
};

TEST_F(CompositorTimelineTriggerBehaviorTest, PerformPlayOnNewAnimation) {
  Initialize("play", "none");

  cc::KeyframeModel* impl_keyframe_model = GetImplKeyframeModel();
  cc::KeyframeModel* main_keyframe_model = GetMainKeyframeModel();

  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::PAUSED_EXCLUSIVE,
                    /* hold_time=*/base::TimeDelta(),
                    /* start_time=*/std::nullopt);

  source_->scrollIntoView(nullptr);
  DoBeginFrame();
  base::TimeTicks start_time = Compositor().LastFrameTime();
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /* hold_time=*/std::nullopt,
                    /* start_time=*/start_time);
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kPaused);

  DoBeginFrame();
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kRunning);
  TestKeyframeModel(main_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /*hold_time=*/std::nullopt,
                    /*start_time=*/start_time);
}

TEST_F(CompositorTimelineTriggerBehaviorTest, PerformPlayOnPausedAnimation) {
  Initialize("play", "none");

  // Pause the animation half way. Blink should create a cc::Animation to
  // replacement cc Animation waiting to be triggered.
  blink_animation_->pause(ASSERT_NO_EXCEPTION);
  blink_animation_->setCurrentTime(
      MakeGarbageCollected<V8CSSNumberish>(kAnimationDurationMilliSeconds / 2),
      ASSERT_NO_EXCEPTION);
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kPaused);
  DoBeginFrame();

  cc::KeyframeModel* impl_keyframe_model = GetImplKeyframeModel();
  cc::KeyframeModel* main_keyframe_model = GetMainKeyframeModel();

  TestKeyframeModel(
      impl_keyframe_model, gfx::KeyframeModel::PAUSED,
      /* hold_time=*/
      base::TimeDelta(base::Milliseconds(kAnimationDurationMilliSeconds / 2)),
      /* start_time=*/std::nullopt);

  source_->scrollIntoView(nullptr);
  DoBeginFrame();
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /* hold_time=*/std::nullopt,
                    /*start_time=*/Compositor().LastFrameTime() -
                        base::Milliseconds(kAnimationDurationMilliSeconds / 2));
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kPaused);
  DoBeginFrame();
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kRunning);
  TestKeyframeModel(main_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /*hold_time=*/std::nullopt,
                    /*start_time=*/impl_keyframe_model->start_time());
}

TEST_F(CompositorTimelineTriggerBehaviorTest, PerformPlayOnFinishedAnimation) {
  Initialize("play", "none");

  // Finish the animation. Blink should create a cc::Animation to replacement
  // cc Animation waiting to be triggered.
  blink_animation_->finish(ASSERT_NO_EXCEPTION);
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kFinished);
  DoBeginFrame();

  cc::KeyframeModel* impl_keyframe_model = GetImplKeyframeModel();
  cc::KeyframeModel* main_keyframe_model = GetMainKeyframeModel();

  TestKeyframeModel(
      impl_keyframe_model, gfx::KeyframeModel::PAUSED,
      /* hold_time=*/
      base::TimeDelta(base::Milliseconds(kAnimationDurationMilliSeconds)),
      /* start_time=*/std::nullopt);

  source_->scrollIntoView(nullptr);
  DoBeginFrame();
  TestKeyframeModel(
      impl_keyframe_model, gfx::KeyframeModel::PAUSED,
      /* hold_time=*/
      base::TimeDelta(base::Milliseconds(kAnimationDurationMilliSeconds)),
      /* start_time=*/std::nullopt);
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kFinished);

  DoBeginFrame();
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kFinished);
  main_keyframe_model = GetMainKeyframeModel();
  TestKeyframeModel(
      main_keyframe_model, gfx::KeyframeModel::PAUSED,
      /*hold_time=*/
      base::TimeDelta(base::Milliseconds(kAnimationDurationMilliSeconds)),
      /*start_time=*/std::nullopt);
}

TEST_F(CompositorTimelineTriggerBehaviorTest, PlaySimple) {
  Initialize("play", "none");

  cc::Animation* impl_animation = GetImplCcAnimation();
  source_->scrollIntoView(nullptr);
  EXPECT_TRUE(ExpectImplAnimation(impl_animation,
                                  gfx::KeyframeModel::PAUSED_EXCLUSIVE));
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kPaused);

  // We need one frame to commit the main thread scroll offset to cc.
  // When cc sees this update the trigger plays the animation.
  DoBeginFrame();
  EXPECT_TRUE(ExpectImplAnimation(impl_animation, gfx::KeyframeModel::RUNNING));
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kPaused);

  // Then, we need one frame to notify the main thread that the animation has
  // been triggered.
  DoBeginFrame();
  EXPECT_TRUE(ExpectImplAnimation(impl_animation, gfx::KeyframeModel::RUNNING));
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kRunning);

  // This scrolls out of the active range. The trigger should change state but
  // not affect the animation.
  scroller_->scrollTo(nullptr, 0, 0);
  EXPECT_TRUE(ExpectImplAnimation(impl_animation, gfx::KeyframeModel::RUNNING));
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kRunning);

  DoBeginFrame();
  // CC should see the update and update the trigger state.
  EXPECT_EQ(GetImplCcTrigger()->GetStateForTest(),
            cc::TimelineTrigger::State::kInverse);
  EXPECT_TRUE(ExpectImplAnimation(impl_animation, gfx::KeyframeModel::RUNNING));
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kRunning);

  // Let the animation run to completion.
  while (blink_animation_->CalculateAnimationPlayState() ==
         V8AnimationPlayState::Enum::kRunning) {
    DoBeginFrame();
  }
  // After the blink animation finishes, it creates a new cc Animation to
  // replace the old one.
  impl_animation = GetImplCcAnimation();
  EXPECT_TRUE(ExpectImplAnimation(impl_animation, gfx::KeyframeModel::PAUSED));
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kFinished);
}

TEST_F(CompositorTimelineTriggerBehaviorTest, PerformPauseOnRunningAnimation) {
  Initialize("pause", "none");

  // Play the animation. Blink should create a cc::Animation to replacement
  // that should immediately enter the RUNNING state.
  blink_animation_->play(ASSERT_NO_EXCEPTION);
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kRunning);
  DoBeginFrame();

  cc::KeyframeModel* impl_keyframe_model = GetImplKeyframeModel();
  cc::KeyframeModel* main_keyframe_model = GetMainKeyframeModel();

  base::TimeTicks start_time = Compositor().LastFrameTime();
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /* hold_time=*/std::nullopt,
                    /* start_time=*/start_time);

  DoBeginFrame();
  TestKeyframeModel(main_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /* hold_time=*/std::nullopt,
                    /*start_time=*/impl_keyframe_model->start_time());

  source_->scrollIntoView(nullptr);
  DoBeginFrame();
  base::TimeDelta hold_time = Compositor().LastFrameTime() - start_time;
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::PAUSED,
                    /*hold_time=*/hold_time,
                    /*start_time=*/std::nullopt);
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kRunning);

  DoBeginFrame();
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kPaused);
  impl_keyframe_model = GetImplKeyframeModel();
  main_keyframe_model = GetMainKeyframeModel();
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::PAUSED,
                    /*hold_time=*/hold_time,
                    /*start_time=*/std::nullopt);
  TestKeyframeModel(main_keyframe_model, gfx::KeyframeModel::PAUSED,
                    /*hold_time=*/hold_time,
                    /*start_time=*/std::nullopt);
}

TEST_F(CompositorTimelineTriggerBehaviorTest, PerformPauseOnPausedAnimation) {
  Initialize("pause", "none");

  // Pause the animation half way. Blink should create a cc::Animation to
  // replacement cc Animation waiting to be triggered.
  blink_animation_->pause(ASSERT_NO_EXCEPTION);
  blink_animation_->setCurrentTime(
      MakeGarbageCollected<V8CSSNumberish>(kAnimationDurationMilliSeconds / 2),
      ASSERT_NO_EXCEPTION);
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kPaused);
  DoBeginFrame();

  cc::KeyframeModel* impl_keyframe_model = GetImplKeyframeModel();
  cc::KeyframeModel* main_keyframe_model = GetMainKeyframeModel();

  TestKeyframeModel(
      impl_keyframe_model, gfx::KeyframeModel::PAUSED,
      /* hold_time=*/
      base::TimeDelta(base::Milliseconds(kAnimationDurationMilliSeconds / 2)),
      /* start_time=*/std::nullopt);

  source_->scrollIntoView(nullptr);
  DoBeginFrame();
  TestKeyframeModel(
      impl_keyframe_model, gfx::KeyframeModel::PAUSED,
      /* hold_time=*/
      base::TimeDelta(base::Milliseconds(kAnimationDurationMilliSeconds / 2)),
      /* start_time=*/std::nullopt);

  DoBeginFrame();
  TestKeyframeModel(
      main_keyframe_model, gfx::KeyframeModel::PAUSED,
      /* hold_time=*/
      base::TimeDelta(base::Milliseconds(kAnimationDurationMilliSeconds / 2)),
      /* start_time=*/std::nullopt);
}

TEST_F(CompositorTimelineTriggerBehaviorTest, PlayPause) {
  Initialize("play", "pause");

  cc::Animation* impl_animation = GetImplCcAnimation();
  cc::Animation* main_animation = GetMainCcAnimation();
  source_->scrollIntoView(nullptr);
  // The activation will be observed at the next commit when the updated scroll
  // offset is visible to the impl thread.
  VerifyAnimationStates(
      impl_animation,
      /*expected_impl_run_state=*/gfx::KeyframeModel::PAUSED_EXCLUSIVE,
      /*expected_impl_current_time=*/base::TimeDelta(), main_animation,
      /*expected_main_run_state=*/gfx::KeyframeModel::PAUSED_EXCLUSIVE,
      /*expected_main_current_time=*/base::TimeDelta(),
      /*expected_blink_state=*/V8AnimationPlayState::Enum::kPaused);

  // We need one frame to commit the main thread scroll offset to cc.
  // When cc sees this update the trigger plays the animation.
  DoBeginFrame();
  base::TimeTicks start_time = *impl_animation->GetStartTime();
  VerifyAnimationStates(
      impl_animation, /*expected_impl_run_state=*/gfx::KeyframeModel::RUNNING,
      /*expected_impl_current_time=*/Compositor().LastFrameTime() - start_time,
      main_animation,
      /*expected_main_run_state=*/gfx::KeyframeModel::PAUSED_EXCLUSIVE,
      /*expected_main_current_time=*/base::TimeDelta(),
      /*expected_blink_state=*/V8AnimationPlayState::Enum::kPaused);

  // Then, we need one frame to notify the main thread that the animation has
  // been triggered.
  DoBeginFrame();
  VerifyAnimationStates(
      impl_animation, /*expected_impl_run_state=*/gfx::KeyframeModel::RUNNING,
      /*expected_impl_current_time=*/Compositor().LastFrameTime() - start_time,
      main_animation, /*expected_main_run_state=*/gfx::KeyframeModel::RUNNING,
      /*expected_main_current_time=*/Compositor().LastFrameTime() - start_time,
      /*expected_blink_state=*/V8AnimationPlayState::Enum::kRunning);

  // This scrolls out of the active range. The trigger should pause the
  // animation.
  scroller_->scrollTo(nullptr, 0, 0);
  // The deactivation will be observed at the next commit when the updated
  // scroll offset is visible to the impl thread.
  VerifyAnimationStates(
      impl_animation, /*expected_impl_run_state=*/gfx::KeyframeModel::RUNNING,
      /*expected_impl_current_time=*/Compositor().LastFrameTime() - start_time,
      main_animation, /*expected_main_run_state=*/gfx::KeyframeModel::RUNNING,
      /*expected_main_current_time=*/Compositor().LastFrameTime() - start_time,
      /*expected_blink_state=*/V8AnimationPlayState::Enum::kRunning);

  DoBeginFrame();
  VerifyAnimationStates(
      impl_animation, /*expected_impl_run_state=*/gfx::KeyframeModel::PAUSED,
      /*expected_impl_current_time=*/Compositor().LastFrameTime() - start_time,
      main_animation, /*expected_main_run_state=*/gfx::KeyframeModel::RUNNING,
      /*expected_main_current_time=*/Compositor().LastFrameTime() - start_time,
      /*expected_blink_state=*/V8AnimationPlayState::Enum::kRunning);
  base::TimeDelta current_time_at_pause =
      Compositor().LastFrameTime() - start_time;

  DoBeginFrame();
  // After the main thread has synchronized the pause, it will create a new
  // PAUSED_EXCLUSIVE cc Animation.
  impl_animation = GetImplCcAnimation();
  main_animation = GetMainCcAnimation();

  // After the next frame, blink creates a new cc Animation waiting to be
  // triggered.
  VerifyAnimationStates(
      impl_animation,
      /*expected_impl_run_state=*/gfx::KeyframeModel::PAUSED,
      /*expected_impl_current_time=*/current_time_at_pause,
      GetMainCcAnimation(),
      /*expected_main_run_state=*/gfx::KeyframeModel::PAUSED,
      /*expected_main_current_time=*/current_time_at_pause,
      /*expected_blink_state=*/V8AnimationPlayState::Enum::kPaused);
}

TEST_F(CompositorTimelineTriggerBehaviorTest, ReplayRunning) {
  Initialize("replay", "replay");

  cc::KeyframeModel* impl_keyframe_model = GetImplKeyframeModel();
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::PAUSED_EXCLUSIVE,
                    /* hold_time=*/base::TimeDelta(),
                    /* start_time=*/std::nullopt);

  // Trigger activation to make it running.
  source_->scrollIntoView(nullptr);
  DoBeginFrame();
  base::TimeTicks play_time1 = Compositor().LastFrameTime();

  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /* hold_time=*/std::nullopt,
                    /* start_time=*/play_time1);

  // Deliver trigger activation to main thread.
  DoBeginFrame();

  cc::KeyframeModel* main_keyframe_model = GetMainKeyframeModel();
  TestKeyframeModel(main_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /*hold_time=*/std::nullopt,
                    /*start_time=*/play_time1);

  // Scroll out to trigger replay on the running animation.
  scroller_->scrollTo(nullptr, 0, 0);
  DoBeginFrame();
  base::TimeTicks play_time2 = Compositor().LastFrameTime();

  // Replay on a running animation with positive playback rate should reset it
  // to current time 0 and play it from the new start time, play_time2.
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /* hold_time=*/std::nullopt,
                    /* start_time=*/play_time2);

  // Deliver second trigger activation to main thread.
  DoBeginFrame();

  TestKeyframeModel(main_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /*hold_time=*/std::nullopt,
                    /*start_time=*/play_time2);
}

TEST_F(CompositorTimelineTriggerBehaviorTest,
       ReplayRunningNegativePlaybackRate) {
  Initialize("replay", "none");

  blink_animation_->setPlaybackRate(-1.0);
  // We need to sync the playback rate to the compositor.
  DoBeginFrame();

  cc::KeyframeModel* impl_keyframe_model = GetImplKeyframeModel();
  cc::KeyframeModel* main_keyframe_model = GetMainKeyframeModel();
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::PAUSED,
                    /* hold_time=*/base::TimeDelta(),
                    /* start_time=*/std::nullopt);

  // Trigger activation to make it running.
  source_->scrollIntoView(nullptr);
  DoBeginFrame();
  base::TimeTicks play_time1 = Compositor().LastFrameTime();

  TestKeyframeModel(
      impl_keyframe_model, gfx::KeyframeModel::RUNNING,
      /* hold_time=*/std::nullopt,
      /* start_time=*/
      play_time1 + base::Milliseconds(kAnimationDurationMilliSeconds));

  // Deliver trigger activation to main thread.
  DoBeginFrame();

  TestKeyframeModel(
      main_keyframe_model, gfx::KeyframeModel::RUNNING,
      /*hold_time=*/std::nullopt,
      /*start_time=*/
      play_time1 + base::Milliseconds(kAnimationDurationMilliSeconds));

  // Scroll out to re-arm the trigger.
  scroller_->scrollTo(nullptr, 0, 0);
  DoBeginFrame();

  // Trigger activation again.
  source_->scrollIntoView(nullptr);
  DoBeginFrame();
  base::TimeTicks play_time2 = Compositor().LastFrameTime();

  // Replay on a running animation with negative playback rate should reset its
  // current time to the end, i.e. with new start time of play_time2 + duration.
  TestKeyframeModel(
      impl_keyframe_model, gfx::KeyframeModel::RUNNING,
      /* hold_time=*/std::nullopt,
      /* start_time=*/
      play_time2 + base::Milliseconds(kAnimationDurationMilliSeconds));

  // Deliver second trigger activation to main thread.
  DoBeginFrame();

  TestKeyframeModel(
      main_keyframe_model, gfx::KeyframeModel::RUNNING,
      /*hold_time=*/std::nullopt,
      /*start_time=*/
      play_time2 + base::Milliseconds(kAnimationDurationMilliSeconds));
}

TEST_F(CompositorTimelineTriggerBehaviorTest,
       ReplayFinishedNegativePlaybackRate) {
  Initialize("replay", "none");

  blink_animation_->setPlaybackRate(-1.0);
  // We need to sync the playback rate to the compositor.
  DoBeginFrame();

  cc::KeyframeModel* impl_keyframe_model = GetImplKeyframeModel();
  cc::KeyframeModel* main_keyframe_model = GetMainKeyframeModel();

  // Trigger activation to make it running.
  source_->scrollIntoView(nullptr);
  DoBeginFrame();
  base::TimeTicks play_time1 = Compositor().LastFrameTime();

  // It should start at end (500ms).
  TestKeyframeModel(
      impl_keyframe_model, gfx::KeyframeModel::RUNNING,
      /* hold_time=*/std::nullopt,
      /* start_time=*/
      play_time1 + base::Milliseconds(kAnimationDurationMilliSeconds));

  // Dispatch the trigger event to the main thread.
  DoBeginFrame();

  TestKeyframeModel(
      main_keyframe_model, gfx::KeyframeModel::RUNNING,
      /*hold_time=*/std::nullopt,
      /*start_time=*/
      play_time1 + base::Milliseconds(kAnimationDurationMilliSeconds));

  // Finish the animation.
  blink_animation_->finish();
  DoBeginFrame();

  // Get the new keyframe model after finish and commit.
  impl_keyframe_model = GetImplKeyframeModel();
  main_keyframe_model = GetMainKeyframeModel();

  // It should be finished (paused at 0 for negative playback rate).
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::PAUSED,
                    /* hold_time=*/base::TimeDelta(),
                    /* start_time=*/std::nullopt);

  // Scroll out to re-arm the trigger.
  scroller_->scrollTo(nullptr, 0, 0);
  DoBeginFrame();

  // Trigger activation again.
  source_->scrollIntoView(nullptr);
  DoBeginFrame();
  base::TimeTicks play_time2 = Compositor().LastFrameTime();

  // Replay on a finished animation with negative playback rate should reset it
  // to the end and play it backwards.
  TestKeyframeModel(
      impl_keyframe_model, gfx::KeyframeModel::RUNNING,
      /* hold_time=*/std::nullopt,
      /* start_time=*/
      play_time2 + base::Milliseconds(kAnimationDurationMilliSeconds));

  // Simulate main thread sync.
  DoBeginFrame();

  TestKeyframeModel(
      main_keyframe_model, gfx::KeyframeModel::RUNNING,
      /*hold_time=*/std::nullopt,
      /*start_time=*/
      play_time2 + base::Milliseconds(kAnimationDurationMilliSeconds));
}

TEST_F(CompositorTimelineTriggerBehaviorTest, PerformPlayOnceOnNewAnimation) {
  Initialize("play-once", "none");

  cc::KeyframeModel* impl_keyframe_model = GetImplKeyframeModel();
  cc::KeyframeModel* main_keyframe_model = GetMainKeyframeModel();

  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::PAUSED_EXCLUSIVE,
                    /* hold_time=*/base::TimeDelta(),
                    /* start_time=*/std::nullopt);

  // Simulate trigger activation.
  source_->scrollIntoView(nullptr);
  DoBeginFrame();
  base::TimeTicks start_time = Compositor().LastFrameTime();
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /* hold_time=*/std::nullopt,
                    /* start_time=*/start_time);
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kPaused);

  DoBeginFrame();
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kRunning);
  TestKeyframeModel(main_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /*hold_time=*/std::nullopt,
                    /*start_time=*/start_time);
}

TEST_F(CompositorTimelineTriggerBehaviorTest,
       PerformPlayOnceOnPausedAnimation) {
  Initialize("play-once", "none");

  // Pause the animation half way. Blink should create a cc::Animation to
  // replacement cc Animation waiting to be triggered.
  blink_animation_->pause(ASSERT_NO_EXCEPTION);
  blink_animation_->setCurrentTime(
      MakeGarbageCollected<V8CSSNumberish>(kAnimationDurationMilliSeconds / 2),
      ASSERT_NO_EXCEPTION);
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kPaused);
  DoBeginFrame();

  cc::KeyframeModel* impl_keyframe_model = GetImplKeyframeModel();
  cc::KeyframeModel* main_keyframe_model = GetMainKeyframeModel();

  TestKeyframeModel(
      impl_keyframe_model, gfx::KeyframeModel::PAUSED,
      /* hold_time=*/
      base::TimeDelta(base::Milliseconds(kAnimationDurationMilliSeconds / 2)),
      /* start_time=*/std::nullopt);

  source_->scrollIntoView(nullptr);
  DoBeginFrame();
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /* hold_time=*/std::nullopt,
                    /*start_time=*/Compositor().LastFrameTime() -
                        base::Milliseconds(kAnimationDurationMilliSeconds / 2));
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kPaused);

  DoBeginFrame();
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kRunning);
  TestKeyframeModel(main_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /*hold_time=*/std::nullopt,
                    /*start_time=*/impl_keyframe_model->start_time());
}

TEST_F(CompositorTimelineTriggerBehaviorTest,
       PerformPlayOnceOnFinishedAnimation) {
  Initialize("play-once", "none");

  // Finish the animation. Blink should create a cc::Animation to replacement
  // cc Animation waiting to be triggered.
  blink_animation_->finish(ASSERT_NO_EXCEPTION);
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kFinished);
  DoBeginFrame();

  cc::KeyframeModel* impl_keyframe_model = GetImplKeyframeModel();
  cc::KeyframeModel* main_keyframe_model = GetMainKeyframeModel();

  TestKeyframeModel(
      impl_keyframe_model, gfx::KeyframeModel::PAUSED,
      /* hold_time=*/
      base::TimeDelta(base::Milliseconds(kAnimationDurationMilliSeconds)),
      /* start_time=*/std::nullopt);

  source_->scrollIntoView(nullptr);
  DoBeginFrame();
  TestKeyframeModel(
      impl_keyframe_model, gfx::KeyframeModel::PAUSED,
      /* hold_time=*/
      base::TimeDelta(base::Milliseconds(kAnimationDurationMilliSeconds)),
      /* start_time=*/std::nullopt);
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kFinished);

  DoBeginFrame();
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kFinished);
  TestKeyframeModel(
      main_keyframe_model, gfx::KeyframeModel::PAUSED,
      /*hold_time=*/
      base::TimeDelta(base::Milliseconds(kAnimationDurationMilliSeconds)),
      /*start_time=*/std::nullopt);
}

TEST_F(CompositorTimelineTriggerBehaviorTest,
       PerformPlayForwardsOnFinishedPositive) {
  Initialize("play-forwards", "none");

  // Finish the animation. Blink should create a cc::Animation to replacement
  // cc Animation waiting to be triggered.
  blink_animation_->finish(ASSERT_NO_EXCEPTION);
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kFinished);
  DoBeginFrame();

  cc::KeyframeModel* impl_keyframe_model = GetImplKeyframeModel();
  cc::KeyframeModel* main_keyframe_model = GetMainKeyframeModel();

  TestKeyframeModel(
      impl_keyframe_model, gfx::KeyframeModel::PAUSED,
      /* hold_time=*/
      base::TimeDelta(base::Milliseconds(kAnimationDurationMilliSeconds)),
      /* start_time=*/std::nullopt);

  source_->scrollIntoView(nullptr);
  DoBeginFrame();
  TestKeyframeModel(
      impl_keyframe_model, gfx::KeyframeModel::PAUSED,
      /* hold_time=*/
      base::TimeDelta(base::Milliseconds(kAnimationDurationMilliSeconds)),
      /* start_time=*/std::nullopt);

  DoBeginFrame();
  main_keyframe_model = GetMainKeyframeModel();
  TestKeyframeModel(
      main_keyframe_model, gfx::KeyframeModel::PAUSED,
      /*hold_time=*/
      base::TimeDelta(base::Milliseconds(kAnimationDurationMilliSeconds)),
      /*start_time=*/std::nullopt);
}

TEST_F(CompositorTimelineTriggerBehaviorTest,
       PerformPlayForwardsOnFinishedNegative) {
  Initialize("play-forwards", "none");

  // Set playback rate to negative and finish.
  blink_animation_->updatePlaybackRate(-1, ASSERT_NO_EXCEPTION);
  blink_animation_->finish(ASSERT_NO_EXCEPTION);
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kFinished);
  DoBeginFrame();

  cc::KeyframeModel* impl_keyframe_model = GetImplKeyframeModel();
  cc::KeyframeModel* main_keyframe_model = GetMainKeyframeModel();

  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::PAUSED,
                    /* hold_time=*/base::TimeDelta(),
                    /* start_time=*/std::nullopt);
  EXPECT_EQ(impl_keyframe_model->playback_rate(), -1);

  source_->scrollIntoView(nullptr);
  DoBeginFrame();
  base::TimeTicks trigger_time = Compositor().LastFrameTime();
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /* hold_time=*/std::nullopt,
                    /* start_time=*/trigger_time);
  EXPECT_EQ(impl_keyframe_model->playback_rate(), 1);

  DoBeginFrame();
  TestKeyframeModel(main_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /*hold_time=*/std::nullopt,
                    /*start_time=*/trigger_time);
  EXPECT_EQ(main_keyframe_model->playback_rate(), 1);
}

TEST_F(CompositorTimelineTriggerBehaviorTest,
       PerformPlayBackwardsOnFinishedPositive) {
  Initialize("play-backwards", "none");

  // Finish the animation (finished at end, rate = 1).
  blink_animation_->finish(ASSERT_NO_EXCEPTION);
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kFinished);
  DoBeginFrame();

  cc::KeyframeModel* impl_keyframe_model = GetImplKeyframeModel();
  cc::KeyframeModel* main_keyframe_model = GetMainKeyframeModel();

  TestKeyframeModel(
      impl_keyframe_model, gfx::KeyframeModel::PAUSED,
      /* hold_time=*/
      base::TimeDelta(base::Milliseconds(kAnimationDurationMilliSeconds)),
      /* start_time=*/std::nullopt);
  EXPECT_EQ(impl_keyframe_model->playback_rate(), 1);

  source_->scrollIntoView(nullptr);
  DoBeginFrame();
  base::TimeTicks trigger_time = Compositor().LastFrameTime();
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /* hold_time=*/std::nullopt,
                    /* start_time=*/trigger_time +
                        base::Milliseconds(kAnimationDurationMilliSeconds));
  EXPECT_EQ(impl_keyframe_model->playback_rate(), -1);

  DoBeginFrame();
  TestKeyframeModel(main_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /*hold_time=*/std::nullopt,
                    /*start_time=*/trigger_time +
                        base::Milliseconds(kAnimationDurationMilliSeconds));
  EXPECT_EQ(main_keyframe_model->playback_rate(), -1);
}

TEST_F(CompositorTimelineTriggerBehaviorTest,
       PerformPlayBackwardsOnFinishedNegative) {
  Initialize("play-backwards", "none");

  // Set playback rate to negative and finish. (Finished at start).
  blink_animation_->updatePlaybackRate(-1, ASSERT_NO_EXCEPTION);
  blink_animation_->finish(ASSERT_NO_EXCEPTION);
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kFinished);
  DoBeginFrame();

  cc::KeyframeModel* impl_keyframe_model = GetImplKeyframeModel();
  cc::KeyframeModel* main_keyframe_model = GetMainKeyframeModel();

  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::PAUSED,
                    /* hold_time=*/base::TimeDelta(),
                    /* start_time=*/std::nullopt);
  EXPECT_EQ(impl_keyframe_model->playback_rate(), -1);

  source_->scrollIntoView(nullptr);
  DoBeginFrame();
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::PAUSED,
                    /* hold_time=*/base::TimeDelta(),
                    /* start_time=*/std::nullopt);
  EXPECT_EQ(impl_keyframe_model->playback_rate(), -1);

  DoBeginFrame();
  main_keyframe_model = GetMainKeyframeModel();
  TestKeyframeModel(main_keyframe_model, gfx::KeyframeModel::PAUSED,
                    /*hold_time=*/base::TimeDelta(),
                    /*start_time=*/std::nullopt);
  EXPECT_EQ(main_keyframe_model->playback_rate(), -1);
}

TEST_F(CompositorTimelineTriggerBehaviorTest,
       PerformPlayBackwardsOnRunningPositive) {
  Initialize("play-backwards", "none");

  // Play the animation.
  blink_animation_->play(ASSERT_NO_EXCEPTION);

  DoBeginFrame();
  cc::KeyframeModel* impl_keyframe_model = GetImplKeyframeModel();
  // Record start time picked up in the last impl frame.
  base::TimeTicks play_start_time = Compositor().LastFrameTime();

  DoBeginFrame();

  // Main and impl should have the same start time.
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /* hold_time=*/std::nullopt,
                    /* start_time=*/play_start_time);
  EXPECT_EQ(impl_keyframe_model->playback_rate(), 1);

  cc::KeyframeModel* main_keyframe_model = GetMainKeyframeModel();
  TestKeyframeModel(main_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /* hold_time=*/std::nullopt,
                    /* start_time=*/play_start_time);
  EXPECT_EQ(main_keyframe_model->playback_rate(), 1);

  // Trigger activation.
  source_->scrollIntoView(nullptr);
  DoBeginFrame();

  base::TimeTicks trigger_time = Compositor().LastFrameTime();
  base::TimeDelta current_time_to_match = trigger_time - play_start_time;

  // The impl keyframe model should now be reversed with its start time ahead of
  // |trigger_time| by the current time at the time of activation.
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /* hold_time=*/std::nullopt,
                    /* start_time=*/trigger_time + current_time_to_match);
  EXPECT_EQ(impl_keyframe_model->playback_rate(), -1);
  EXPECT_EQ(impl_keyframe_model->CalculateCurrentTime(
                trigger_time, impl_keyframe_model->playback_rate()),
            current_time_to_match);

  // Deliver trigger event to main thread.
  DoBeginFrame();

  // The main thread keyframe model should also be reversed after the sync.
  TestKeyframeModel(main_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /* hold_time=*/std::nullopt,
                    /* start_time=*/trigger_time + current_time_to_match);
  EXPECT_EQ(main_keyframe_model->playback_rate(), -1);
  EXPECT_EQ(main_keyframe_model->CalculateCurrentTime(
                trigger_time, main_keyframe_model->playback_rate()),
            current_time_to_match);
}

TEST_F(CompositorTimelineTriggerBehaviorTest,
       PerformPlayForwardsOnRunningNegative) {
  Initialize("play-forwards", "none");

  // Reverse the animation to get it playing backwards.
  // TODO(crbug.com/521374290): We should be able to just call reverse here.
  blink_animation_->updatePlaybackRate(-1);
  blink_animation_->play(ASSERT_NO_EXCEPTION);
  DoBeginFrame();

  cc::KeyframeModel* impl_keyframe_model = GetImplKeyframeModel();
  cc::KeyframeModel* main_keyframe_model = GetMainKeyframeModel();

  base::TimeTicks frame_time_at_start = Compositor().LastFrameTime();
  // Negative playback rate pushes the start time ahead.
  base::TimeTicks play_start_time =
      frame_time_at_start + base::Milliseconds(kAnimationDurationMilliSeconds);

  // Test the keyframe models after Frame 4 (before trigger).
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /* hold_time=*/std::nullopt,
                    /* start_time=*/play_start_time);
  EXPECT_EQ(impl_keyframe_model->playback_rate(), -1);

  DoBeginFrame();
  TestKeyframeModel(main_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /* hold_time=*/std::nullopt,
                    /* start_time=*/play_start_time);
  EXPECT_EQ(main_keyframe_model->playback_rate(), -1);

  // Trigger activation.
  source_->scrollIntoView(nullptr);
  DoBeginFrame();

  base::TimeTicks trigger_time = Compositor().LastFrameTime();
  base::TimeDelta current_time_to_match = play_start_time - trigger_time;

  // On Impl thread, it should now be running forwards.
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /* hold_time=*/std::nullopt,
                    /* start_time=*/trigger_time - current_time_to_match);
  EXPECT_EQ(impl_keyframe_model->playback_rate(), 1);
  EXPECT_EQ(impl_keyframe_model->CalculateCurrentTime(
                trigger_time, impl_keyframe_model->playback_rate()),
            current_time_to_match);

  // Deliver trigger event to main thread.
  DoBeginFrame();

  // On Main thread, it should also be running forwards with same start time.
  TestKeyframeModel(main_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /* hold_time=*/std::nullopt,
                    /* start_time=*/trigger_time - current_time_to_match);
  EXPECT_EQ(main_keyframe_model->playback_rate(), 1);
  EXPECT_EQ(main_keyframe_model->CalculateCurrentTime(
                trigger_time, main_keyframe_model->playback_rate()),
            current_time_to_match);
}

TEST_F(CompositorTimelineTriggerBehaviorTest, PerformResetOnRunningPositive) {
  Initialize("reset", "none");

  // Play the animation.
  blink_animation_->play(ASSERT_NO_EXCEPTION);
  DoBeginFrame();

  cc::KeyframeModel* impl_keyframe_model = GetImplKeyframeModel();
  cc::KeyframeModel* main_keyframe_model = GetMainKeyframeModel();

  base::TimeTicks play_start_time = Compositor().LastFrameTime();
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /* hold_time=*/std::nullopt,
                    /* start_time=*/play_start_time);

  DoBeginFrame();
  TestKeyframeModel(main_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /* hold_time=*/std::nullopt,
                    /* start_time=*/play_start_time);

  // Trigger activation (reset).
  source_->scrollIntoView(nullptr);
  DoBeginFrame();

  // On Impl thread, it should still be running (reset is not handled on
  // compositor) until the next commit.
  // TODO(451238244): Implement reset on the compositor thread.
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /* hold_time=*/std::nullopt,
                    /* start_time=*/play_start_time);

  // Deliver trigger activation to main thread. Main thread resets (pauses at 0)
  // and commits recreated keyframe model to CC.
  DoBeginFrame();

  // Verify blink animation current time is 0.
  EXPECT_NEAR(blink_animation_->CurrentTimeInternal().value().InMillisecondsF(),
              0.0, 1.0);
  EXPECT_TRUE(blink_animation_->PausedForTrigger());

  // Get pointers again because they will have been recreated.
  impl_keyframe_model = GetImplKeyframeModel();
  main_keyframe_model = GetMainKeyframeModel();

  // Both should be PAUSED_EXCLUSIVE at 0.
  TestKeyframeModel(main_keyframe_model, gfx::KeyframeModel::PAUSED_EXCLUSIVE,
                    /* hold_time=*/base::TimeDelta(),
                    /* start_time=*/std::nullopt);
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::PAUSED_EXCLUSIVE,
                    /* hold_time=*/base::TimeDelta(),
                    /* start_time=*/std::nullopt);
}

TEST_F(CompositorTimelineTriggerBehaviorTest, PerformResetOnRunningNegative) {
  Initialize("reset", "none");

  // Play the animation backwards.
  blink_animation_->updatePlaybackRate(-1);
  blink_animation_->play(ASSERT_NO_EXCEPTION);
  DoBeginFrame();

  cc::KeyframeModel* impl_keyframe_model = GetImplKeyframeModel();
  cc::KeyframeModel* main_keyframe_model = GetMainKeyframeModel();

  base::TimeTicks frame_time_at_start = Compositor().LastFrameTime();
  base::TimeTicks play_start_time =
      frame_time_at_start + base::Milliseconds(kAnimationDurationMilliSeconds);

  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /* hold_time=*/std::nullopt,
                    /* start_time=*/play_start_time);
  EXPECT_EQ(impl_keyframe_model->playback_rate(), -1);

  DoBeginFrame();
  TestKeyframeModel(main_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /* hold_time=*/std::nullopt,
                    /* start_time=*/play_start_time);
  EXPECT_EQ(main_keyframe_model->playback_rate(), -1);

  // Trigger activation (reset).
  source_->scrollIntoView(nullptr);
  DoBeginFrame();

  // On Impl thread, it should still be running (reset is not handled on
  // compositor) until the next commit.
  // TODO(451238244): Implement reset on the compositor thread.
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /* hold_time=*/std::nullopt,
                    /* start_time=*/play_start_time);

  // Deliver trigger activation to main thread.
  DoBeginFrame();

  // Verify blink animation current time is effect end.
  EXPECT_NEAR(blink_animation_->CurrentTimeInternal().value().InMillisecondsF(),
              kAnimationDurationMilliSeconds, 1.0);
  EXPECT_TRUE(blink_animation_->PausedForTrigger());

  // Re-evaluate pointers because they might have been recreated.
  impl_keyframe_model = GetImplKeyframeModel();
  main_keyframe_model = GetMainKeyframeModel();

  // Both should be PAUSED_EXCLUSIVE at effect end.
  TestKeyframeModel(
      main_keyframe_model, gfx::KeyframeModel::PAUSED_EXCLUSIVE,
      /* hold_time=*/base::Milliseconds(kAnimationDurationMilliSeconds),
      /* start_time=*/std::nullopt);
  TestKeyframeModel(
      impl_keyframe_model, gfx::KeyframeModel::PAUSED_EXCLUSIVE,
      /* hold_time=*/base::Milliseconds(kAnimationDurationMilliSeconds),
      /* start_time=*/std::nullopt);
}

TEST_F(CompositorTimelineTriggerBehaviorTest, PerformResetOnFinishedPositive) {
  Initialize("reset", "none");

  // Finish the animation.
  blink_animation_->finish(ASSERT_NO_EXCEPTION);
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kFinished);
  DoBeginFrame();

  cc::KeyframeModel* impl_keyframe_model = GetImplKeyframeModel();
  cc::KeyframeModel* main_keyframe_model = GetMainKeyframeModel();

  TestKeyframeModel(
      impl_keyframe_model, gfx::KeyframeModel::PAUSED,
      /* hold_time=*/
      base::TimeDelta(base::Milliseconds(kAnimationDurationMilliSeconds)),
      /* start_time=*/std::nullopt);

  // Trigger activation (reset).
  source_->scrollIntoView(nullptr);
  DoBeginFrame();

  // On Impl thread, it should still be PAUSED (reset is not handled on
  // compositor) until the next commit.
  // TODO(451238244): Implement reset on the compositor thread.
  TestKeyframeModel(
      impl_keyframe_model, gfx::KeyframeModel::PAUSED,
      /* hold_time=*/
      base::TimeDelta(base::Milliseconds(kAnimationDurationMilliSeconds)),
      /* start_time=*/std::nullopt);

  // Deliver trigger activation to main thread.
  DoBeginFrame();

  // Verify blink animation current time is 0.
  EXPECT_NEAR(blink_animation_->CurrentTimeInternal().value().InMillisecondsF(),
              0.0, 1.0);
  EXPECT_TRUE(blink_animation_->PausedForTrigger());

  // Re-evaluate pointers because they might have been recreated.
  impl_keyframe_model = GetImplKeyframeModel();
  main_keyframe_model = GetMainKeyframeModel();

  // Both should be PAUSED_EXCLUSIVE at 0.
  TestKeyframeModel(main_keyframe_model, gfx::KeyframeModel::PAUSED_EXCLUSIVE,
                    /* hold_time=*/base::TimeDelta(),
                    /* start_time=*/std::nullopt);
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::PAUSED_EXCLUSIVE,
                    /* hold_time=*/base::TimeDelta(),
                    /* start_time=*/std::nullopt);
}

TEST_F(CompositorTimelineTriggerBehaviorTest, PerformResetOnFinishedNegative) {
  Initialize("reset", "none");

  // Finish the animation backwards.
  blink_animation_->updatePlaybackRate(-1);
  blink_animation_->finish(ASSERT_NO_EXCEPTION);
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kFinished);
  DoBeginFrame();

  cc::KeyframeModel* impl_keyframe_model = GetImplKeyframeModel();
  cc::KeyframeModel* main_keyframe_model = GetMainKeyframeModel();

  // For negative playback rate, finishing puts it at 0.
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::PAUSED,
                    /* hold_time=*/base::TimeDelta(),
                    /* start_time=*/std::nullopt);

  // Trigger activation (reset).
  source_->scrollIntoView(nullptr);
  DoBeginFrame();

  // On Impl thread, it should still be PAUSED (reset is not handled on
  // compositor) until the next commit.
  // TODO(451238244): Implement reset on the compositor thread.
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::PAUSED,
                    /* hold_time=*/base::TimeDelta(),
                    /* start_time=*/std::nullopt);

  // Deliver trigger activation to main thread.
  DoBeginFrame();

  // Verify blink animation current time is effect end.
  EXPECT_NEAR(blink_animation_->CurrentTimeInternal().value().InMillisecondsF(),
              kAnimationDurationMilliSeconds, 1.0);
  EXPECT_TRUE(blink_animation_->PausedForTrigger());

  // Re-evaluate pointers because they might have been recreated.
  impl_keyframe_model = GetImplKeyframeModel();
  main_keyframe_model = GetMainKeyframeModel();

  // Both should be PAUSED_EXCLUSIVE at effect end.
  TestKeyframeModel(
      main_keyframe_model, gfx::KeyframeModel::PAUSED_EXCLUSIVE,
      /* hold_time=*/base::Milliseconds(kAnimationDurationMilliSeconds),
      /* start_time=*/std::nullopt);
  TestKeyframeModel(
      impl_keyframe_model, gfx::KeyframeModel::PAUSED_EXCLUSIVE,
      /* hold_time=*/base::Milliseconds(kAnimationDurationMilliSeconds),
      /* start_time=*/std::nullopt);
}

TEST_F(CompositorTimelineTriggerBehaviorTest, PlayReset) {
  Initialize("play", "reset");

  cc::KeyframeModel* impl_keyframe_model = GetImplKeyframeModel();
  cc::KeyframeModel* main_keyframe_model = GetMainKeyframeModel();

  // Scroll to trigger play.
  source_->scrollIntoView(nullptr);

  // commit scroll to CC, CC starts playing.
  DoBeginFrame();
  base::TimeTicks play_start_time = Compositor().LastFrameTime();
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /*hold_time=*/std::nullopt,
                    /*start_time=*/play_start_time);
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kPaused);

  // notify main thread of trigger activation, blink animation starts playing.
  DoBeginFrame();
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /*hold_time=*/std::nullopt,
                    /*start_time=*/play_start_time);
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kRunning);

  // Scroll to trigger reset.
  scroller_->scrollTo(nullptr, 0, 0);

  // commit scroll to CC, CC deactivates trigger.
  // However, since reset is no-op on CC, it should still be running on CC until
  // the next commit.
  // TODO(451238244): Implement reset on the compositor thread.
  DoBeginFrame();
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /*hold_time=*/std::nullopt,
                    /*start_time=*/play_start_time);
  // Main thread hasn't received the event yet.
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kRunning);
  TestKeyframeModel(main_keyframe_model, gfx::KeyframeModel::RUNNING,
                    /*hold_time=*/std::nullopt,
                    /*start_time=*/impl_keyframe_model->start_time());

  // Ensure current time has advanced.
  EXPECT_GT(blink_animation_->CurrentTimeInternal().value().InMillisecondsF(),
            0.0);

  // notify main thread of trigger deactivation, main performs reset (pauses at
  // 0), commits to CC. CC should now also be paused at 0.
  DoBeginFrame();
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kPaused);
  // Verify blink animation current time is 0.
  EXPECT_NEAR(blink_animation_->CurrentTimeInternal().value().InMillisecondsF(),
              0.0, 1.0);
  EXPECT_TRUE(blink_animation_->PausedForTrigger());

  impl_keyframe_model = GetImplKeyframeModel();
  main_keyframe_model = GetMainKeyframeModel();

  // On Main thread, it should be PAUSED_EXCLUSIVE at 0.
  TestKeyframeModel(main_keyframe_model, gfx::KeyframeModel::PAUSED_EXCLUSIVE,
                    /* hold_time=*/base::TimeDelta(),
                    /* start_time=*/std::nullopt);

  // On Impl thread, it should also be PAUSED_EXCLUSIVE at 0 (synced from main).
  TestKeyframeModel(impl_keyframe_model, gfx::KeyframeModel::PAUSED_EXCLUSIVE,
                    /* hold_time=*/base::TimeDelta(),
                    /* start_time=*/std::nullopt);
}

TEST_F(CompositorAnimationTriggerTest,
       TriggeredSourceKeepsInheritanceWhileFinished) {
  ScopedTrackAnimatedSourcesForTest track_animated_sources(true);
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <!doctype html>
    <style>
      div {
        width: 100px;
        height: 100px;
        will-change: opacity;
      }
      @keyframes fade {
        from { opacity: 0.2; }
        to { opacity: 0.8; }
      }
      #source {
        animation: fade 1s;
        timeline-trigger: --trigger view();
        animation-trigger: --trigger replay;
      }
      #target {
        opacity: inherit;
      }
    </style>
    <div id=source><div id=target></div></div>
  )HTML");
  Compositor().BeginFrame();
  Animation* source = GetElement("source")->getAnimations()[0];
  EXPECT_FALSE(source->HasActiveAnimationsOnCompositor());

  // Once finished, target no longer inherits from source, but the recorded
  // inheritance still keeps the replayed animation off the compositor.
  source->finish(ASSERT_NO_EXCEPTION);
  Compositor().BeginFrame();
  EXPECT_FALSE(source->HasActiveAnimationsOnCompositor());
  EXPECT_EQ(source->GetCompositingDecisionState().disposition,
            CompositorAnimations::kUnsupportedInheritance);
}

// The main thread receives a compositor trigger event at the start of its next
// main frame, before "update animations and send events". The event takes
// effect after that step, so that if the animation reached its end by then, its
// finish event listeners and finished promise callbacks run first.
class CompositorTimelineTriggerFinishRaceTest
    : public CompositorTimelineTriggerBehaviorTest {
 public:
  // The finish event listener cancels the animation, so that the animation's
  // state shows whether the listener ran before the trigger acted.
  void ObserveFinish() {
    ClassicScript::CreateUnspecifiedScript(R"JS(
      window.finishEventCount = 0;
      window.finishedPromiseFulfilled = false;
      window.currentTimeOnFinish = -1;
      const anim = document.getElementById('target').getAnimations()[0];
      anim.finished.then(() => { window.finishedPromiseFulfilled = true; });
      anim.addEventListener('finish', () => {
        window.finishEventCount++;
        window.currentTimeOnFinish = anim.currentTime;
        anim.cancel();
      });
    )JS")
        ->RunScript(&Window());
  }

  double EvaluateNumber(const char* expression) {
    ScriptState* script_state =
        ToScriptStateForMainWorld(GetDocument().GetFrame());
    ScriptState::Scope scope(script_state);
    return ClassicScript::CreateUnspecifiedScript(expression)
        ->RunScriptAndReturnValue(&Window())
        .GetSuccessValue()
        ->ToNumber(script_state->GetContext())
        .ToLocalChecked()
        ->Value();
  }

  // Scrolls the source into or out of view, and runs a frame in which the
  // compositor trigger observes the scroll. The main thread receives the
  // trigger's activation or deactivation at the start of the next frame.
  void ScrollToActivate() {
    source_->scrollIntoView(nullptr);
    Compositor().BeginFrame(0.016);
  }
  void ScrollToDeactivate() {
    scroller_->scrollTo(nullptr, 0, 0);
    Compositor().BeginFrame(0.016);
  }
};

// The main thread receives a replay in the frame in which it observes that the
// animation finished. The finish event listeners and finished promise callbacks
// run first.
TEST_F(CompositorTimelineTriggerFinishRaceTest,
       ReplayAfterEndRunsFinishNotificationFirst) {
  Initialize("play", "replay");
  ObserveFinish();

  // The compositor starts the 500ms animation.
  ScrollToActivate();

  // The main thread receives the activation. The current time is now ~450ms.
  Compositor().BeginFrame(0.45);

  // Scroll out of the trigger range. The current time is now ~466ms, before the
  // animation's end.
  ScrollToDeactivate();

  // The current time is now ~530ms (450ms + 16ms + 64ms). In this frame, the
  // main thread receives the deactivation and sees that the animation finished.
  // The finish listener runs before the replay.
  Compositor().BeginFrame(0.064);

  EXPECT_EQ(EvaluateNumber("window.finishEventCount"), 1);
  EXPECT_EQ(EvaluateNumber("window.finishedPromiseFulfilled"), 1);
  EXPECT_NEAR(EvaluateNumber("window.currentTimeOnFinish"), 500, 0.001);
  // The finish listener cancelled the animation before the replay.
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kIdle);
}

// A style update forced before "update animations and send events" doesn't run
// the trigger's behavior before the finish event listeners and finished promise
// callbacks.
TEST_F(CompositorTimelineTriggerFinishRaceTest,
       ReplayAfterEndWaitsForFinishDespiteForcedStyleUpdate) {
  Initialize("play", "replay");
  ObserveFinish();

  // The compositor starts the 500ms animation.
  ScrollToActivate();

  // The main thread receives the activation. The current time is now ~450ms.
  Compositor().BeginFrame(0.45);

  // Scroll out of the trigger range. The current time is now ~466ms, before the
  // animation's end.
  ScrollToDeactivate();

  // A scroll event listener forces a style update. Scroll events are dispatched
  // before "update animations and send events".
  ClassicScript::CreateUnspecifiedScript(R"JS(
    window.scrollEventCount = 0;
    document.getElementById('scroller').addEventListener('scroll', () => {
      window.scrollEventCount++;
      document.getElementById('target').getBoundingClientRect();
    });
  )JS")
      ->RunScript(&Window());

  // Scroll by a pixel, staying out of the trigger range, so that the next frame
  // dispatches a scroll event.
  scroller_->setScrollTop(scroller_->scrollTop() + 1);

  // The current time is now ~530ms (450ms + 16ms + 64ms). In this frame, the
  // main thread receives the deactivation, the scroll event listener forces a
  // style update, and then the main thread sees that the animation finished.
  // The forced style update doesn't run the replay, so the finish listener
  // still runs before the replay.
  Compositor().BeginFrame(0.064);

  EXPECT_EQ(EvaluateNumber("window.scrollEventCount"), 1);
  EXPECT_EQ(EvaluateNumber("window.finishEventCount"), 1);
  EXPECT_EQ(EvaluateNumber("window.finishedPromiseFulfilled"), 1);
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kIdle);
}

// Cancelling a CSS animation detaches it from its trigger, and the next trigger
// attachment update doesn't attach it again.
TEST_F(CompositorTimelineTriggerBehaviorTest, CancelDetachesFromTrigger) {
  Initialize("play", "none");
  blink_animation_->cancel();
  DoBeginFrame();
  EXPECT_TRUE(blink_trigger_->BehaviorMapForTest().empty());
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kIdle);
}

// Style updates, including ones that change animation-trigger, don't attach a
// cancelled CSS animation to its trigger again.
TEST_F(CompositorTimelineTriggerBehaviorTest,
       StyleUpdateDoesNotReattachCancelledAnimation) {
  Initialize("play", "none");
  blink_animation_->cancel();
  DoBeginFrame();
  ASSERT_TRUE(blink_trigger_->BehaviorMapForTest().empty());

  // This style update re-applies animation-trigger.
  target_->SetInlineStyleProperty(CSSPropertyID::kBackgroundColor, "blue");
  DoBeginFrame();
  EXPECT_TRUE(blink_trigger_->BehaviorMapForTest().empty());

  // This style update also updates the animation.
  target_->SetInlineStyleProperty(CSSPropertyID::kAnimationDuration, "1s");
  DoBeginFrame();
  EXPECT_TRUE(blink_trigger_->BehaviorMapForTest().empty());

  // This style update changes animation-trigger.
  target_->SetInlineStyleProperty(CSSPropertyID::kAnimationTrigger,
                                  "--trigger replay");
  DoBeginFrame();
  EXPECT_TRUE(blink_trigger_->BehaviorMapForTest().empty());
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kIdle);
}

TEST_F(CompositorTimelineTriggerBehaviorTest,
       StartTriggeredAnimationOnCompositorRejectsPendingCancel) {
  Initialize("play", "none");
  ASSERT_TRUE(blink_animation_->HasActiveAnimationsOnCompositor());

  target_->SetInlineStyleProperty(CSSPropertyID::kTransform, CSSValueID::kNone,
                                  /*important=*/true);
  GetDocument().UpdateStyleAndLayoutTree();
  ASSERT_TRUE(blink_animation_->CompositorPendingCancel());
  ASSERT_NE(blink_animation_->GetCompositorAnimation(), nullptr);

  EXPECT_FALSE(blink_animation_->StartTriggeredAnimationOnCompositor(
      GetDocument().View()->GetPaintArtifactCompositor()));
  EXPECT_TRUE(blink_animation_->CompositorPendingCancel());
}

// Regression test for crbug.com/593904839: a compositor trigger activation
// must not overwrite a pending cancel (e.g. from an !important override)
// queued before the activation notification runs.
TEST_F(CompositorTimelineTriggerBehaviorTest,
       PendingCancelNotOverwrittenByCompositorTriggerActivation) {
  Initialize("play", "none");
  ASSERT_TRUE(blink_animation_->HasActiveAnimationsOnCompositor());

  // Scroll into the activation range so the impl trigger queues an activation
  // notification before Blink executes it on the next frame.
  source_->scrollIntoView(nullptr);
  DoBeginFrame();
  ASSERT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kPaused);

  // Override transform with !important before the notification runs, queuing a
  // pending cancel of the composited animation.
  target_->SetInlineStyleProperty(CSSPropertyID::kTransform, CSSValueID::kNone,
                                  /*important=*/true);
  GetDocument().UpdateStyleAndLayoutTree();
  ASSERT_TRUE(blink_animation_->CompositorPendingCancel());
  ASSERT_FALSE(blink_animation_->HasActiveAnimationsOnCompositor());

  // Next frame executes the trigger notification and PreCommit. The pending
  // cancel must survive so the cc::Animation is torn down.
  DoBeginFrame();
  EXPECT_EQ(blink_animation_->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kRunning);
  EXPECT_FALSE(blink_animation_->HasActiveAnimationsOnCompositor());
  EXPECT_EQ(blink_animation_->GetCompositorAnimation(), nullptr);
  EXPECT_TRUE(GetMainCcTrigger()->GetAnimationDataForTest().empty());
}

TEST_F(CompositorAnimationTriggerTest, InactiveTimeline) {
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
     @keyframes anim {
        from { opacity: 0; }
        to { opacity: 1; }
      }
      #target {
        animation: anim 1s both;
        width: 100px; height: 50px; background: blue;
        timeline-trigger: --trigger scroll(self);
        animation-trigger: --trigger play;
      }
    </style>
    <div id='target'></div>
  )HTML");

  Compositor().BeginFrame();

  Element* target = GetElement("target");
  ASSERT_NE(target, nullptr);
  ASSERT_NE(target->NamedTriggers(), nullptr);
  ASSERT_FALSE(target->NamedTriggers()->empty());

  TimelineTrigger* trigger =
      DynamicTo<TimelineTrigger>(target->NamedTriggers()->begin()->value.Get());
  ASSERT_NE(trigger, nullptr);

  EXPECT_FALSE(trigger->Timeline()->IsActive());
  EXPECT_EQ(trigger->CompositorTrigger(), nullptr);
}

TEST_F(CompositorAnimationTriggerTest,
       InactiveMainTimelineCompositorUpdateSkipped) {
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      #scroller {
        width: 100px;
        height: 200px;
        overflow: scroll;
      }
      #content {
        height: 300px;
      }
      @keyframes anim {
        from { opacity: 0; }
        to { opacity: 1; }
      }
      #target {
        width: 100px;
        height: 50px;
        background: blue;
      }
      #target.trigger-active {
        animation: anim 1s both;
        timeline-trigger: --trigger scroll(nearest);
        animation-trigger: --trigger play;
      }
    </style>
    <div id='scroller'>
      <div id='content'></div>
      <div id='target' class='trigger-active'></div>
    </div>
  )HTML");

  Compositor().BeginFrame();

  Element* scroller = GetElement("scroller");
  Element* target = GetElement("target");

  // Verify active and composited.
  TimelineTrigger* trigger =
      DynamicTo<TimelineTrigger>(target->NamedTriggers()->begin()->value.Get());
  EXPECT_TRUE(trigger->Timeline()->IsActive());
  EXPECT_NE(trigger->CompositorTrigger(), nullptr);

  // Remove animation to destroy compositor trigger.
  target->removeAttribute(html_names::kClassAttr);
  Compositor().BeginFrame();
  EXPECT_EQ(trigger->CompositorTrigger(), nullptr);

  // Make timeline inactive AND restore trigger.
  scroller->setAttribute(html_names::kStyleAttr,
                         AtomicString("display: none;"));
  target->setAttribute(html_names::kClassAttr, AtomicString("trigger-active"));

  // Use kJavaScript to update layout but defer snapshotting, keeping the
  // compositor timeline offsets stale (active) while main thread is inactive.
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kJavaScript);

  // Trigger creation while mismatched.
  GetDocument().GetDocumentAnimations().UpdateAnimations(
      DocumentLifecycle::kLayoutClean, nullptr, false);
}

// Regression test for https://crbug.com/593915967.
TEST_F(CompositorAnimationTriggerTest, FinishedTriggeredRotationAxisAlignment) {
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      @keyframes rot {
        from { transform: rotate(0deg); }
        to { transform: rotate(45deg); }
      }
      #rotator {
        position: fixed;
        top: 50px;
        left: 50px;
        width: 200px;
        height: 200px;
        animation: rot 10s steps(1, start);
        animation-trigger: --trig replay;
      }
      #clip {
        width: 200px;
        height: 200px;
        overflow: hidden;
      }
      #child {
        width: 400px;
        height: 400px;
        background: red;
        will-change: transform;
      }
      #scroller {
        width: 100px;
        height: 100px;
        overflow-y: scroll;
      }
      .spacer {
        height: 400px;
      }
      #subject {
        height: 50px;
        timeline-trigger: --trig view() contain;
      }
    </style>
    <div id="rotator"><div id="clip"><div id="child"></div></div></div>
    <div id="scroller">
      <div class="spacer"></div>
      <div id="subject"></div>
      <div class="spacer"></div>
    </div>
    <script>
      document.getElementById('rotator').getAnimations()[0].finish();
    </script>
  )HTML");
  Compositor().BeginFrame();
  GetAnimationHostImpl()->PromoteScrollTimelinesPendingToActive();

  Element* rotator = GetElement("rotator");
  ASSERT_TRUE(rotator->GetElementAnimations());
  ASSERT_EQ(rotator->GetElementAnimations()->Animations().size(), 1u);
  Animation* anim = rotator->GetElementAnimations()->Animations().begin()->key;
  EXPECT_EQ(anim->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kFinished);
  const auto* transform = GetTransformNode(rotator);
  ASSERT_TRUE(transform);
  EXPECT_TRUE(transform->HasActiveTransformAnimation());
  EXPECT_FALSE(transform->TransformAnimationIsAxisAligned());
  EXPECT_FALSE(rotator->GetElementAnimations()->IsIdentityOrTranslation());
  EXPECT_TRUE(HasClipAxisAlignment());

  // Scroll the trigger subject into view so the trigger replays the rotation.
  RunScript("document.getElementById('scroller').scrollTop = 375;");
  Compositor().BeginFrame(0.016, /*raster=*/true);
  Compositor().BeginFrame(0.016, /*raster=*/true);

  EXPECT_EQ(anim->CalculateAnimationPlayState(),
            V8AnimationPlayState::Enum::kRunning);
  transform = GetTransformNode(rotator);
  ASSERT_TRUE(transform);
  EXPECT_TRUE(transform->HasActiveTransformAnimation());
  EXPECT_FALSE(transform->TransformAnimationIsAxisAligned());
  EXPECT_FALSE(rotator->GetElementAnimations()->IsIdentityOrTranslation());
  EXPECT_TRUE(HasClipAxisAlignment());
}

// Regression test for https://crbug.com/593915967.
TEST_F(CompositorAnimationTriggerTest,
       UnresolvedTriggerAttachmentAxisAlignment) {
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      @keyframes rot {
        from { transform: rotate(0deg); }
        to { transform: rotate(45deg); }
      }
      #rotator {
        width: 100px;
        height: 100px;
        animation: rot 10s steps(1, start);
        animation-trigger: --missing replay;
      }
    </style>
    <div id="rotator"></div>
    <script>
      document.getElementById('rotator').getAnimations()[0].finish();
    </script>
  )HTML");
  Compositor().BeginFrame();

  Element* rotator = GetElement("rotator");
  const auto* transform = GetTransformNode(rotator);
  ASSERT_TRUE(transform);
  EXPECT_TRUE(transform->HasActiveTransformAnimation());
  EXPECT_FALSE(transform->TransformAnimationIsAxisAligned());
  EXPECT_FALSE(rotator->GetElementAnimations()->IsIdentityOrTranslation());
}

// Regression test for https://crbug.com/593915967.
TEST_F(CompositorAnimationTriggerTest,
       CSSAnimationTriggerAddedAfterFirstPaint) {
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      @keyframes slide {
        from { transform: translateX(0px); }
        to { transform: translateX(10px); }
      }
      @keyframes rot {
        from { transform: rotate(0deg); }
        to { transform: rotate(45deg); }
      }
      #rotator {
        width: 100px;
        height: 100px;
        animation: slide 10s paused, rot 10s steps(1, start);
      }
      #clip {
        width: 100px;
        height: 100px;
        overflow: hidden;
      }
      #child {
        width: 200px;
        height: 200px;
        background: red;
        will-change: transform;
      }
      #scroller {
        width: 100px;
        height: 100px;
        overflow-y: scroll;
      }
      .spacer { height: 400px; }
      #subject {
        height: 50px;
        timeline-trigger: --trig view() contain;
      }
    </style>
    <div id="rotator"><div id="clip"><div id="child"></div></div></div>
    <div id="scroller">
      <div class="spacer"></div>
      <div id="subject"></div>
      <div class="spacer"></div>
    </div>
    <script>
      rotator.getAnimations()[1].finish();
    </script>
  )HTML");
  Compositor().BeginFrame();

  Element* rotator = GetElement("rotator");
  const auto* transform = GetTransformNode(rotator);
  ASSERT_TRUE(transform);
  EXPECT_TRUE(transform->HasActiveTransformAnimation());
  EXPECT_TRUE(transform->TransformAnimationIsAxisAligned());
  EXPECT_TRUE(rotator->GetElementAnimations()->IsIdentityOrTranslation());
  EXPECT_FALSE(HasClipAxisAlignment());

  // Attach a CSS animation-trigger to the finished rotation after first paint
  // while HasCurrentTransformAnimation is already true from `slide`.
  RunScript("rotator.style.animationTrigger = 'none, --trig replay';");
  Compositor().BeginFrame();

  transform = GetTransformNode(rotator);
  ASSERT_TRUE(transform);
  EXPECT_TRUE(transform->HasActiveTransformAnimation());
  EXPECT_FALSE(transform->TransformAnimationIsAxisAligned());
  EXPECT_FALSE(rotator->GetElementAnimations()->IsIdentityOrTranslation());
  EXPECT_TRUE(HasClipAxisAlignment());

  // Removing the CSS trigger restores axis alignment.
  RunScript("rotator.style.animationTrigger = 'none';");
  Compositor().BeginFrame();

  transform = GetTransformNode(rotator);
  ASSERT_TRUE(transform);
  EXPECT_TRUE(transform->HasActiveTransformAnimation());
  EXPECT_TRUE(transform->TransformAnimationIsAxisAligned());
  EXPECT_TRUE(rotator->GetElementAnimations()->IsIdentityOrTranslation());
  EXPECT_FALSE(HasClipAxisAlignment());
}

// Regression test for https://crbug.com/593915967.
TEST_F(CompositorAnimationTriggerTest,
       TriggeredAnimationFlagsOnMultipleAndUpdatedCSSAnimations) {
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style id="sheet">
      @keyframes fade {
        from { opacity: 0.5; }
        to { opacity: 1; }
      }
      @keyframes slide {
        from { transform: translateX(0px); }
        to { transform: translateX(10px); }
      }
      #target {
        width: 100px;
        height: 100px;
        animation: fade 10s, slide 10s;
        animation-trigger: none, --trig replay;
      }
      #scroller {
        width: 100px;
        height: 100px;
        overflow-y: scroll;
      }
      .spacer { height: 400px; }
      #subject {
        height: 50px;
        timeline-trigger: --trig view() contain;
      }
    </style>
    <div id="target"></div>
    <div id="scroller">
      <div class="spacer"></div>
      <div id="subject"></div>
      <div class="spacer"></div>
    </div>
    <script>
      target.getAnimations()[1].finish();
    </script>
  )HTML");
  Compositor().BeginFrame();

  Element* target = GetElement("target");
  EXPECT_TRUE(target->ComputedStyleRef().HasCurrentTransformAnimation());
  const auto* transform = GetTransformNode(target);
  ASSERT_TRUE(transform);
  EXPECT_TRUE(transform->HasActiveTransformAnimation());
  EXPECT_TRUE(transform->TransformAnimationIsAxisAligned());

  // Update the finished triggered animation's keyframes via CSSOM to rotate.
  RunScript(R"JS(
    const sheet = document.getElementById('sheet').sheet;
    sheet.deleteRule(1);
    sheet.insertRule(
        '@keyframes slide {' +
        '  from { transform: rotate(0deg); }' +
        '  to { transform: rotate(45deg); }' +
        '}',
        1);
  )JS");
  Compositor().BeginFrame();

  EXPECT_TRUE(target->ComputedStyleRef().HasCurrentTransformAnimation());
  transform = GetTransformNode(target);
  ASSERT_TRUE(transform);
  EXPECT_TRUE(transform->HasActiveTransformAnimation());
  EXPECT_FALSE(transform->TransformAnimationIsAxisAligned());
}

// Regression test for https://crbug.com/593915967.
TEST_F(CompositorAnimationTriggerTest, RetargetedCSSAnimationTriggerUpdate) {
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style id="sheet">
      @keyframes slide {
        from { transform: translateX(0px); }
        to { transform: translateX(10px); }
      }
      @keyframes rot {
        from { transform: rotate(0deg); }
        to { transform: rotate(45deg); }
      }
      #owner {
        width: 100px;
        height: 100px;
        animation: rot 10s steps(1, start);
      }
      #rotator {
        width: 100px;
        height: 100px;
        animation: slide 10s paused;
      }
      #clip {
        width: 100px;
        height: 100px;
        overflow: hidden;
      }
      #child {
        width: 200px;
        height: 200px;
        background: red;
        will-change: transform;
      }
      #scroller {
        width: 100px;
        height: 100px;
        overflow-y: scroll;
      }
      .spacer { height: 400px; }
      #subject {
        height: 50px;
        timeline-trigger: --trig view() contain;
      }
    </style>
    <div id="owner"></div>
    <div id="rotator"><div id="clip"><div id="child"></div></div></div>
    <div id="scroller">
      <div class="spacer"></div>
      <div id="subject"></div>
      <div class="spacer"></div>
    </div>
    <script>
      const anim = owner.getAnimations()[0];
      anim.effect.target = rotator;
      anim.finish();
    </script>
  )HTML");
  Compositor().BeginFrame();

  Element* owner = GetElement("owner");
  Element* rotator = GetElement("rotator");
  EXPECT_FALSE(owner->ComputedStyleRef().HasCurrentTransformAnimation());
  const auto* transform = GetTransformNode(rotator);
  ASSERT_TRUE(transform);
  EXPECT_TRUE(transform->HasActiveTransformAnimation());
  EXPECT_TRUE(transform->TransformAnimationIsAxisAligned());
  EXPECT_FALSE(HasClipAxisAlignment());

  // Adding a CSS trigger on `#owner` must update `#rotator` (not `#owner`).
  RunScript("owner.style.animationTrigger = '--trig replay';");
  Compositor().BeginFrame();
  Compositor().BeginFrame();

  EXPECT_FALSE(owner->ComputedStyleRef().HasCurrentTransformAnimation());
  transform = GetTransformNode(rotator);
  ASSERT_TRUE(transform);
  EXPECT_TRUE(transform->HasActiveTransformAnimation());
  EXPECT_FALSE(transform->TransformAnimationIsAxisAligned());
  EXPECT_FALSE(rotator->GetElementAnimations()->IsIdentityOrTranslation());
  EXPECT_TRUE(HasClipAxisAlignment());

  // Updating `@keyframes rot` via CSSOM to axis-aligned updates `#rotator`.
  RunScript(R"JS(
    {
      const sheet = document.getElementById('sheet').sheet;
      sheet.deleteRule(1);
      sheet.insertRule(
          '@keyframes rot {' +
          '  from { transform: translateX(0px); }' +
          '  to { transform: translateX(20px); }' +
          '}',
          1);
    }
  )JS");
  Compositor().BeginFrame();
  Compositor().BeginFrame();

  EXPECT_FALSE(owner->ComputedStyleRef().HasCurrentTransformAnimation());
  transform = GetTransformNode(rotator);
  ASSERT_TRUE(transform);
  EXPECT_TRUE(transform->HasActiveTransformAnimation());
  EXPECT_TRUE(transform->TransformAnimationIsAxisAligned());
  EXPECT_TRUE(rotator->GetElementAnimations()->IsIdentityOrTranslation());
  EXPECT_FALSE(HasClipAxisAlignment());

  // Updating `@keyframes rot` back to a rotation updates `#rotator` again.
  RunScript(R"JS(
    {
      const sheet = document.getElementById('sheet').sheet;
      sheet.deleteRule(1);
      sheet.insertRule(
          '@keyframes rot {' +
          '  from { transform: rotate(0deg); }' +
          '  to { transform: rotate(45deg); }' +
          '}',
          1);
    }
  )JS");
  Compositor().BeginFrame();
  Compositor().BeginFrame();

  EXPECT_FALSE(owner->ComputedStyleRef().HasCurrentTransformAnimation());
  transform = GetTransformNode(rotator);
  ASSERT_TRUE(transform);
  EXPECT_TRUE(transform->HasActiveTransformAnimation());
  EXPECT_FALSE(transform->TransformAnimationIsAxisAligned());
  EXPECT_FALSE(rotator->GetElementAnimations()->IsIdentityOrTranslation());
  EXPECT_TRUE(HasClipAxisAlignment());

  // Removing the CSS trigger on `#owner` restores axis alignment on `#rotator`.
  RunScript("owner.style.animationTrigger = 'none';");
  Compositor().BeginFrame();
  Compositor().BeginFrame();

  EXPECT_FALSE(owner->ComputedStyleRef().HasCurrentTransformAnimation());
  transform = GetTransformNode(rotator);
  ASSERT_TRUE(transform);
  EXPECT_TRUE(transform->HasActiveTransformAnimation());
  EXPECT_TRUE(transform->TransformAnimationIsAxisAligned());
  EXPECT_TRUE(rotator->GetElementAnimations()->IsIdentityOrTranslation());
  EXPECT_FALSE(HasClipAxisAlignment());
}

TEST_P(AnimationCompositorAnimationsTest,
       DisallowedPropertiesNotCompositedOnCapabilityElement) {
  ScopedUserMediaElementForTest scoped_feature(true);
  ScopedUserMediaElementLegacyForTest legacy_enabled(true);
  SetBodyInnerHTML(R"HTML(
    <usermedia id="target" type="camera"></usermedia>
  )HTML");
  UpdateAllLifecyclePhasesForTest();

  Element* target = GetDocument().getElementById(AtomicString("target"));
  ASSERT_TRUE(target);
  ASSERT_FALSE(target->GetCascadeFilter().IsEmpty());
  ASSERT_TRUE(target->GetComputedStyle());

  // Compositor keyframe snapshot must respect CascadeFilter for disallowed
  // properties (e.g. opacity).
  const auto* opacity_zero = CSSNumericLiteralValue::Create(
      0.0, CSSPrimitiveValue::UnitType::kNumber);
  CompositorKeyframeValue* snapshot =
      StyleResolver::CreateCompositorKeyframeValueSnapshot(
          *target, *target->GetComputedStyle(),
          target->parentElement()->GetComputedStyle(),
          PropertyHandle(GetCSSPropertyOpacity()), opacity_zero, 1.0);
  ASSERT_TRUE(snapshot);
  ASSERT_TRUE(snapshot->IsDouble());
  EXPECT_DOUBLE_EQ(1.0, To<CompositorKeyframeDouble>(snapshot)->ToDouble());

  // Starting WAAPI animations for disallowed properties (opacity, transform)
  // must neither set animation flags nor start on the compositor.
  StringKeyframeEffectModel* opacity_model = CreateKeyframeEffectModel(
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "1", 0),
      CreateReplaceOpKeyframe(CSSPropertyID::kOpacity, "0", 1.0));
  auto* opacity_effect =
      MakeGarbageCollected<KeyframeEffect>(target, opacity_model, timing_);
  Animation* opacity_anim = timeline_->Play(opacity_effect);

  StringKeyframeEffectModel* transform_model = CreateKeyframeEffectModel(
      CreateReplaceOpKeyframe(CSSPropertyID::kTransform, "translateX(0px)", 0),
      CreateReplaceOpKeyframe(CSSPropertyID::kTransform, "translateX(100px)",
                              1.0));
  auto* transform_effect =
      MakeGarbageCollected<KeyframeEffect>(target, transform_model, timing_);
  Animation* transform_anim = timeline_->Play(transform_effect);

  UpdateAllLifecyclePhasesForTest();

  EXPECT_FALSE(target->GetComputedStyle()->HasCurrentOpacityAnimation());
  EXPECT_FALSE(target->GetComputedStyle()->HasCurrentTransformAnimation());
  EXPECT_FALSE(opacity_anim->HasActiveAnimationsOnCompositor());
  EXPECT_FALSE(transform_anim->HasActiveAnimationsOnCompositor());
  EXPECT_TRUE(CheckCanStartEffectOnCompositor(timing_, *target, opacity_anim,
                                              *opacity_model) &
              CompositorAnimations::kUnsupportedCSSProperty);
  EXPECT_TRUE(CheckCanStartEffectOnCompositor(timing_, *target, transform_anim,
                                              *transform_model) &
              CompositorAnimations::kUnsupportedCSSProperty);
}

// Regression test for crbug.com/590007257: the compositor samples the live
// scroll offset, so it must not drive a trigger while the trigger's timeline
// source shows an autofill preview.
TEST_F(CompositorAnimationTriggerTest, AutofillPreviewDetachesTrigger) {
  SimRequest request("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  request.Complete(R"HTML(
    <!DOCTYPE html>
    <style>
      @keyframes anim {
        from { opacity: 0; }
        to { opacity: 1; }
      }
      #textarea {
        width: 100px;
        height: 50px;
        animation: anim 1s both;
        timeline-trigger: --trigger scroll(self);
        animation-trigger: --trigger play;
      }
    </style>
    <textarea id='textarea'>one
two
three
four
five
six
seven
eight</textarea>
  )HTML");

  Compositor().BeginFrame();

  auto* textarea = To<HTMLTextAreaElement>(GetElement("textarea"));
  ASSERT_NE(textarea->NamedTriggers(), nullptr);
  ASSERT_FALSE(textarea->NamedTriggers()->empty());
  auto* trigger = DynamicTo<TimelineTrigger>(
      textarea->NamedTriggers()->begin()->value.Get());
  ASSERT_NE(trigger, nullptr);
  EXPECT_TRUE(trigger->Timeline()->IsActive());
  EXPECT_NE(trigger->CompositorTrigger(), nullptr);

  textarea->SetSuggestedValue("a\nmuch\nlonger\nsuggested\nvalue\ngoes\nhere");
  Compositor().BeginFrame();
  EXPECT_EQ(trigger->CompositorTrigger(), nullptr);

  // Clearing the preview lets the compositor drive the trigger again.
  textarea->SetSuggestedValue(String());
  Compositor().BeginFrame();
  EXPECT_NE(trigger->CompositorTrigger(), nullptr);
}

}  // namespace blink
