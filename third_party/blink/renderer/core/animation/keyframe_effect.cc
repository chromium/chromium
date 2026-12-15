/*
 * Copyright (C) 2013 Google Inc. All rights reserved.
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

#include "third_party/blink/renderer/core/animation/keyframe_effect.h"

#include "third_party/blink/renderer/bindings/core/v8/v8_keyframe_effect_options.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_object_builder.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_keyframeeffectoptions_unrestricteddouble.h"
#include "third_party/blink/renderer/core/animation/animation_input_helpers.h"
#include "third_party/blink/renderer/core/animation/animation_utils.h"
#include "third_party/blink/renderer/core/animation/compositor_animations.h"
#include "third_party/blink/renderer/core/animation/css/compositor_keyframe_transform.h"
#include "third_party/blink/renderer/core/animation/effect_input.h"
#include "third_party/blink/renderer/core/animation/element_animations.h"
#include "third_party/blink/renderer/core/animation/sampled_effect.h"
#include "third_party/blink/renderer/core/animation/timing_calculations.h"
#include "third_party/blink/renderer/core/animation/timing_input.h"
#include "third_party/blink/renderer/core/css/parser/css_selector_parser.h"
#include "third_party/blink/renderer/core/css/properties/css_property_ref.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/pseudo_element.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/execution_context/agent.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/web_feature.h"
#include "third_party/blink/renderer/core/paint/paint_layer.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/style/computed_style_constants.h"
#include "third_party/blink/renderer/core/svg/svg_element.h"
#include "third_party/blink/renderer/platform/animation/compositor_animation.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/scheduler/public/event_loop.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"

namespace blink {

namespace {

bool ValidatePseudoElement(String& pseudo, ExceptionState& exception_state) {
  // https://www.w3.org/TR/web-animations-1/#dom-keyframeeffect-pseudoelement
  if (pseudo.IsNull()) {
    return true;
  }

  AtomicString pseudo_argument = g_null_atom;
  PseudoId pseudo_id = pseudo.starts_with(':')
                           ? CSSSelectorParser::ParsePseudoElement(
                                 pseudo, /*parent=*/nullptr, pseudo_argument)
                           : kPseudoIdInvalid;

  switch (pseudo_id) {
    case kPseudoIdInvalid:
    case kPseudoIdNone:
      exception_state.ThrowDOMException(
          DOMExceptionCode::kSyntaxError,
          StrCat({pseudo, " is a syntactically invalid pseudo-element"}));
      return false;

      // From the spec:
      // Syntactically invalid pseudo-elements as well as pseudo-elements for
      // which the user agent has no usable level of support are both deemed
      // invalid.
      // TODO(kevers): Are there any pseudos that belong in this second bucket?
      // Currently input::placeholder is not animated on any of the major web
      // platforms, though handled inconsistently. Failure to animate
      // ::placeholder seems like a bug rather than a technical limitation.

    default: {
      // Convert to canonical form.
      if (!pseudo.starts_with("::")) {
        pseudo = StrCat({":", pseudo});
      }
      // Pseudo-element names are ASCII case-insensitive, but functional
      // pseudo-element arguments (such as <custom-ident> view-transition-name
      // or highlight-name) are case-sensitive. Only lowercase the
      // pseudo-element name prior to any '(' token.
      wtf_size_t paren_index = pseudo.find('(');
      if (paren_index == kNotFound) {
        pseudo = pseudo.ToAsciiLower();
      } else {
        pseudo = StrCat({pseudo.substr(0, paren_index).ToAsciiLower(),
                         pseudo.subview(paren_index)});
      }
      return true;
    }
  }
}

Element* ResolveTargetFromEffectTarget(Element* effect_target) {
  Element* target = effect_target;
  while (target) {
    if (auto* pseudo = DynamicTo<PseudoElement>(target)) {
      if (!pseudo->parentElement()) {
        return nullptr;
      }
      target = &pseudo->UltimateOriginatingElement();
      continue;
    }
    const ShadowRoot* outermost_ua_root = nullptr;
    for (const ShadowRoot* root = target->ContainingShadowRoot(); root;
         root = root->host().ContainingShadowRoot()) {
      if (root->IsUserAgent()) {
        outermost_ua_root = root;
      }
    }
    if (outermost_ua_root) {
      target = &outermost_ua_root->host();
      continue;
    }
    break;
  }
  return target;
}

enum class KeyframeOrderStrategy { kSpecifiedOrdering, kCssKeyframeOrdering };

