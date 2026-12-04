// Copyright 2026 The Chromium Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/animation/compositor_animation_curve.h"

#include <algorithm>

#include "third_party/blink/renderer/core/animation/animation.h"
#include "third_party/blink/renderer/core/animation/keyframe_effect.h"
#include "third_party/blink/renderer/core/animation/typed_interpolation_value.h"
#include "third_party/blink/renderer/core/css/css_color_mix_value.h"
#include "third_party/blink/renderer/core/css/css_value.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/platform/bindings/script_forbidden_scope.h"

namespace blink {

namespace {

bool IsStyleDependent(const CSSValue* css_value) {
  if (!css_value) {
    return false;
  }

  // Check for CSS Custom Properties (e.g. var(), env() references)
  if (css_value->IsUnparsedDeclaration() ||
      css_value->IsPendingSubstitutionValue()) {
    return true;
  }

  // Check computational independence for primitive/numeric values.
  // Returns true if the value has relative lengths (em, rem, ch, lh, cqw, etc.)
  // that depend on the element's font-size or parent container size.
  if (const auto* primitive_value = DynamicTo<CSSPrimitiveValue>(css_value)) {
    if (!primitive_value->IsComputationallyIndependent()) {
      return true;
    }
  }

  // Check for keyword identifiers that depend on style/theme (e.g.,
  // currentcolor, system colors)
  if (const auto* identifier_value = DynamicTo<CSSIdentifierValue>(css_value)) {
    CSSValueID value_id = identifier_value->GetValueID();
    if (value_id == CSSValueID::kCurrentcolor ||
        StyleColor::IsSystemColorIncludingDeprecated(value_id)) {
      return true;
    }
  }

  if (css_value->IsColorMixValue()) {
    const auto* color_mix = To<cssvalue::CSSColorMixValue>(css_value);
    return std::ranges::any_of(color_mix->Items(),
                               [](const cssvalue::CSSColorMixItem& item) {
                                 return IsStyleDependent(item.color.Get());
                               });
  }

  return false;
}

void AssertKeyframeResolutionInvariants(
    const Animation* animation,
    const KeyframeEffect* effect,
    const KeyframeEffectModelBase* model,
    const Element* element,
    const PropertyHandle& property_handle,
    const PropertySpecificKeyframeVector* frames) {
  DCHECK(element->GetComputedStyle());
  DCHECK_EQ(animation->effect(), effect);
  DCHECK_EQ(effect->EffectTarget(), element);
  DCHECK_EQ(effect->Model(), model);
  DCHECK_EQ(model->GetPropertySpecificKeyframes(property_handle), frames);
}

}  // end anonymous namespace

bool CompositorAnimationCurve::PopulateKeyframes(Animation* animation,
                                                 ValueFilter value_filter) {
  CHECK(animation);
  const KeyframeEffect* effect = To<KeyframeEffect>(animation->effect());
  const KeyframeEffectModelBase* model = effect->Model();
  // The CheckCanStart... call from Animation::PreCommit will force a main
  // thread fallback if the keyframes are not strictly using the 'replace'
  // composite-mode, but since keyframe generation is potentially expensive, it
  // seems prudent to run a quick check here to avoid throwaway work.
  if (model->AffectedByUnderlyingAnimations()) {
    return false;
  }

  Element* element = effect->EffectTarget();
  if (!element || !element->GetComputedStyle() ||
      element->GetDocument().NeedsLayoutTreeUpdate()) {
    return false;
  }

  ScriptForbiddenScope forbid_script;
  const PropertyHandle property_handle(PropertyName());
  const PropertySpecificKeyframeVector* frames =
      model->GetPropertySpecificKeyframes(property_handle);
  CHECK(frames);
  for (const auto& frame : *frames) {
    double offset = frame->Offset();
    const TimingFunction& timing_function = frame->Easing();
    if (frame->IsCSSPropertySpecificKeyframe()) {
      const CSSValue* css_value =
          To<CSSPropertySpecificKeyframe>(frame.Get())->Value();
      if (!value_filter(element, PropertyName(), css_value, nullptr)) {
        return false;
      }
      const CSSValue* computed_value =
          StyleResolver::ComputeValue(element, property_name_, *css_value);
      AssertKeyframeResolutionInvariants(animation, effect, model, element,
                                         property_handle, frames);
      if (!computed_value) {
        return false;
      }
      if (IsStyleDependent(css_value)) {
        style_dependent_keyframe_indices_.push_back(Size());
      }
      AddKeyframe(offset, timing_function, computed_value);
    } else {
      DCHECK(frame->IsTransitionPropertySpecificKeyframe());
      const auto* transition_keyframe =
          To<TransitionKeyframe::PropertySpecificKeyframe>(frame.Get());
      const TypedInterpolationValue* interpolation_value =
          transition_keyframe->GetValue();
      if (!value_filter(element, PropertyName(), nullptr,
                        interpolation_value)) {
        return false;
      }
      AddKeyframe(offset, timing_function, interpolation_value);
    }
  }
  if (!style_dependent_keyframe_indices_.empty()) {
    UpdateStyleDependencies(*element);
  }

  return true;
}

scoped_refptr<CompositorAnimationCurve>
CompositorAnimationCurve::UpdateKeyframeSnapshot(Animation* animation) {
  scoped_refptr<CompositorAnimationCurve> scoped_ref =
      base::WrapRefCounted(this);

#if !EXPENSIVE_DCHECKS_ARE_ON()
  if (!HasStyleDependency()) {
    return scoped_ref;
  }
#endif

  CHECK(animation);
  KeyframeEffect* effect = To<KeyframeEffect>(animation->effect());
  const KeyframeEffectModelBase* model = effect->Model();
  const PropertyHandle property_handle(PropertyName());
  const PropertySpecificKeyframeVector* frames =
      model->GetPropertySpecificKeyframes(property_handle);
  Element* element = effect->EffectTarget();
  if (!frames || !element || !element->GetComputedStyle() ||
      element->GetDocument().NeedsLayoutTreeUpdate()) {
    // The computed style can be null if "display: none" was set during the last
    // style update. Also bail out if the style/layout tree is dirty (including
    // dirty slot assignments) so resolving keyframe values cannot run on a
    // dirty tree or trigger lazy slot assignment recalculation.
    return nullptr;
  }

  ScriptForbiddenScope forbid_script;
  scoped_refptr<CompositorAnimationCurve> maybe_copy = nullptr;
  for (wtf_size_t index : style_dependent_keyframe_indices_) {
    const auto* css_keyframe =
        To<CSSPropertySpecificKeyframe>(frames->at(index).Get());
    const CSSValue* css_value = css_keyframe->Value();
    const CSSValue* computed_value =
        StyleResolver::ComputeValue(element, property_name_, *css_value);
    AssertKeyframeResolutionInvariants(animation, effect, model, element,
                                       property_handle, frames);
    if (!computed_value) {
      return nullptr;
    }
    UpdateKeyframe(maybe_copy, index, computed_value);
  }

  if (maybe_copy) {
    maybe_copy->UpdateStyleDependencies(*element);
    return maybe_copy;
  }

  return scoped_ref;
}

wtf_size_t CompositorAnimationCurve::ComputeKeyframeIndex(
    double progress) const {
  CHECK_GE(Size(), 2u);
  wtf_size_t result = 0;
  wtf_size_t limit = Size() - 2;
  double min_progress = GetBaseKeyframe(0).offset;
  double max_progress = GetBaseKeyframe(limit + 1).offset;
  if (progress >= max_progress) {
    result = limit;
  } else if (progress >= min_progress && limit > 0) {
    // Most common case is that we are in the same keyframe interval as our
    // last call.
    result = last_index_.load();
    double offset = GetBaseKeyframe(result).offset;
    if (offset <= progress) {
      // Current keyframe interval or animating in the forwards direction.
      double next_offset = GetBaseKeyframe(result + 1).offset;
      while (next_offset <= progress) {
        next_offset = GetBaseKeyframe(++result + 1).offset;
        if (next_offset > progress) {
          break;
        }
      }
    } else {
      // Animating in the backwards direction.
      while (offset > progress) {
        offset = GetBaseKeyframe(--result).offset;
      }
    }
  }
  last_index_.store(result);
  return result;
}

double CompositorAnimationCurve::ComputeKeyframeIntervalProgress(
    wtf_size_t index,
    double progress) const {
  double start = GetBaseKeyframe(index).offset;
  double end = GetBaseKeyframe(index + 1).offset;
  double range = end - start;
  if (range == 0.0) {
    // Zero-length endpoint interval (e.g. duplicate keyframes at 0 or 1).
    // Hold the outer endpoint without dividing by zero or applying the
    // interval's timing function, matching InterpolationEffect.
    return progress < GetBaseKeyframe(0).offset ? 0.0 : 1.0;
  }
  double local_progress = (progress - start) / range;

  // TODO(crbug.com/347958668): Fix limit direction to account for phase and
  // direction. Important for making the correct decision at the boundary when
  // using a step timing function. Currently blocked on lack of support for a
  // start delay.
  double transformed_progress =
      GetBaseKeyframe(index).timing_function
          ? GetBaseKeyframe(index).timing_function->GetValue(
                local_progress, TimingFunction::LimitDirection::RIGHT)
          : local_progress;

  return transformed_progress;
}

}  // end namespace blink
