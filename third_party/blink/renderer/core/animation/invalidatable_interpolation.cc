// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/animation/invalidatable_interpolation.h"

#include <memory>

#include "third_party/blink/renderer/core/animation/css_interpolation_environment.h"
#include "third_party/blink/renderer/core/animation/interpolable_filter.h"
#include "third_party/blink/renderer/core/animation/interpolable_length.h"
#include "third_party/blink/renderer/core/animation/interpolable_transform_list.h"
#include "third_party/blink/renderer/core/animation/string_keyframe.h"
#include "third_party/blink/renderer/core/animation/underlying_value_owner.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver_state.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"

namespace blink {

void InvalidatableInterpolation::Interpolate(
    int iteration,
    double fraction,
    EffectModel::IterationCompositeOperation iteration_composite) {
  if (fraction == current_fraction_ && iteration == current_iteration_ &&
      iteration_composite == current_iteration_composite_) {
    return;
  }

  current_fraction_ = fraction;
  current_iteration_ = iteration;
  current_iteration_composite_ = iteration_composite;
  if (is_conversion_cached_ && cached_pair_conversion_) {
    cached_pair_conversion_->InterpolateValue(fraction, cached_value_);
    ApplyIterationAccumulation();
  }
  // We defer the interpolation to ensureValidConversion() if
  // |cached_pair_conversion_| is null.
}

PairwisePrimitiveInterpolation*
InvalidatableInterpolation::MaybeConvertPairwise(
    const CSSInterpolationEnvironment& environment,
    const UnderlyingValueOwner& underlying_value_owner) const {
  const InterpolationValue null_underlying(nullptr);
  for (const InterpolationType* interpolation_type : *interpolation_types_) {
    if ((start_keyframe_->IsNeutral() || end_keyframe_->IsNeutral()) &&
        (!underlying_value_owner ||
         underlying_value_owner.GetType() != interpolation_type)) {
      continue;
    }
    const InterpolationValue& underlying =
        (underlying_value_owner &&
         underlying_value_owner.GetType() == interpolation_type)
            ? underlying_value_owner.Value()
            : null_underlying;
    ConversionCheckers conversion_checkers;
    PairwiseInterpolationValue result =
        interpolation_type->MaybeConvertPairwise(
            *start_keyframe_, *end_keyframe_, environment, underlying,
            conversion_checkers);
    AddConversionCheckers(interpolation_type, conversion_checkers);
    if (result) {
      return MakeGarbageCollected<PairwisePrimitiveInterpolation>(
          interpolation_type, std::move(result.start_interpolable_value),
          std::move(result.end_interpolable_value),
          std::move(result.non_interpolable_value), result.is_attr_tainted);
    }
  }
  return nullptr;
}

TypedInterpolationValue* InvalidatableInterpolation::ConvertSingleKeyframe(
    const PropertySpecificKeyframe& keyframe,
    const CSSInterpolationEnvironment& environment,
    const UnderlyingValueOwner& underlying_value_owner) const {
  if (keyframe.IsNeutral() && !underlying_value_owner) {
    return nullptr;
  }
  const InterpolationValue null_underlying(nullptr);
  for (const InterpolationType* interpolation_type : *interpolation_types_) {
    if (keyframe.IsNeutral() &&
        underlying_value_owner.GetType() != interpolation_type) {
      continue;
    }
    const InterpolationValue& underlying =
        (underlying_value_owner &&
         underlying_value_owner.GetType() == interpolation_type)
            ? underlying_value_owner.Value()
            : null_underlying;
    ConversionCheckers conversion_checkers;
    InterpolationValue result = interpolation_type->MaybeConvertSingle(
        keyframe, environment, underlying, conversion_checkers);
    AddConversionCheckers(interpolation_type, conversion_checkers);
    if (result) {
      return MakeGarbageCollected<TypedInterpolationValue>(interpolation_type,
                                                           std::move(result));
    }
  }
  DCHECK(keyframe.IsNeutral());
  return nullptr;
}

void InvalidatableInterpolation::AddConversionCheckers(
    const InterpolationType* type,
    ConversionCheckers& conversion_checkers) const {
  for (wtf_size_t i = 0; i < conversion_checkers.size(); i++) {
    conversion_checkers[i]->SetType(type);
    conversion_checkers_.push_back(std::move(conversion_checkers[i]));
  }
}

TypedInterpolationValue*
InvalidatableInterpolation::MaybeConvertUnderlyingValue(
    const CSSInterpolationEnvironment& environment) const {
  for (const InterpolationType* interpolation_type : *interpolation_types_) {
    InterpolationValue result =
        interpolation_type->MaybeConvertUnderlyingValue(environment);
    if (result) {
      return MakeGarbageCollected<TypedInterpolationValue>(interpolation_type,
                                                           std::move(result));
    }
  }
  return nullptr;
}

bool InvalidatableInterpolation::DependsOnUnderlyingValue() const {
  return start_keyframe_->UnderlyingFraction() != 0 ||
         end_keyframe_->UnderlyingFraction() != 0;
}

bool InvalidatableInterpolation::IsNeutralKeyframeActive() const {
  return start_keyframe_->IsNeutral() || end_keyframe_->IsNeutral();
}

void InvalidatableInterpolation::ClearConversionCache(
    CSSInterpolationEnvironment& environment) const {
  environment.GetState().SetAffectsCompositorSnapshots();
  is_conversion_cached_ = false;
  cached_pair_conversion_.Clear();
  conversion_checkers_.clear();
  cached_value_.Clear();
  cached_end_value_.Clear();
  cached_iteration_composite_ = EffectModel::kIterationCompositeReplace;
}

bool InvalidatableInterpolation::IsConversionCacheValid(
    const CSSInterpolationEnvironment& environment,
    const UnderlyingValueOwner& underlying_value_owner) const {
  if (!is_conversion_cached_) {
    return false;
  }
  // Check if iteration_composite changed since cache was built
  if (current_iteration_composite_ != cached_iteration_composite_) {
    return false;
  }
  if (IsNeutralKeyframeActive()) {
    if (cached_pair_conversion_ && cached_pair_conversion_->IsFlip()) {
      return false;
    }
    // Pairwise interpolation can never happen between different
    // InterpolationTypes, neutral values always represent the underlying value.
    if (!underlying_value_owner || !cached_value_ ||
        cached_value_->GetType() != underlying_value_owner.GetType()) {
      return false;
    }
  }
  const InterpolationValue null_underlying(nullptr);
  for (const auto& checker : conversion_checkers_) {
    const InterpolationValue& underlying =
        (underlying_value_owner &&
         underlying_value_owner.GetType() == checker->GetType())
            ? underlying_value_owner.Value()
            : null_underlying;
    if (!checker->IsValid(environment, underlying)) {
      return false;
    }
  }
  return true;
}

const TypedInterpolationValue*
InvalidatableInterpolation::EnsureValidConversion(
    CSSInterpolationEnvironment& environment,
    const UnderlyingValueOwner& underlying_value_owner) const {
  DCHECK(!std::isnan(current_fraction_));
  DCHECK(interpolation_types_ &&
         interpolation_types_version_ ==
             environment.GetInterpolationTypesMap().Version());
  if (IsConversionCacheValid(environment, underlying_value_owner)) {
    return cached_value_.Get();
  }
  ClearConversionCache(environment);

  PairwisePrimitiveInterpolation* pairwise_conversion =
      MaybeConvertPairwise(environment, underlying_value_owner);
  if (pairwise_conversion) {
    cached_value_ = pairwise_conversion->InitialValue();
    cached_pair_conversion_ = std::move(pairwise_conversion);
  } else {
    cached_pair_conversion_ = MakeGarbageCollected<FlipPrimitiveInterpolation>(
        ConvertSingleKeyframe(*start_keyframe_, environment,
                              underlying_value_owner),
        ConvertSingleKeyframe(*end_keyframe_, environment,
                              underlying_value_owner));
  }

  if (current_iteration_composite_ ==
      EffectModel::kIterationCompositeAccumulate) {
    // Use the final keyframe value when accumulating across iterations.
    PropertySpecificKeyframe* keyframe =
        final_keyframe_ ? final_keyframe_ : end_keyframe_;
    cached_end_value_ =
        ConvertSingleKeyframe(*keyframe, environment, underlying_value_owner);
  }

  cached_iteration_composite_ = current_iteration_composite_;

  cached_pair_conversion_->InterpolateValue(current_fraction_, cached_value_);
  ApplyIterationAccumulation();
  is_conversion_cached_ = true;
  return cached_value_.Get();
}

void InvalidatableInterpolation::EnsureValidInterpolationTypes(
    CSSInterpolationEnvironment& environment) const {
  const InterpolationTypesMap& map = environment.GetInterpolationTypesMap();
  size_t latest_version = map.Version();
  if (interpolation_types_ && interpolation_types_version_ == latest_version) {
    return;
  }
  const InterpolationTypes* latest_interpolation_types = map.Get(property_);
  DCHECK(latest_interpolation_types);
  if (interpolation_types_ != latest_interpolation_types) {
    ClearConversionCache(environment);
  }
  interpolation_types_ = latest_interpolation_types;
  interpolation_types_version_ = latest_version;
}

void InvalidatableInterpolation::SetFlagIfInheritUsed(
    CSSInterpolationEnvironment& environment) const {
  StyleResolverState& state = environment.GetState();
  if (!state.ParentStyle()) {
    return;
  }
  const CSSValue* start_value =
      To<CSSPropertySpecificKeyframe>(*start_keyframe_).Value();
  const CSSValue* end_value =
      To<CSSPropertySpecificKeyframe>(*end_keyframe_).Value();
  if ((start_value && start_value->IsInheritedValue()) ||
      (end_value && end_value->IsInheritedValue())) {
    state.ParentStyle()->SetChildHasExplicitInheritance();
  }
}

double InvalidatableInterpolation::UnderlyingFraction() const {
  if (current_fraction_ == 0) {
    return start_keyframe_->UnderlyingFraction();
  }
  if (current_fraction_ == 1) {
    return end_keyframe_->UnderlyingFraction();
  }
  return cached_pair_conversion_->InterpolateUnderlyingFraction(
      start_keyframe_->UnderlyingFraction(),
      end_keyframe_->UnderlyingFraction(), current_fraction_);
}

void InvalidatableInterpolation::ApplyIterationAccumulation() const {
  // Only apply accumulation if we're past the first iteration and
  // iterationComposite is set to accumulate.
  if (current_iteration_ <= 0 ||
      current_iteration_composite_ !=
          EffectModel::kIterationCompositeAccumulate ||
      !cached_end_value_ || !cached_value_) {
    return;
  }

  DCHECK(RuntimeEnabledFeatures::CSSAnimationIterationCompositeEnabled());

  if (cached_end_value_->IsAttrTainted()) {
    cached_value_->MutableValue().is_attr_tainted = true;
  }

  if (cached_end_value_->GetType() != cached_value_->GetType()) {
    return;
  }

  InterpolableValue* result_value =
      cached_value_->MutableValue().interpolable_value.Get();
  const InterpolableValue* end_value =
      cached_end_value_->Value().interpolable_value.Get();

  // Iteration accumulation skips incompatible values.
  const InterpolationType* type = cached_value_->GetType();
  InterpolationValue start(result_value->Clone(),
                           cached_value_->GetNonInterpolableValue());
  InterpolationValue end(end_value->Clone(),
                         cached_end_value_->GetNonInterpolableValue());
  PairwiseInterpolationValue merged =
      type->MaybeMergeSingles(std::move(start), std::move(end));
  if (!merged) {
    return;
  }

  // Transform accumulation is not linear so transform lists cannot simply use
  // Scale() and ScaleAndAdd(). Instead, we accumulate the final keyframe
  // value (from cached_end_value_) onto both interval endpoints using
  // AccumulateN, then re-interpolate between the accumulated endpoints.
  if (result_value->IsTransformList() && end_value->IsTransformList()) {
    const InterpolableValue* interval_start =
        cached_pair_conversion_->StartValue();
    const InterpolableValue* interval_end = cached_pair_conversion_->EndValue();

    if (interval_start && interval_start->IsTransformList() && interval_end &&
        interval_end->IsTransformList()) {
      auto* accumulated_start =
          To<InterpolableTransformList>(interval_start->Clone());
      auto* accumulated_end =
          To<InterpolableTransformList>(interval_end->Clone());
      const auto& accumulation_delta =
          To<InterpolableTransformList>(*merged.end_interpolable_value);

      accumulated_start->AccumulateN(accumulation_delta, current_iteration_);
      accumulated_end->AccumulateN(accumulation_delta, current_iteration_);
      accumulated_start->Interpolate(*accumulated_end, current_fraction_,
                                     *merged.start_interpolable_value);
      cached_value_->MutableValue().interpolable_value =
          merged.start_interpolable_value;
    }
    return;
  }

  // Iteration accumulation (Web Animations Level 2). Accumulate the final
  // keyframe value with the current value, |current_iteration| times.
  Member<InterpolableValue> scaled_end = merged.end_interpolable_value->Clone();
  scaled_end->ScaleAndAdd(current_iteration_, *merged.start_interpolable_value);
  cached_value_->MutableValue().interpolable_value = scaled_end;
}

void InvalidatableInterpolation::ApplyStack(
    const ActiveInterpolations& interpolations,
    CSSInterpolationEnvironment& environment) {
  DCHECK(!interpolations.empty());
  wtf_size_t starting_index = 0;

  // Compute the underlying value to composite onto.
  UnderlyingValueOwner underlying_value_owner;
  bool underlying_is_attr_tainted = false;
  bool should_apply = false;
  const auto& first_interpolation =
      To<InvalidatableInterpolation>(*interpolations.at(starting_index));
  first_interpolation.EnsureValidInterpolationTypes(environment);
  if (first_interpolation.DependsOnUnderlyingValue()) {
    underlying_value_owner.Set(
        first_interpolation.MaybeConvertUnderlyingValue(environment));
    if (underlying_value_owner) {
      underlying_is_attr_tainted =
          underlying_value_owner.Value().is_attr_tainted;
    } else if (environment.GetProperty().IsCSSCustomProperty()) {
      const CSSVariableData* underlying_data =
          environment.BaseStyle().GetVariableData(
              environment.GetProperty().CustomPropertyName());
      underlying_is_attr_tainted =
          underlying_data && underlying_data->IsAttrTainted();
    }
  } else {
    const TypedInterpolationValue* first_value =
        first_interpolation.EnsureValidConversion(environment,
                                                  underlying_value_owner);

    // Fast path for replace interpolations that are the only one to apply.
    if (interpolations.size() == 1) {
      if (first_value) {
        first_interpolation.SetFlagIfInheritUsed(environment);
        first_value->GetType()->Apply(first_value->GetInterpolableValue(),
                                      first_value->GetNonInterpolableValue(),
                                      environment,
                                      first_value->IsAttrTainted());
      }
      return;
    }
    underlying_value_owner.Set(first_value);
    if (first_value) {
      should_apply = true;
      first_interpolation.SetFlagIfInheritUsed(environment);
    }
    starting_index++;
  }

  // Composite interpolations onto the underlying value.
  for (wtf_size_t i = starting_index; i < interpolations.size(); i++) {
    const auto& current_interpolation =
        To<InvalidatableInterpolation>(*interpolations.at(i));
    DCHECK(current_interpolation.DependsOnUnderlyingValue());
    current_interpolation.EnsureValidInterpolationTypes(environment);
    const TypedInterpolationValue* current_value =
        current_interpolation.EnsureValidConversion(environment,
                                                    underlying_value_owner);
    if (!current_value) {
      continue;
    }

    should_apply = true;
    current_interpolation.SetFlagIfInheritUsed(environment);
    bool is_attr_tainted = current_value->IsAttrTainted() ||
                           (current_interpolation.DependsOnUnderlyingValue() &&
                            (underlying_is_attr_tainted ||
                             underlying_value_owner.Value().is_attr_tainted));
    if (!current_interpolation.DependsOnUnderlyingValue() ||
        !underlying_value_owner ||
        underlying_value_owner.GetType() != current_value->GetType()) {
      underlying_value_owner.Set(current_value);
    } else {
      current_value->GetType()->Composite(
          underlying_value_owner, current_interpolation.UnderlyingFraction(),
          current_value->Value(), current_interpolation.current_fraction_);
    }
    if (is_attr_tainted && !underlying_value_owner.Value().is_attr_tainted) {
      underlying_value_owner.MutableValue().is_attr_tainted = true;
    }
  }

  if (should_apply && underlying_value_owner) {
    underlying_value_owner.GetType()->Apply(
        *underlying_value_owner.Value().interpolable_value,
        underlying_value_owner.Value().non_interpolable_value.Get(),
        environment, underlying_value_owner.Value().is_attr_tainted);
  }
}

}  // namespace blink