Vector<int> CalculateKeyframeOrdering(const KeyframeVector& keyframes,
                                      KeyframeOrderStrategy strategy) {
  Vector<int> indices;
  indices.ReserveInitialCapacity(keyframes.size());
  for (wtf_size_t i = 0; i < keyframes.size(); i++) {
    indices.push_back(i);
  }

  if (keyframes.empty()) {
    return indices;
  }

  if (strategy == KeyframeOrderStrategy::kSpecifiedOrdering) {
    auto less_than = [&keyframes](int a, int b) {
      // Sort by original index
      return keyframes[a]->Index() < keyframes[b]->Index();
    };
    std::stable_sort(indices.begin(), indices.end(), less_than);
  } else {
    // CSS keyframe order.
    auto less_than = [&keyframes](int a, int b) {
      auto* first = keyframes[a].Get();
      auto* second = keyframes[b].Get();
      // Sort plain percentages ahead of timeline offsets
      if (first->GetTimelineOffset().has_value() !=
          second->GetTimelineOffset().has_value()) {
        return second->GetTimelineOffset().has_value();
      }
      // Sort timeline offsets by original index.
      if (first->GetTimelineOffset().has_value()) {
        return first->Index() < second->Index();
      }
      // Sort plain percentages by offset.
      return first->Offset() < second->Offset();
    };
    std::stable_sort(indices.begin(), indices.end(), less_than);
  }
  return indices;
}

}  // namespace

KeyframeEffect* KeyframeEffect::Create(
    ScriptState* script_state,
    Element* element,
    const ScriptValue& keyframes,
    const V8UnionKeyframeEffectOptionsOrUnrestrictedDouble* options,
    ExceptionState& exception_state) {
  Document* document = element ? &element->GetDocument() : nullptr;
  Timing timing = TimingInput::Convert(options, document, exception_state);
  if (exception_state.HadException())
    return nullptr;

  EffectModel::CompositeOperation composite = EffectModel::kCompositeReplace;
  EffectModel::IterationCompositeOperation iteration_composite =
      EffectModel::kIterationCompositeReplace;
  String pseudo = String();
  if (options->IsKeyframeEffectOptions()) {
    auto* effect_options = options->GetAsKeyframeEffectOptions();
    composite = EffectModel::EnumToCompositeOperation(
        effect_options->composite().AsEnum());
    if (!effect_options->pseudoElement().IsNull()) {
      pseudo = effect_options->pseudoElement();
      if (!ValidatePseudoElement(pseudo, exception_state)) {
        return nullptr;
      }
    }
    if (RuntimeEnabledFeatures::CSSAnimationIterationCompositeEnabled() &&
        effect_options->hasIterationComposite()) {
      iteration_composite = EffectModel::EnumToIterationCompositeOperation(
          effect_options->iterationComposite().AsEnum());
    }
  }

  KeyframeEffectModelBase* model = EffectInput::Convert(
      element, keyframes, composite, script_state, exception_state);
  if (exception_state.HadException())
    return nullptr;

  model->SetIterationComposite(iteration_composite);
  KeyframeEffect* effect =
      MakeGarbageCollected<KeyframeEffect>(element, model, timing);

  if (!pseudo.empty()) {
    effect->target_pseudo_ = pseudo;
    if (element) {
      element->GetDocument().UpdateStyleAndLayoutTreeForElement(
          element, DocumentUpdateReason::kWebAnimation);

      AtomicString pseudo_argument = g_null_atom;

      PseudoId pseudo_id = CSSSelectorParser::ParsePseudoElement(
          pseudo, element, pseudo_argument);
      effect->effect_target_ =
          element->GetStyledPseudoElement(pseudo_id, pseudo_argument);
      DCHECK(!effect->effect_target_ ||
             ResolveTargetFromEffectTarget(effect->effect_target_) ==
                 effect->target());
      // TODO(crbug.com/468323247): GetStyledPseudoElement can return null even
      // though the pseudo name is valid. Resolve how to handle this case. An
      // example is setting up a KeyframeEffect on element::after before setting
      // the content property on the pseudo.
    }
  }
  return effect;
}

KeyframeEffect* KeyframeEffect::Create(ScriptState* script_state,
                                       Element* element,
                                       const ScriptValue& keyframes,
                                       ExceptionState& exception_state) {
  KeyframeEffectModelBase* model =
      EffectInput::Convert(element, keyframes, EffectModel::kCompositeReplace,
                           script_state, exception_state);
  if (exception_state.HadException())
    return nullptr;
  return MakeGarbageCollected<KeyframeEffect>(element, model, Timing());
}

KeyframeEffect* KeyframeEffect::Create(ScriptState* script_state,
                                       KeyframeEffect* source,
                                       ExceptionState& exception_state) {
  Timing new_timing = source->SpecifiedTiming();
  KeyframeEffectModelBase* model = source->Model()->Clone();
  // As we already have both target and EffectTarget, we can short-circuit
  // the conversion. A copied effect is a new script-created KeyframeEffect and
  // does not inherit transition priority or CSS event delegates from `source`.
  KeyframeEffect* clone = MakeGarbageCollected<KeyframeEffect>(
      source->target(), model, new_timing, kDefaultPriority,
      /*event_delegate=*/nullptr);
  Element* effect_target = source->EffectTarget();
  clone->effect_target_ = effect_target;
  clone->setPseudoElement(source->pseudoElement(), exception_state);
  DCHECK(!effect_target || !effect_target->isConnected() ||
         ResolveTargetFromEffectTarget(effect_target) == source->target());
  return clone;
}

