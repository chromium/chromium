// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/animation/transition_keyframe.h"

#include "base/memory/raw_ptr_exclusion.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_object_builder.h"
#include "third_party/blink/renderer/core/animation/animation_input_helpers.h"
#include "third_party/blink/renderer/core/animation/animation_utils.h"
#include "third_party/blink/renderer/core/animation/compositor_animations.h"
#include "third_party/blink/renderer/core/animation/css/compositor_keyframe_invalid.h"
#include "third_party/blink/renderer/core/animation/css/compositor_keyframe_value_factory.h"
#include "third_party/blink/renderer/core/animation/css_interpolation_environment.h"
#include "third_party/blink/renderer/core/animation/interpolation_type.h"
#include "third_party/blink/renderer/core/animation/interpolation_types_map.h"
#include "third_party/blink/renderer/core/animation/pairwise_interpolation_value.h"
#include "third_party/blink/renderer/core/animation/property_handle.h"
#include "third_party/blink/renderer/core/animation/transition_interpolation.h"
#include "third_party/blink/renderer/core/css/properties/css_property_ref.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver_state.h"
#include "third_party/blink/renderer/core/css/style_request.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/style/computed_style.h"

namespace blink {

namespace {

class PropertyIterator : public Keyframe::VirtualPropertyIterator {
 public:
  explicit PropertyIterator(const PropertyHandle* property)
      : property_(property) {}
  ~PropertyIterator() override = default;
  void Advance(const Keyframe*) override { property_ = nullptr; }
  PropertyHandle Deref(const Keyframe*) const override { return *property_; }
  bool AtEnd(const Keyframe*) const override { return !property_; }

 private:
  // Excluded for performance reasons: this iterator is short-lived, so BRP
  // ref-count churn would cost more than the protection is worth.
  RAW_PTR_EXCLUSION const PropertyHandle* property_ = nullptr;
};

}  // namespace

Keyframe::PropertyIteratorWrapper
TransitionKeyframe::IterableTransitionKeyframeProperty::begin() const {
  return Keyframe::PropertyIteratorWrapper(
      nullptr, MakeGarbageCollected<PropertyIterator>(&property_));
}

void TransitionKeyframe::SetCompositorValue(
    CompositorKeyframeValue* compositor_value) {
  DCHECK_EQ(Property().GetCSSProperty().IsCompositableProperty(),
            static_cast<bool>(compositor_value));
  compositor_value_ = compositor_value;
}

void TransitionKeyframe::AddKeyframePropertiesToV8Object(
    V8ObjectBuilder& object_builder,
    Element* element) const {
  Keyframe::AddKeyframePropertiesToV8Object(object_builder, element);

  // TODO(crbug.com/933761): Fix resolution of the style in the case where the
  // target element has been removed.
  if (!element)
    return;

  Document& document = element->GetDocument();
  StyleResolverState state(document, *element);
  state.CreateNewClonedStyle(document.GetStyleResolver().InitialStyle());
  state.EnsureParentStyle();
  InterpolationTypesMap map(document.GetPropertyRegistry(), document);
  CSSInterpolationEnvironment environment(Property(), map, state);
  value_->GetType()->Apply(value_->GetInterpolableValue(),
                           value_->GetNonInterpolableValue(), environment);

  const ComputedStyle* style = state.TakeStyle();
  String property_value =
      AnimationUtils::KeyframeValueFromComputedStyle(
          Property(), *style, document, element->GetLayoutObject())
          ->CssText();

  String property_name =
      AnimationInputHelpers::PropertyHandleToKeyframeAttribute(Property());
  object_builder.AddString(property_name, property_value);
}

void TransitionKeyframe::Trace(Visitor* visitor) const {
  visitor->Trace(value_);
  visitor->Trace(compositor_value_);
  Keyframe::Trace(visitor);
}

Keyframe::PropertySpecificKeyframe*
TransitionKeyframe::CreatePropertySpecificKeyframe(
    const PropertyHandle& property,
    EffectModel::CompositeOperation effect_composite,
    double offset) const {
  DCHECK(property == Property());
  DCHECK(offset == offset_);
  EffectModel::CompositeOperation composite =
      composite_.value_or(effect_composite);
  return MakeGarbageCollected<PropertySpecificKeyframe>(
      CheckedOffset(), &Easing(), composite, value_->Clone(), compositor_value_,
      is_attr_tainted_);
}

bool TransitionKeyframe::PropertySpecificKeyframe::
    PopulateCompositorKeyframeValue(const PropertyHandle& property,
                                    Element& element,
                                    const ComputedStyle& base_style,
                                    const ComputedStyle* parent_style) const {
  Document& document = element.GetDocument();
  StyleResolverState state(document, element, /*style_recalc_context=*/nullptr,
                           StyleRequest(parent_style));
  state.CreateNewClonedStyle(base_style);
  InterpolationTypesMap map(document.GetPropertyRegistry(), document);
  CSSInterpolationEnvironment environment(property, map, state);
  value_->GetType()->Apply(value_->GetInterpolableValue(),
                           value_->GetNonInterpolableValue(), environment,
                           is_attr_tainted_);
  const ComputedStyle* style = state.TakeStyle();
  compositor_value_ =
      CompositorKeyframeValueFactory::Create(property, *style, offset_);
  return true;
}

void TransitionKeyframe::PropertySpecificKeyframe::SetInvalidCompositorKeyframe(
    CompositorKeyframeInvalid& invalid) const {
  compositor_value_ = &invalid;
}

Interpolation*
TransitionKeyframe::PropertySpecificKeyframe::CreateInterpolation(
    const PropertyHandle& property,
    const Keyframe::PropertySpecificKeyframe& other_super_class,
    const Keyframe::PropertySpecificKeyframe* /*final_keyframe*/) const {
  const auto& other = To<TransitionPropertySpecificKeyframe>(other_super_class);
  DCHECK(value_->GetType() == other.value_->GetType());
  return MakeGarbageCollected<TransitionInterpolation>(
      property, value_->GetType(), value_->Value().Clone(),
      other.value_->Value().Clone(),
      is_attr_tainted_ || other.is_attr_tainted_);
}

void TransitionKeyframe::PropertySpecificKeyframe::Trace(
    Visitor* visitor) const {
  visitor->Trace(value_);
  visitor->Trace(compositor_value_);
  Keyframe::PropertySpecificKeyframe::Trace(visitor);
}

}  // namespace blink