KeyframeEffect::KeyframeEffect(Element* target,
                               KeyframeEffectModelBase* model,
                               const Timing& timing,
                               Priority priority,
                               EventDelegate* event_delegate)
    : AnimationEffect(timing, event_delegate),
      effect_target_(target),
      target_element_(ResolveTargetFromEffectTarget(target)),
      target_pseudo_(),
      model_(model),
      sampled_effect_(nullptr),
      priority_(priority),
      ignore_css_keyframes_(false) {
  DCHECK(model_);
  CHECK(!target_element_ || !target_element_->IsPseudoElement());

  // Fix pseudo-element name for CSS animations and transitions.
  if (IsA<PseudoElement>(target)) {
    target_pseudo_ = PseudoElement::PseudoElementNameForEvents(target);
  }

  CountAnimatedProperties();
}

KeyframeEffect::~KeyframeEffect() = default;

void KeyframeEffect::setTarget(Element* new_target) {
  DCHECK(!new_target || !new_target->IsPseudoElement());
  target_element_ = ResolveTargetFromEffectTarget(new_target);
  RefreshTarget();
}

const String& KeyframeEffect::pseudoElement() const {
  return target_pseudo_;
}

void KeyframeEffect::setPseudoElement(String pseudo,
                                      ExceptionState& exception_state) {
  if (ValidatePseudoElement(pseudo, exception_state)) {
    target_pseudo_ = pseudo;
    RefreshTarget();
  }
}

void KeyframeEffect::RefreshTarget() {
  Element* new_target;
  if (!target_element_) {
    new_target = nullptr;
  } else if (target_pseudo_.empty()) {
    new_target = target_element_;
  } else {
    target_element_->GetDocument().UpdateStyleAndLayoutTreeForElement(
        target_element_, DocumentUpdateReason::kWebAnimation);
    AtomicString argument;
    PseudoId pseudoId = CSSSelectorParser::ParsePseudoElement(
        target_pseudo_, target_element_, argument);
    new_target = target_element_->GetPseudoElement(pseudoId, argument);
  }

  if (new_target != effect_target_) {
    DetachTarget(GetAnimation());
    effect_target_ = new_target;
    AttachTarget(GetAnimation());
    InvalidateAndNotifyOwner();
  }
}

void KeyframeEffect::UpdateEffectTarget(PseudoElement* new_effect_target) {
  DetachTarget(GetAnimation());
  effect_target_ = new_effect_target;
  if (new_effect_target) {
    target_element_ = ResolveTargetFromEffectTarget(new_effect_target);
  }
  AttachTarget(GetAnimation());
  InvalidateAndNotifyOwner();
  if (Animation* animation = GetAnimation();
      animation && new_effect_target &&
      new_effect_target->GetDocument().InStyleRecalc()) {
    animation->UpdateIfNecessary();
    new_effect_target->GetDocument()
        .GetStyleEngine()
        .AddPendingAnimationStyleRecalc(*new_effect_target);
  }
}

V8CompositeOperation KeyframeEffect::composite() const {
  return V8CompositeOperation(
      EffectModel::CompositeOperationToEnum(CompositeInternal()));
}

void KeyframeEffect::setComposite(const V8CompositeOperation& composite) {
  Model()->SetComposite(
      EffectModel::EnumToCompositeOperation(composite.AsEnum()));

  ClearEffects();
  InvalidateAndNotifyOwner();
}

V8IterationCompositeOperation KeyframeEffect::iterationComposite() const {
  return V8IterationCompositeOperation(
      EffectModel::IterationCompositeOperationToEnum(
          Model()->IterationComposite()));
}

void KeyframeEffect::setIterationComposite(
    const V8IterationCompositeOperation& iteration_composite) {
  Model()->SetIterationComposite(EffectModel::EnumToIterationCompositeOperation(
      iteration_composite.AsEnum()));

  ClearEffects();
  InvalidateAndNotifyOwner();
}

// Returns a list of 'ComputedKeyframes'. A ComputedKeyframe consists of the
// normal keyframe data combined with the computed offset for the given
// keyframe.
// https://w3.org/TR/web-animations-1/#dom-keyframeeffect-getkeyframes
HeapVector<ScriptObject> KeyframeEffect::getKeyframes(
    ScriptState* script_state) {
  if (Animation* animation = GetAnimation()) {
    animation->FlushPendingUpdates();
    if (AnimationTimeline* timeline = animation->TimelineInternal()) {
      animation->ResolveTimelineOffsets(timeline->GetTimelineRange());
    }
  }

  HeapVector<ScriptObject> computed_keyframes;
  if (!model_->HasFrames() || !script_state->ContextIsValid())
    return computed_keyframes;

  // Per CSS Animations 2, getKeyframes() returns computed keyframes only when
  // the effect is associated with a CSSAnimation and its keyframes have not
  // been replaced by a successful call to setKeyframes().
  // https://drafts.csswg.org/css-animations-2/#keyframes
  const bool use_css_computed_keyframes =
      !ignore_css_keyframes_ && model_->IsCssKeyframeEffectModel() &&
      GetAnimation() && GetAnimation()->IsCSSAnimation();

  KeyframeVector keyframes = use_css_computed_keyframes
                                 ? model_->GetComputedKeyframes(EffectTarget())
                                 : model_->GetFrames();

  KeyframeOrderStrategy strategy =
      use_css_computed_keyframes ? KeyframeOrderStrategy::kCssKeyframeOrdering
                                 : KeyframeOrderStrategy::kSpecifiedOrdering;
  Vector<int> indices = CalculateKeyframeOrdering(keyframes, strategy);

  Vector<double> computed_offsets =
      KeyframeEffectModelBase::GetComputedOffsets(keyframes);
  computed_keyframes.ReserveInitialCapacity(keyframes.size());
  ScriptState::Scope scope(script_state);
  for (wtf_size_t i = 0; i < keyframes.size(); i++) {
    V8ObjectBuilder object_builder(script_state);
    keyframes[indices[i]]->AddKeyframePropertiesToV8Object(object_builder,
                                                           target());
    object_builder.AddNumber("computedOffset", computed_offsets[indices[i]]);
    computed_keyframes.push_back(object_builder.ToScriptObject());
  }

  return computed_keyframes;
}

void KeyframeEffect::setKeyframes(ScriptState* script_state,
                                  const ScriptValue& keyframes,
                                  ExceptionState& exception_state) {
  StringKeyframeVector new_keyframes = EffectInput::ParseKeyframesArgument(
      target(), keyframes, script_state, exception_state);
  if (exception_state.HadException())
    return;

  ignore_css_keyframes_ = true;

  if (auto* model = DynamicTo<TransitionKeyframeEffectModel>(Model()))
    SetModel(model->CloneAsEmptyStringKeyframeModel());

  DCHECK(Model()->IsStringKeyframeEffectModel());
  SetKeyframes(new_keyframes);
}

void KeyframeEffect::SetModel(KeyframeEffectModelBase* model) {
  DCHECK(model);
  if (model_ == model) {
    return;
  }
  model_ = model;
  // Replacing the model invalidates any existing sampled effect (the new model
  // may have already been sampled at the same fraction during style resolution,
  // e.g. as part of an InertEffect in CSSAnimationUpdate).
  ClearEffects();
}

void KeyframeEffect::SetKeyframes(StringKeyframeVector keyframes) {
  To<StringKeyframeEffectModel>(Model())->SetFrames(keyframes);

  // Changing the keyframes will invalidate any sampled effect, as well as
  // potentially affect the effect owner.
  const TargetStyleInvalidation style_invalidation = ClearEffects();
  // ClearEffects() only invalidates target style when a sampled effect was
  // present. When the effect is current without a sampled effect (e.g. in its
  // before phase with fill: none), style recalc is still required to snapshot
  // the new keyframes and refresh ComputedStyle animation flags. This only runs
  // on explicit setKeyframes() calls, not per-frame ticks.
  if (style_invalidation == TargetStyleInvalidation::kNotInvalidated &&
      IsCurrent() &&
      RuntimeEnabledFeatures::
          TrackTransformAnimationAxisAlignmentInStyleEnabled()) {
    InvalidateEffectTargetStyle();
  }
  InvalidateAndNotifyOwner();
  CountAnimatedProperties();
}

bool KeyframeEffect::Affects(const PropertyHandle& property) const {
  return model_->Affects(property);
}

bool KeyframeEffect::HasRevert() const {
  return model_->HasRevert();
}

void KeyframeEffect::NotifySampledEffectRemovedFromEffectStack() {
  sampled_effect_ = nullptr;
}

CompositorAnimations::FailureReasons
KeyframeEffect::CheckCanStartAnimationOnCompositor(
    const PaintArtifactCompositor* paint_artifact_compositor,
    Animation::CompositingDecisionState& state,
    double animation_playback_rate,
    StartOnCompositorReason start_reason) {
  // There would be no reason to composite an effect that has no keyframes; it
  // has no visual result.
  if (model_->Properties().empty())
    state.disposition |= CompositorAnimations::kInvalidAnimationOrEffect;

  // There would be no reason to composite an effect that has no target; it has
  // no visual result.
  if (!effect_target_) {
    state.disposition |= CompositorAnimations::kInvalidAnimationOrEffect;
  } else if (IsCurrent() ||
             start_reason == StartOnCompositorReason::kAnimationTrigger) {
    if (effect_target_->GetComputedStyle() &&
        effect_target_->GetComputedStyle()->HasOffset())
      state.disposition |= CompositorAnimations::kTargetHasCSSOffset;

    // Do not animate a property on the compositor that is marked important.
    if (AffectsImportantProperty())
      state.disposition |= CompositorAnimations::kAffectsImportantProperty;

    CompositorAnimations::CheckCanStartAnimationOnCompositor(
        SpecifiedTiming(), NormalizedTiming(), *effect_target_, GetAnimation(),
        state, *Model(), paint_artifact_compositor, animation_playback_rate);
  }

  return state.disposition;
}

void KeyframeEffect::StartAnimationOnCompositor(
    int group,
    std::optional<base::TimeDelta> start_time,
    std::optional<base::TimeDelta> hold_time,
    double animation_playback_rate,
    CompositorAnimation* compositor_animation,
    bool is_monotonic_timeline,
    bool is_boundary_aligned) {
  DCHECK(compositor_keyframe_model_ids_.empty());
  // TODO(petermayo): Maybe we should recheck that we can start on the
  // compositor if we have the compositable IDs somewhere.

  if (!compositor_animation)
    compositor_animation = GetAnimation()->GetCompositorAnimation();

  DCHECK(compositor_animation);
  DCHECK(effect_target_);
  DCHECK(Model());

  CompositorAnimations::StartAnimationOnCompositor(
      *effect_target_, group, start_time, hold_time, SpecifiedTiming(),
      NormalizedTiming(), GetAnimation(), *compositor_animation, *Model(),
      compositor_keyframe_model_ids_, animation_playback_rate,
      is_monotonic_timeline, is_boundary_aligned);
  DCHECK(!compositor_keyframe_model_ids_.empty());
}

bool KeyframeEffect::HasActiveAnimationsOnCompositor() const {
  if (compositor_keyframe_model_ids_.empty()) {
    return false;
  }
  return GetAnimation()->HasActiveAnimationsOnCompositor();
}

bool KeyframeEffect::HasActiveAnimationsOnCompositor(
    const PropertyHandle& property) const {
  return HasActiveAnimationsOnCompositor() &&
         model_->DynamicProperties().Contains(property);
}

bool KeyframeEffect::CancelAnimationOnCompositor(
    CompositorAnimation* compositor_animation) {
  if (compositor_keyframe_model_ids_.empty()) {
    return false;
  }

  // Don't check effect_target_->GetLayoutObject(); we might be here because
  // it's *just* been set to null.
  if (!effect_target_) {
    return false;
  }

  DCHECK(Model());
  if (compositor_animation) {
    for (const auto& compositor_keyframe_model_id :
         compositor_keyframe_model_ids_) {
      compositor_animation->RemoveKeyframeModel(compositor_keyframe_model_id);
    }
  }
  compositor_keyframe_model_ids_.clear();
  return true;
}

void KeyframeEffect::CancelIncompatibleAnimationsOnCompositor() {
  if (effect_target_ && GetAnimation() && model_->HasFrames()) {
    DCHECK(Model());
    CompositorAnimations::CancelIncompatibleAnimationsOnCompositor(
        *effect_target_, *GetAnimation(), *Model());
  }
}

void KeyframeEffect::PauseAnimationForTestingOnCompositor(
    base::TimeDelta hold_time) {
  DCHECK(!compositor_keyframe_model_ids_.empty());
  if (!effect_target_ || !effect_target_->GetLayoutObject())
    return;
  DCHECK(GetAnimation());
  DCHECK(Model());
  for (const auto& compositor_keyframe_model_id :
       compositor_keyframe_model_ids_) {
    CompositorAnimations::PauseAnimationForTestingOnCompositor(
        *effect_target_, *GetAnimation(), compositor_keyframe_model_id,
        hold_time, *Model());
  }
}

void KeyframeEffect::AttachCompositedLayers() {
  DCHECK(effect_target_);
  DCHECK(GetAnimation());
  CompositorAnimation* compositor_animation =
      GetAnimation()->GetCompositorAnimation();
  if (compositor_animation && !Model()->RequiresPropertyNode()) {
    compositor_animation->AttachPaintWorkletElement();
    return;
  }
  CompositorAnimations::AttachCompositedLayers(*effect_target_,
                                               compositor_animation);
}

bool KeyframeEffect::HasAnimation() const {
  return !!owner_;
}

bool KeyframeEffect::HasPlayingAnimation() const {
  return owner_ && owner_->Playing();
}

void KeyframeEffect::Trace(Visitor* visitor) const {
  visitor->Trace(effect_target_);
  visitor->Trace(target_element_);
  visitor->Trace(model_);
  visitor->Trace(sampled_effect_);
  AnimationEffect::Trace(visitor);
}

namespace {

using TransformPropertiesArray = std::array<const CSSProperty*, 4>;

const TransformPropertiesArray& TransformProperties() {
  static const TransformPropertiesArray kTransformProperties{
      &GetCSSPropertyTransform(), &GetCSSPropertyScale(),
      &GetCSSPropertyRotate(), &GetCSSPropertyTranslate()};
  return kTransformProperties;
}

}  // namespace

bool KeyframeEffect::UpdateBoxSizeAndCheckTransformAxisAlignment(
    const gfx::SizeF& box_size) {
  const KeyframeEffectModelBase::TransformAxisAlignmentInfo info =
      Model()->GetTransformAxisAlignmentInfo();
  if (!info.has_transform) {
    return true;
  }

  if (Animation* animation = GetAnimation(); animation && effect_target_size_) {
    bool restart_required =
        ((info.box_size_dependencies & TransformOperation::kDependsWidth) &&
         (effect_target_size_->width() != box_size.width())) ||
        ((info.box_size_dependencies & TransformOperation::kDependsHeight) &&
         (effect_target_size_->height() != box_size.height()));
    if (restart_required) {
      animation->RestartAnimationOnCompositor(
          Animation::CompositorPendingReason::kPendingSafeRestart);
    }
  }

  effect_target_size_ = box_size;

  return info.preserves_axis_alignment;
}

bool KeyframeEffect::IsIdentityOrTranslation() const {
  for (const auto* property : TransformProperties()) {
    const auto* keyframes =
        Model()->GetPropertySpecificKeyframes(PropertyHandle(*property));
    if (!keyframes)
      continue;

    for (const auto& keyframe : *keyframes) {
      if (const auto* value = keyframe->GetCompositorKeyframeValue()) {
        if (!To<CompositorKeyframeTransform>(value)
                 ->GetTransformOperations()
                 .IsIdentityOrTranslation()) {
          return false;
        }
      }
    }
  }
  return true;
}

EffectModel::CompositeOperation KeyframeEffect::CompositeInternal() const {
  return model_->Composite();
}

KeyframeEffect::TargetStyleInvalidation KeyframeEffect::ApplyEffects() {
  DCHECK(IsInEffect());
  if (!effect_target_ || !model_->HasFrames()) {
    return TargetStyleInvalidation::kNotInvalidated;
  }

  if (GetAnimation() && HasIncompatibleStyle()) {
    GetAnimation()->SetCompositorPending(
        Animation::CompositorPendingReason::kPendingCancel);
  }

  std::optional<double> iteration = CurrentIteration();
  DCHECK(iteration);
  DCHECK_GE(iteration.value(), 0);
  bool changed = false;

  TimingFunction::LimitDirection limit_direction =
      TimingCalculations::LimitDirectionForPhase(GetPhase(),
                                                 IsCurrentDirectionForward());

  if (sampled_effect_) {
    changed =
        model_->Sample(ClampTo<int>(iteration.value(), 0), Progress().value(),
                       limit_direction, NormalizedTiming().iteration_duration,
                       sampled_effect_->MutableInterpolations());
  } else {
    HeapVector<Member<Interpolation>> interpolations;
    model_->Sample(ClampTo<int>(iteration.value(), 0), Progress().value(),
                   limit_direction, NormalizedTiming().iteration_duration,
                   interpolations);
    if (!interpolations.empty()) {
      auto* sampled_effect =
          MakeGarbageCollected<SampledEffect>(this, owner_->SequenceNumber());
      sampled_effect->MutableInterpolations().swap(interpolations);
      sampled_effect_ = sampled_effect;
      effect_target_->EnsureElementAnimations().GetEffectStack().Add(
          sampled_effect);
      changed = true;
    } else {
      return TargetStyleInvalidation::kNotInvalidated;
    }
  }

  if (changed) {
    InvalidateEffectTargetStyle();
    return TargetStyleInvalidation::kInvalidated;
  }
  return TargetStyleInvalidation::kNotInvalidated;
}

KeyframeEffect::TargetStyleInvalidation KeyframeEffect::ClearEffects() {
  if (!sampled_effect_) {
    return TargetStyleInvalidation::kNotInvalidated;
  }
  sampled_effect_->Clear();
  sampled_effect_ = nullptr;
  if (GetAnimation())
    GetAnimation()->RestartAnimationOnCompositor();
  InvalidateEffectTargetStyle();
  Invalidate();
  return TargetStyleInvalidation::kInvalidated;
}

void KeyframeEffect::InvalidateEffectTargetStyle() {
  if (!effect_target_) {
    return;
  }
  Document& target_document = effect_target_->GetDocument();
  if (target_document.Lifecycle().InDetach()) {
    return;
  }
  if (!RuntimeEnabledFeatures::SyncCrossDocumentAnimationTimingEnabled()) {
    effect_target_->SetNeedsAnimationStyleRecalc();
    return;
  }

  // Guard against a change in a cross-document animation synchronously
  // invalidating the style of a document that has already completed style
  // recalculation, as it would create a lifecycle violation. If the target
  // document is already marked as having a clean style (or is rebuilding its
  // layout tree), defer dirtying the style bit until the next update cycle.
  bool should_defer = target_document.GetStyleEngine().InRebuildLayoutTree();
  if (!should_defer && target_document.Lifecycle().GetState() >=
                           DocumentLifecycle::kStyleClean) {
    auto should_defer_for_doc = [&target_document](const Document* doc) {
      if (!doc || doc == &target_document) {
        return false;
      }
      if (doc->Lifecycle().InDetach() || doc->InStyleRecalc() ||
          !doc->Lifecycle().StateAllowsTreeMutations() ||
          !doc->GetStyleEngine().MarkStyleDirtyAllowed()) {
        return true;
      }
      return doc->GetFrame() && target_document.GetFrame() &&
             doc->GetFrame()->Tree().IsDescendantOf(target_document.GetFrame());
    };
    Animation* animation = GetAnimation();
    const Document* animation_document =
        animation ? animation->GetDocument() : nullptr;
    const Document* owning_document =
        (animation && animation->OwningElement())
            ? &animation->OwningElement()->GetDocument()
            : nullptr;
    const Document* timeline_document =
        (animation && animation->TimelineInternal())
            ? animation->TimelineInternal()->GetDocument()
            : nullptr;
    should_defer = should_defer_for_doc(animation_document) ||
                   should_defer_for_doc(owning_document) ||
                   should_defer_for_doc(timeline_document);
  }
  if (should_defer) {
    target_document.GetAgent().event_loop()->EnqueueMicrotask(
        BindOnce(&Element::SetNeedsAnimationStyleRecalc,
                 WrapWeakPersistent(effect_target_.Get())));
    return;
  }
  effect_target_->SetNeedsAnimationStyleRecalc();
}

void KeyframeEffect::UpdateChildrenAndEffects(bool has_current_changed) const {
  if (!model_->HasFrames())
    return;
  DCHECK(owner_);
  TargetStyleInvalidation style_invalidation =
      TargetStyleInvalidation::kNotInvalidated;
  if (IsInEffect() && !owner_->EffectSuppressed() &&
      !owner_->ReplaceStateRemoved()) {
    style_invalidation = const_cast<KeyframeEffect*>(this)->ApplyEffects();
  } else {
    style_invalidation = const_cast<KeyframeEffect*>(this)->ClearEffects();
  }
  // ComputedStyle animation flags depend on IsCurrent(). When an effect enters
  // or leaves the current state without being in effect (e.g. before phase with
  // fill: none), ApplyEffects()/ClearEffects() did not invalidate target style.
  if (style_invalidation == TargetStyleInvalidation::kNotInvalidated &&
      has_current_changed &&
      RuntimeEnabledFeatures::
          TrackTransformAnimationAxisAlignmentInStyleEnabled()) {
    const_cast<KeyframeEffect*>(this)->InvalidateEffectTargetStyle();
  }
}

void KeyframeEffect::Attach(AnimationEffectOwner* owner) {
  AttachTarget(owner->GetAnimation());
  AnimationEffect::Attach(owner);
}

void KeyframeEffect::Detach() {
  DetachTarget(GetAnimation());
  AnimationEffect::Detach();
}

void KeyframeEffect::AttachTarget(Animation* animation) {
  if (!effect_target_ || !animation)
    return;
  effect_target_->EnsureElementAnimations().Animations().insert(animation);
  InvalidateEffectTargetStyle();
}

void KeyframeEffect::DetachTarget(Animation* animation) {
  if (effect_target_ && animation) {
    ElementAnimations* element_animations =
        effect_target_->GetElementAnimations();
    element_animations->Animations().erase(animation);
    if (RuntimeEnabledFeatures::SyncCrossDocumentAnimationTimingEnabled() &&
        animation->GetDeferredCompositingReasons() !=
            Animation::kNoPaintWorklet) {
      element_animations->RecalcCompositedStatus(
          effect_target_,
          Animation::CompositorPendingReason::kPendingEffectChange);
    }
  }
  // If we have sampled this effect previously, we need to purge that state.
  // ClearEffects takes care of clearing the cached sampled effect, informing
  // the target that it needs to refresh its style, and doing any necessary
  // update on the compositor.
  ClearEffects();
}

AnimationTimeDelta KeyframeEffect::CalculateTimeToEffectChange(
    bool forwards,
    std::optional<AnimationTimeDelta> local_time,
    AnimationTimeDelta time_to_next_iteration) const {
  const AnimationTimeDelta start_time = NormalizedTiming().start_delay;

  const AnimationTimeDelta end_time_minus_end_delay =
      start_time + NormalizedTiming().active_duration;

  const AnimationTimeDelta end_time =
      end_time_minus_end_delay + NormalizedTiming().end_delay;

  const AnimationTimeDelta after_time =
      std::min(end_time_minus_end_delay, end_time);

  Timing::Phase phase = GetPhase();
  DCHECK(local_time || phase == Timing::kPhaseNone);
  switch (phase) {
    case Timing::kPhaseNone:
      return AnimationTimeDelta::Max();
    case Timing::kPhaseBefore:
      if (!forwards) {
        // If the animation is reversed and we have a start delay, we need an
        // additional tick to ensure the finished promise is resolved.
        return start_time > local_time
                   ? std::max(local_time.value(), AnimationTimeDelta())
                   : AnimationTimeDelta::Max();
      }
      // Return value is clamped at 0 to prevent unexpected results that could
      // be caused by returning negative values.
      return std::max(start_time - local_time.value(), AnimationTimeDelta());
    case Timing::kPhaseActive:
      if (forwards) {
        // Need service to apply fill / fire events.
        const AnimationTimeDelta time_to_end = after_time - local_time.value();
        if (RequiresIterationEvents()) {
          return std::min(time_to_end, time_to_next_iteration);
        }
        return time_to_end;
      } else {
        const AnimationTimeDelta time_to_start =
            std::max(local_time.value() - start_time, AnimationTimeDelta());
        if (RequiresIterationEvents()) {
          const AnimationTimeDelta reverse_time_to_next_iteration = std::max(
              NormalizedTiming().iteration_duration - time_to_next_iteration,
              AnimationTimeDelta());
          return std::min(time_to_start, reverse_time_to_next_iteration);
        }
        return time_to_start;
      }
    case Timing::kPhaseAfter:
      DCHECK(TimingCalculations::GreaterThanOrEqualToWithinTimeTolerance(
          local_time.value(), after_time));
      if (forwards) {
        // If an animation has a positive-valued end delay, we need an
        // additional tick at the end time to ensure that the finished event is
        // delivered.
        return end_time > local_time ? end_time - local_time.value()
                                     : AnimationTimeDelta::Max();
      }
      return std::max(local_time.value() - after_time, AnimationTimeDelta());
    default:
      NOTREACHED();
  }
}

std::optional<AnimationTimeDelta> KeyframeEffect::TimelineDuration() const {
  if (GetAnimation() && GetAnimation()->TimelineInternal()) {
    return GetAnimation()->TimelineInternal()->GetDuration();
  }
  return std::nullopt;
}

// Returns true if transform, translate, rotate or scale is composited
// and a motion path or other transform properties
// has been introduced on the element
bool KeyframeEffect::HasIncompatibleStyle() const {
  if (!effect_target_->GetComputedStyle())
    return false;

  if (HasActiveAnimationsOnCompositor()) {
    if (effect_target_->GetComputedStyle()->HasOffset()) {
      for (const auto* property : TransformProperties()) {
        if (Affects(PropertyHandle(*property))) {
          return true;
        }
      }
    }
  }

  return false;
}

bool KeyframeEffect::AffectsImportantProperty() const {
  if (!effect_target_->GetComputedStyle())
    return false;

  const CSSBitset* important_properties =
      effect_target_->GetComputedStyle()->GetBaseImportantSet();

  if (!important_properties)
    return false;

  for (CSSPropertyID property_id : *important_properties) {
    if (Affects(PropertyHandle(CSSProperty::Get(property_id))))
      return true;
  }

  return false;
}

ActiveInterpolationsMap KeyframeEffect::InterpolationsForCommitStyles() {
  CHECK_EQ(target(), EffectTarget());

  // If the associated animation has been removed, it needs to be temporarily
  // reintroduced to the effect stack in order to be including in the
  // interpolations map. We also check to see if progress is available, as we
  // cannot commit styles if the animation was canceled after being removed.
  bool reapply_effects = owner_->ReplaceStateRemoved() && !!Progress();
  if (reapply_effects) {
    ApplyEffects();
  }

  ActiveInterpolationsMap results = EffectStack::ActiveInterpolations(
      &EffectTarget()->GetElementAnimations()->GetEffectStack(),
      /*new_animations=*/nullptr,
      /*suppressed_animations=*/nullptr, kDefaultPriority, this);

  if (reapply_effects) {
    ClearEffects();
  }

  return results;
}

void KeyframeEffect::SetLogicalPropertyResolutionContext(
    WritingDirectionMode writing_direction) {
  if (auto* model = DynamicTo<StringKeyframeEffectModel>(Model())) {
    if (model->SetLogicalPropertyResolutionContext(writing_direction)) {
      ClearEffects();
      InvalidateAndNotifyOwner();
    }
  }
}

void KeyframeEffect::CountAnimatedProperties() const {
  if (target_element_) {
    Document& document = target_element_->GetDocument();
    for (const auto& property : model_->Properties()) {
      DCHECK(IsValidCSSPropertyID(property.GetCSSProperty().PropertyID()));
      document.CountAnimatedProperty(property.GetCSSProperty().PropertyID());
    }
  }
}

}  // namespace blink
