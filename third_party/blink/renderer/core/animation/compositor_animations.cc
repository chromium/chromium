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

#include "third_party/blink/renderer/core/animation/compositor_animations.h"

#include <algorithm>
#include <cmath>
#include <memory>

#include "base/debug/dump_without_crashing.h"
#include "cc/animation/animation_id_provider.h"
#include "cc/animation/filter_animation_curve.h"
#include "cc/animation/keyframe_effect.h"
#include "third_party/blink/public/platform/platform.h"
#include "third_party/blink/renderer/core/animation/animation_effect.h"
#include "third_party/blink/renderer/core/animation/compositing/specific_compositing_decision.h"
#include "third_party/blink/renderer/core/animation/css/compositor_keyframe_color.h"
#include "third_party/blink/renderer/core/animation/css/compositor_keyframe_double.h"
#include "third_party/blink/renderer/core/animation/css/compositor_keyframe_filter_operations.h"
#include "third_party/blink/renderer/core/animation/css/compositor_keyframe_invalid.h"
#include "third_party/blink/renderer/core/animation/css/compositor_keyframe_transform.h"
#include "third_party/blink/renderer/core/animation/css/compositor_keyframe_value.h"
#include "third_party/blink/renderer/core/animation/element_animations.h"
#include "third_party/blink/renderer/core/animation/keyframe_effect_model.h"
#include "third_party/blink/renderer/core/animation/timing_calculations.h"
#include "third_party/blink/renderer/core/css/background_color_paint_image_generator.h"
#include "third_party/blink/renderer/core/css/clip_path_paint_image_generator.h"
#include "third_party/blink/renderer/core/css/properties/computed_style_utils.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/css/resolver/cascade_filter.h"
#include "third_party/blink/renderer/core/dom/dom_node_ids.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/frame/web_feature.h"
#include "third_party/blink/renderer/core/layout/layout_box.h"
#include "third_party/blink/renderer/core/layout/layout_box_model_object.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/layout/svg/layout_svg_transformable_container.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/paint/compositing/compositing_reason_finder.h"
#include "third_party/blink/renderer/core/paint/filter_effect_builder.h"
#include "third_party/blink/renderer/core/paint/object_paint_properties.h"
#include "third_party/blink/renderer/platform/animation/animation_translation_util.h"
#include "third_party/blink/renderer/platform/animation/compositor_animation.h"
#include "third_party/blink/renderer/platform/graphics/compositing/paint_artifact_compositor.h"
#include "third_party/blink/renderer/platform/graphics/platform_paint_worklet_layer_painter.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/transforms/transform_operations.h"
#include "ui/gfx/animation/keyframe/animation_curve.h"
#include "ui/gfx/animation/keyframe/keyframed_animation_curve.h"

namespace blink {

namespace {

constexpr auto kCompositableProperties = std::to_array<CSSPropertyID>(
    {CSSPropertyID::kBackdropFilter, CSSPropertyID::kFilter,
     CSSPropertyID::kOpacity, CSSPropertyID::kRotate, CSSPropertyID::kScale,
     CSSPropertyID::kTransform, CSSPropertyID::kTranslate,
     // The following are native paint worklet properties and compositor support
     // hinges on having a corresponding paint image generator.
     CSSPropertyID::kBackgroundColor, CSSPropertyID::kClipPath});

bool ConsiderAnimationAsIncompatible(const Animation& animation,
                                     const Animation& animation_to_add,
                                     const EffectModel& effect_to_add) {
  if (&animation == &animation_to_add)
    return false;

  if (animation.PendingInternal())
    return true;

  switch (animation.CalculateAnimationPlayState()) {
    case V8AnimationPlayState::Enum::kIdle:
      return false;
    case V8AnimationPlayState::Enum::kRunning:
      return true;
    case V8AnimationPlayState::Enum::kPaused:
    case V8AnimationPlayState::Enum::kFinished:
      if (Animation::HasLowerCompositeOrdering(
              &animation, &animation_to_add,
              Animation::CompareAnimationsOrdering::kPointerOrder)) {
        return effect_to_add.AffectedByUnderlyingAnimations();
      }
      return true;
    default:
      NOTREACHED();
  }
}

bool IsTransformRelatedCSSProperty(const PropertyHandle property) {
  return property.GetCSSProperty().IDEquals(CSSPropertyID::kRotate) ||
         property.GetCSSProperty().IDEquals(CSSPropertyID::kScale) ||
         property.GetCSSProperty().IDEquals(CSSPropertyID::kTransform) ||
         property.GetCSSProperty().IDEquals(CSSPropertyID::kTranslate);
}

bool HasDeferredCompositingReason(
    Animation::DeferredCompositingReasons deferred_compositing_reasons,
    Animation::DeferredCompositingProperty property) {
  if (RuntimeEnabledFeatures::ConcurrentNativePaintWorkletsEnabled()) {
    return deferred_compositing_reasons & property;
  }
  // By default, only a single property can be animated on the compositor
  // thread within a single animation.
  return deferred_compositing_reasons == property;
}

bool HasIncompatibleAnimations(const Element& target_element,
                               const Animation& animation_to_add,
                               const EffectModel& effect_to_add) {
  if (!target_element.HasAnimations())
    return false;

  std::array<bool, kCompositableProperties.size()> affects_property;
  for (size_t i = 0; i < kCompositableProperties.size(); i++) {
    PropertyHandle property(CSSProperty::Get(kCompositableProperties[i]));
    affects_property[i] = effect_to_add.Affects(property);
  }

  ElementAnimations* element_animations = target_element.GetElementAnimations();
  DCHECK(element_animations);

  for (const auto& entry : element_animations->Animations()) {
    Animation* attached_animation = entry.key;
    const auto* effect =
        DynamicTo<KeyframeEffect>(attached_animation->effect());
    if (!effect || effect->EffectTarget() != target_element)
      continue;

    if (!ConsiderAnimationAsIncompatible(*attached_animation, animation_to_add,
                                         effect_to_add)) {
      continue;
    }

    for (size_t i = 0; i < kCompositableProperties.size(); i++) {
      if (!affects_property[i])
        continue;

      PropertyHandle property(CSSProperty::Get(kCompositableProperties[i]));
      if (effect->Affects(property))
        return true;
    }
  }

  return false;
}

void DefaultToUnsupportedProperty(AnimationCompositingDecisionState& state,
                                  const PropertyHandle& property) {
  state.disposition |= CompositorAnimations::kUnsupportedCSSProperty;
  if (state.specific_reasons) {
    state.specific_reasons->AddUnsupportedProperty(property);
  }
}

// True if it is a no-op custom property animation.
bool IsNoOpVariableAnimation(const PropertyHandle& property,
                             const LayoutObject* layout_object) {
  // If a CSS paint worklet was painted, a unique id will be generated. See
  // CSSPaintValue::GetImage for details.
  // TODO(kevers): Verify that we properly latch to the animation if initially
  // outside the paint apron and scrolled into the viewport.
  if (layout_object->FirstFragment().HasUniqueId()) {
    return false;
  }

  return property.GetCSSProperty().PropertyID() == CSSPropertyID::kVariable;
}

bool CompositedAnimationRequiresProperties(const PropertyHandle& property,
                                           LayoutObject* layout_object) {
  switch (property.GetCSSProperty().PropertyID()) {
    case CSSPropertyID::kRotate:
    case CSSPropertyID::kScale:
    case CSSPropertyID::kTranslate:
      if (layout_object && layout_object->IsSVGChild()) {
        return false;
      }
      [[fallthrough]];
    case CSSPropertyID::kTransform:
      return !layout_object ||
             CompositingReasonFinder::
                 ObjectTypeSupportsCompositedTransformAnimation(*layout_object);
    case CSSPropertyID::kOpacity:
    case CSSPropertyID::kBackdropFilter:
    case CSSPropertyID::kFilter:
      return true;
    default:
      return false;
  }
}

bool IsPartOfSVGResource(const LayoutObject& layout_object) {
  const LayoutObject* current = &layout_object;
  while (current) {
    if (current->IsSVGResourceContainer()) {
      return true;
    }
    current = current->Parent();
  }
  return false;
}

}  // namespace

CompositorAnimations::FailureReasons
CompositorAnimations::FromSpecificCompositingDecision(
    SpecificCompositingDecision decision) {
#define V(decision, disposition)                 \
  case SpecificCompositingDecision::k##decision: \
    return CompositorAnimations::k##disposition;
  switch (decision) {
    FOR_EACH_ADDITIONAL_COMPOSITING_REASON_WITH_DISPOSITION(V)
  }
#undef V
  NOTREACHED();
}

CompositorElementIdNamespace
CompositorAnimations::CompositorElementNamespaceForProperty(
    CSSPropertyID property) {
  switch (property) {
    case CSSPropertyID::kOpacity:
    case CSSPropertyID::kBackdropFilter:
      return CompositorElementIdNamespace::kPrimaryEffect;
    case CSSPropertyID::kRotate:
      return CompositorElementIdNamespace::kRotateTransform;
    case CSSPropertyID::kScale:
      return CompositorElementIdNamespace::kScaleTransform;
    case CSSPropertyID::kTranslate:
      return CompositorElementIdNamespace::kTranslateTransform;
    case CSSPropertyID::kTransform:
      return CompositorElementIdNamespace::kPrimaryTransform;
    case CSSPropertyID::kFilter:
      return CompositorElementIdNamespace::kEffectFilter;
    case CSSPropertyID::kBackgroundColor:
    case CSSPropertyID::kClipPath:
    case CSSPropertyID::kVariable:
      // TODO(crbug.com/883721): Variables and these raster-inducing properties
      // should not require the target element to have any composited property
      // tree nodes - i.e. should not need to check for existence of a property
      // tree node. For now, variable animations target the primary animation
      // target node - the effect namespace.
      return CompositorElementIdNamespace::kPrimaryEffect;
    default:
      NOTREACHED();
  }
}

CompositorAnimations::FailureReasons
CompositorAnimations::CheckCanStartEffectOnCompositor(
    const Timing& timing,
    const Timing::NormalizedTiming& normalized_timing,
    const Element& target_element,
    const Animation* animation_to_add,
    AnimationCompositingDecisionState& state,
    const EffectModel& effect,
    const PaintArtifactCompositor* paint_artifact_compositor,
    double animation_playback_rate) {
  if (state.specific_reasons) {
    state.specific_reasons->ResetDetails(
        {SpecificCompositingDecision::kUnsupportedPropertyName,
         /* via CompositorKeyframeValue */
         SpecificCompositingDecision::kUnsupportedCustomPropertyType,
         SpecificCompositingDecision::kAnimatedVariableHasOtherReference});
  }
  const auto& keyframe_effect = To<KeyframeEffectModelBase>(effect);

  // TODO(crbug.com/41133485): Compositor support for iterationComposite.
  if (keyframe_effect.IterationComposite() !=
      EffectModel::kIterationCompositeReplace) {
    state.disposition |= kEffectHasNonReplaceIterationCompositeMode;
  }

  LayoutObject* layout_object = target_element.GetLayoutObject();
  // Elements with subtrees containing will-change: contents are not
  // composited for animations as if the contents change the tiles
  // would need to be rerastered anyways.
  if (layout_object && layout_object->Style().SubtreeWillChangeContents()) {
    state.disposition |= kTargetHasInvalidCompositingState;
  }

  auto properties = keyframe_effect.DynamicProperties(&target_element);
  // If all properties are static, we don't need to composite. The animation
  // can only change at a phase boundary.
  if (properties.empty()) {
    state.disposition |= kAnimationHasNoVisibleChange;
  }
  if (keyframe_effect.HasStaticProperty()) {
    UseCounter::Count(target_element.GetDocument(),
                      WebFeature::kStaticPropertyInAnimation);
  }

  const bool missing_style_or_layout =
      !layout_object ||
      target_element.GetStyleChangeType() != StyleChangeType::kNoStyleChange;

  // Limit to one native property and one CSS custom property per animation,
  // and reject properties with unsupported inheritance.
  const ElementAnimations* element_animations =
      target_element.GetElementAnimations();
  DCHECK(element_animations);
  const CascadeFilter filter = target_element.GetCascadeFilter();
  for (const auto& property : properties) {
    if (!filter.Accepts(property.GetCSSProperty())) {
      DefaultToUnsupportedProperty(state, property);
    }

    const std::optional<AnimatedSourceProperty> tracked =
        GetAnimatedSourceProperty(property.GetCSSProperty().PropertyID());
    if (tracked &&
        element_animations->UnsupportedInheritedProperties().Has(*tracked)) {
      state.disposition |= kUnsupportedInheritance;
    }

    if (IsTransformRelatedCSSProperty(property)) {
      // We use this later in computing element IDs too.
      if (layout_object && !layout_object->IsTransformApplicable()) {
        // TODO(dbaron): We could consider ignoring the
        // transform-related property and still running the others on
        // the compositor.
        state.disposition |=
            kTransformRelatedPropertyCannotBeAcceleratedOnTarget;
      }
      if (const auto* svg_element = DynamicTo<SVGElement>(target_element)) {
        state.disposition |=
            CheckCanStartTransformAnimationOnCompositorForSVG(*svg_element);
        // TODO(https://crbug.com/1278452): When we make the transform tree
        // structure for SVG work like everything else, we should instead
        // start compositing animations of transform properties other than
        // transform.
        if (!property.GetCSSProperty().IDEquals(CSSPropertyID::kTransform))
          state.disposition |= kSVGTargetHasIndependentTransformProperty;
      }
    }

    // Presently native paint worklets only work with monotonic timelines.
    Animation::DeferredCompositingReasons deferred_compositing_reasons =
        Animation::DeferredCompositingProperty::kNoPaintWorklet;
    if (animation_to_add) {
      AnimationTimeline* timeline = animation_to_add->TimelineInternal();
      if (timeline && timeline->IsMonotonicallyIncreasing()) {
        deferred_compositing_reasons =
            animation_to_add->GetDeferredCompositingReasons();
      }
    }

    if (layout_object) {
      // Not having a layout object is a reason for not compositing marked
      // in CompositorAnimations::CheckCanStartElementOnCompositor.
      switch (property.GetCSSProperty().PropertyID()) {
        case CSSPropertyID::kBackgroundColor: {
          NativePaintImageGenerator* generator = nullptr;
          if (HasDeferredCompositingReason(
                  deferred_compositing_reasons,
                  Animation::DeferredCompositingProperty::
                      kBackgroundColorPaintWorklet)) {
            generator = target_element.GetDocument()
                            .GetFrame()
                            ->GetBackgroundColorPaintImageGenerator();
          }
          if (!generator ||
              !generator->GetAnimationIfCompositable(&target_element)) {
            DefaultToUnsupportedProperty(state, property);
          }
          break;
        }

        case CSSPropertyID::kClipPath: {
          NativePaintImageGenerator* generator = nullptr;
          if (HasDeferredCompositingReason(
                  deferred_compositing_reasons,
                  Animation::DeferredCompositingProperty::
                      kClipPathPaintWorklet)) {
            DCHECK(RuntimeEnabledFeatures::CompositeClipPathAnimationEnabled());
            generator = target_element.GetDocument()
                            .GetFrame()
                            ->GetClipPathPaintImageGenerator();
          }
          if (!generator ||
              !generator->GetAnimationIfCompositable(&target_element)) {
            DefaultToUnsupportedProperty(state, property);
          }
          break;
        }

        default:
          break;
      }
    }

    const PropertySpecificKeyframeVector& keyframes =
        *keyframe_effect.GetPropertySpecificKeyframes(property);
    DCHECK_GE(keyframes.size(), 2U);
    for (const auto& keyframe : keyframes) {
      if (keyframe->Composite() != EffectModel::kCompositeReplace &&
          !keyframe->IsNeutral()) {
        state.disposition |= kEffectHasNonReplaceCompositeMode;
      }

      bool property_not_supported = false;
      const CompositorKeyframeValue* keyframe_value =
          keyframe->GetCompositorKeyframeValue();

      // Forward any conversion failures to the decision state.
      if (keyframe_value && !keyframe_value->IsValid()) {
        To<CompositorKeyframeInvalid>(keyframe_value)
            ->AddToDecisionState(state);
        continue;
      }

      // FIXME: Determine candidacy based on the CSSValue instead of a snapshot
      // CompositorKeyframeValue.
      switch (property.GetCSSProperty().PropertyID()) {
        case CSSPropertyID::kOpacity:
          break;
        case CSSPropertyID::kRotate:
        case CSSPropertyID::kScale:
        case CSSPropertyID::kTranslate:
        case CSSPropertyID::kTransform:
          break;
        case CSSPropertyID::kFilter:
          if (keyframe_value &&
              To<CompositorKeyframeFilterOperations>(keyframe_value)
                  ->Operations()
                  .HasFilterThatMovesPixels()) {
            state.disposition |= kFilterRelatedPropertyMayMovePixels;
          }
          break;
        case CSSPropertyID::kBackdropFilter:
          // Backdrop-filter pixel moving filters do not change the layer bounds
          // like regular filters do, so they can still be composited. However,
          // reference filters cannot be interpolated or composited.
          if (keyframe->GetCompositorKeyframeValue() &&
              To<CompositorKeyframeFilterOperations>(
                  keyframe->GetCompositorKeyframeValue())
                  ->Operations()
                  .HasReferenceFilter()) {
            DefaultToUnsupportedProperty(state, property);
          }
          break;
        case CSSPropertyID::kBackgroundColor:
        case CSSPropertyID::kClipPath:
          // Handled above. No additional checks required on a per-keyframe
          // basis.
          break;
        case CSSPropertyID::kVariable: {
          // Custom properties are supported only if there is a paint worklet
          // registered for that property, and if the keyframe values are all of
          // the same supported type.
          if (keyframe_value) {
            DCHECK(keyframe_value->IsDouble() || keyframe_value->IsColor());
            // If a custom property is not used by CSS Paint, then we should not
            // support that on the compositor thread.
            if (layout_object &&
                !layout_object->Style().HasCSSPaintImagesUsingCustomProperty(
                    property.CustomPropertyName(),
                    layout_object->GetDocument())) {
              DefaultToUnsupportedProperty(state, property);
            }
            // TODO: Add support for keyframes containing different types
            if (!keyframes.front() ||
                !keyframes.front()->GetCompositorKeyframeValue() ||
                keyframes.front()->GetCompositorKeyframeValue()->GetType() !=
                    keyframe_value->GetType()) {
              state.disposition |= kMixedKeyframeValueTypes;
            }
          } else {
            property_not_supported = true;
          }
          break;
        }
        default:
          property_not_supported = true;
      }

      if (property_not_supported) {
        // We skip the rest of the loop in this case because a
        // compositor keyframe value is not expected.
        DefaultToUnsupportedProperty(state, property);
        break;
      }

      // Do not check for snapshots for NPWs (which do not use snapshots) and
      // for animations that are no-op due display lock (as we don't know
      // whether snapshots will be missing when the target is unlocked).
      const bool needs_compositor_keyframe_value =
          !missing_style_or_layout &&
          CompositedPropertyRequiresSnapshot(property);

      if (needs_compositor_keyframe_value &&
          !keyframe->GetCompositorKeyframeValue()) {
        // We cannot create a compositor animation without a compositor keyframe
        // value.
        state.disposition |= kInvalidAnimationOrEffect;

        // In theory, this should never be true, but due to the complexity of
        // the document lifecycle, it's possible that this occurs in the wild.
        // We track these cases to better understand them.
        if (!(state.disposition & kUnsupportedCSSProperty)) {
          if (RuntimeEnabledFeatures::DumpForAbsentKeyframeSnapshotsEnabled()) {
            base::debug::DumpWithoutCrashing();
          }
          UseCounter::Count(target_element.GetDocument(),
                            WebFeature::kCompositorKeyframeSnapshotMissing);
        }
      }
    }
  }

  if (missing_style_or_layout || CompositorPropertyAnimationsHaveNoEffect(
                                     target_element, animation_to_add, effect,
                                     paint_artifact_compositor)) {
    state.disposition |= kAnimationHasNoVisibleChange;
  }

  if (animation_to_add &&
      HasIncompatibleAnimations(target_element, *animation_to_add, effect)) {
    state.disposition |= kTargetHasIncompatibleAnimations;
  }

  CompositorTiming out;
  std::optional<base::TimeDelta> hold_time =
      animation_to_add ? animation_to_add->ComputeCompositorHoldTime()
                       : std::nullopt;
  if (!ConvertTimingForCompositor(timing, normalized_timing, hold_time, out,
                                  animation_playback_rate)) {
    state.disposition |= kEffectHasUnsupportedTimingParameters;
  }

  return state.disposition;
}

bool CompositorAnimations::CompositorPropertyAnimationsHaveNoEffect(
    const Element& target_element,
    const Animation* animation_to_add,
    const EffectModel& effect,
    const PaintArtifactCompositor* paint_artifact_compositor) {
  LayoutObject* layout_object = target_element.GetLayoutObject();

  if (!paint_artifact_compositor) {
    // TODO(pdr): This should return true. This likely only affects tests.
    return false;
  }

  if (layout_object && layout_object->Style().SubtreeWillChangeContents()) {
    // If the element has will-change: contents, then this function cannot
    // return a meaningful result, as we decline to generate layers in this
    // case. See also crbug.com/40061259 - some assumptions made in the below
    // function are weakened in this case, resulting in DCHECK failures.
    return false;
  }

  bool any_compositor_properties_missing = false;
  bool any_compositor_properties_present = false;

  const auto& keyframe_effect = To<KeyframeEffectModelBase>(effect);
  const auto& groups = keyframe_effect.GetPropertySpecificKeyframeGroups();
  // Static properties aren't animated on the compositor (see
  // GetAnimationOnCompositor()), so they don't need composited property nodes.
  // E.g. a static backdrop-filter animation isn't composited, see
  // CompositingReasonFinder::CompositingReasonsForAnimation().
  const bool skip_static_properties = RuntimeEnabledFeatures::
      SkipCompositingStaticBackdropFilterAnimationEnabled();
  const auto dynamic_properties =
      keyframe_effect.DynamicProperties(&target_element);
  bool has_paint_properties =
      layout_object && layout_object->FirstFragment().PaintProperties();
  for (const PropertyHandle& property : groups.Keys()) {
    if (!CompositedAnimationRequiresProperties(property, layout_object))
      continue;

    if (skip_static_properties && !dynamic_properties.Contains(property)) {
      continue;
    }

    if (!has_paint_properties) {
      // We have an animated property that requires a property node but no paint
      // properties.
      any_compositor_properties_missing = true;
      break;
    }

    CompositorElementId target_element_id =
        CompositorElementIdFromUniqueObjectId(
            layout_object->UniqueId(),
            CompositorAnimations::CompositorElementNamespaceForProperty(
                property.GetCSSProperty().PropertyID()));
    DCHECK(target_element_id);
    if (paint_artifact_compositor->HasComposited(target_element_id))
      any_compositor_properties_present = true;
    else
      any_compositor_properties_missing = true;
  }

  // Because animations are a direct compositing reason for paint properties,
  // the only case when we wouldn't have compositor paint properties if when
  // they were optimized out due to not having an effect. An example of this is
  // hidden animations that do not paint.
  if (any_compositor_properties_missing) {
    // Because we're only considering properties that are animated on this
    // element, we should either have all properties or be missing all
    // properties.
    DCHECK(!any_compositor_properties_present);
    return true;
  }

  // Properties composited via native paint worklets do not necessarily have
  // a paint property. In such cases, the unique ID is assigned at paint time
  // when the deferred image for the paint worklet is constructed.  If no ID
  // has been assigned yet, it may be because the element is outside the paint
  // apron. The animation should not run on the compositor until painted.
  if (animation_to_add && animation_to_add->GetDeferredCompositingReasons() !=
                              Animation::kNoPaintWorklet) {
    if (!layout_object || !layout_object->FirstFragment().HasUniqueId()) {
      return true;
    }
  }

  return false;
}

namespace {

// Returns true if `model` contains non-axis-aligned transform keyframes while
// an affected TransformPaintPropertyNode in `paint_properties` would cause
// PropertyTreeManager to omit the kClipAxisAlignment render surface (either
// HasActiveTransformAnimation() is false or TransformAnimationIsAxisAligned()
// is true).
bool HasStaleAxisAlignedTransformNode(
    const ObjectPaintProperties& paint_properties,
    const KeyframeEffectModelBase& model) {
  if (model.PreservesTransformAxisAlignment()) {
    return false;
  }
  auto is_stale = [&](const CSSProperty& property,
                      const TransformPaintPropertyNode* node) {
    return node &&
           (!node->HasActiveTransformAnimation() ||
            node->TransformAnimationIsAxisAligned()) &&
           model.Affects(PropertyHandle(property));
  };
  return is_stale(GetCSSPropertyTransform(), paint_properties.Transform()) ||
         is_stale(GetCSSPropertyRotate(), paint_properties.Rotate()) ||
         is_stale(GetCSSPropertyScale(), paint_properties.Scale()) ||
         is_stale(GetCSSPropertyTranslate(), paint_properties.Translate());
}

}  // namespace

CompositorAnimations::FailureReasons
CompositorAnimations::CheckCanStartElementOnCompositor(
    const Element& target_element,
    const EffectModel& model,
    AnimationCompositingDecisionState& state) {
  // TODO(crbug.com/1287221): Add a more specific reason.
  if (target_element.GetDocument().ShouldForceReduceMotion())
    state.disposition |= kAcceleratedAnimationsDisabled;

  // Both of these checks are required. It is legal to enable the compositor
  // thread but disable threaded animations, and there are situations where
  // threaded animations are enabled globally but this particular LocalFrame
  // does not have a compositor (e.g. for overlays).
  const Page* page = target_element.GetDocument().GetPage();
  if ((page && !page->DoesComposite()) ||
      !Platform::Current()->IsThreadedAnimationEnabled()) {
    state.disposition |= kAcceleratedAnimationsDisabled;
  }

  if (const auto* svg_element = DynamicTo<SVGElement>(target_element))
    state.disposition |= CheckCanStartSVGElementOnCompositor(*svg_element);

  if (const auto* layout_object = target_element.GetLayoutObject()) {
    // We query paint property tree state below to determine whether the
    // animation is compositable. TODO(crbug.com/676456): There is a known
    // lifecycle violation where an animation can be cancelled during style
    // update. See CompositorAnimations::CancelAnimationOnCompositor().
    // When this is fixed we would like to enable the DCHECK below.
    // DCHECK_GE(GetDocument().Lifecycle().GetState(),
    //           DocumentLifecycle::kPrePaintClean);
    bool has_direct_compositing_reasons = false;
    const KeyframeEffectModelBase& keyframe_model =
        To<KeyframeEffectModelBase>(model);
    if (layout_object->IsFragmented()) {
      // Composited animation on multiple fragments is not supported.
      state.disposition |= kTargetHasInvalidCompositingState;
    } else if (const auto* paint_properties =
                   layout_object->FirstFragment().PaintProperties()) {
      const auto* transform = paint_properties->Transform();
      const auto* scale = paint_properties->Scale();
      const auto* rotate = paint_properties->Rotate();
      const auto* translate = paint_properties->Translate();
      const auto* effect = paint_properties->Effect();
      const auto* filter = paint_properties->Filter();
      has_direct_compositing_reasons =
          (transform && transform->HasDirectCompositingReasons()) ||
          (scale && scale->HasDirectCompositingReasons()) ||
          (rotate && rotate->HasDirectCompositingReasons()) ||
          (translate && translate->HasDirectCompositingReasons()) ||
          (effect && effect->HasDirectCompositingReasons()) ||
          (filter && filter->HasDirectCompositingReasons());
      if (RuntimeEnabledFeatures::
              TrackTransformAnimationAxisAlignmentInStyleEnabled() &&
          HasStaleAxisAlignedTransformNode(*paint_properties, keyframe_model)) {
        state.disposition |= kTargetHasInvalidCompositingState;
      }
    }
    if (!has_direct_compositing_reasons &&
        keyframe_model.RequiresPropertyNode()) {
      state.disposition |= kTargetHasInvalidCompositingState;
    }
  } else {
    state.disposition |= kTargetHasInvalidCompositingState;
  }

  return state.disposition;
}

// TODO(crbug.com/809685): consider refactor this function.
CompositorAnimations::FailureReasons
CompositorAnimations::CheckCanStartAnimationOnCompositor(
    const Timing& timing,
    const Timing::NormalizedTiming& normalized_timing,
    const Element& target_element,
    const Animation* animation_to_add,
    AnimationCompositingDecisionState& state,
    const EffectModel& effect,
    const PaintArtifactCompositor* paint_artifact_compositor,
    double animation_playback_rate) {
  CheckCanStartEffectOnCompositor(
      timing, normalized_timing, target_element, animation_to_add, state,
      effect, paint_artifact_compositor, animation_playback_rate);
  CheckCanStartElementOnCompositor(target_element, effect, state);
  return state.disposition;
}

void CompositorAnimations::CancelIncompatibleAnimationsOnCompositor(
    const Element& target_element,
    const Animation& animation_to_add,
    const EffectModel& effect_to_add) {
  if (!target_element.HasAnimations())
    return;

  std::array<bool, kCompositableProperties.size()> affects_property;
  for (size_t i = 0; i < kCompositableProperties.size(); i++) {
    PropertyHandle property(CSSProperty::Get(kCompositableProperties[i]));
    affects_property[i] = effect_to_add.Affects(property);
  }

  ElementAnimations* element_animations = target_element.GetElementAnimations();
  DCHECK(element_animations);

  for (const auto& entry : element_animations->Animations()) {
    Animation* attached_animation = entry.key;
    const auto* effect =
        DynamicTo<KeyframeEffect>(attached_animation->effect());
    if (!effect || effect->EffectTarget() != target_element)
      continue;

    if (!ConsiderAnimationAsIncompatible(*attached_animation, animation_to_add,
                                         effect_to_add)) {
      continue;
    }

    for (size_t i = 0; i < kCompositableProperties.size(); i++) {
      if (!affects_property[i])
        continue;

      PropertyHandle property(CSSProperty::Get(kCompositableProperties[i]));
      if (effect->Affects(property)) {
        attached_animation->CancelAnimationOnCompositor();
        break;
      }
    }
  }
}

void CompositorAnimations::StartAnimationOnCompositor(
    const Element& element,
    int group,
    std::optional<base::TimeDelta> start_time,
    std::optional<base::TimeDelta> hold_time,
    const Timing& timing,
    const Timing::NormalizedTiming& normalized_timing,
    const Animation* animation,
    CompositorAnimation& compositor_animation,
    const EffectModel& effect,
    Vector<int>& started_keyframe_model_ids,
    double animation_playback_rate,
    bool is_monotonic_timeline,
    bool is_boundary_aligned) {
  DCHECK(started_keyframe_model_ids.empty());
  const auto& keyframe_effect = To<KeyframeEffectModelBase>(effect);

  Vector<std::unique_ptr<cc::KeyframeModel>> keyframe_models;
  GetAnimationOnCompositor(element, timing, normalized_timing, group,
                           start_time, hold_time, keyframe_effect,
                           keyframe_models, animation_playback_rate,
                           is_monotonic_timeline, is_boundary_aligned);
  DCHECK(!keyframe_models.empty());
  DCHECK(compositor_animation.CcAnimation()
             ->keyframe_effect()
             ->keyframe_models()
             .empty());
  for (auto& keyframe_model : keyframe_models) {
    int id = keyframe_model->id();
    compositor_animation.AddKeyframeModel(std::move(keyframe_model));
    started_keyframe_model_ids.push_back(id);
  }
  DCHECK(!started_keyframe_model_ids.empty());
}

void CompositorAnimations::PauseAnimationForTestingOnCompositor(
    const Element& element,
    const Animation& animation,
    int id,
    base::TimeDelta hold_time,
    const EffectModel& model) {
#if DCHECK_IS_ON()
  AnimationCompositingDecisionState state;
  state.disposition = kNoFailure;
  DCHECK_EQ(CheckCanStartElementOnCompositor(element, model, state),
            kNoFailure);
#endif  // DCHECK_IS_ON()
  CompositorAnimation* compositor_animation =
      animation.GetCompositorAnimation();
  DCHECK(compositor_animation);
  compositor_animation->PauseKeyframeModelForTesting(id, hold_time);
}

void CompositorAnimations::AttachCompositedLayers(
    Element& element,
    CompositorAnimation* compositor_animation) {
  if (!compositor_animation)
    return;

  // We create an animation namespace element id when an element has created all
  // property tree nodes which may be required by the keyframe effects. The
  // animation affects multiple element ids, and one is pushed each
  // KeyframeModel. See |GetAnimationOnCompositor|. We use the kPrimaryEffect
  // node to know if nodes have been created for animations.
  compositor_animation->AttachElement(CompositorElementIdFromUniqueObjectId(
      element.GetLayoutObject()->UniqueId(),
      CompositorElementIdNamespace::kPrimaryEffect));
}

// static
bool CompositorAnimations::IsSupportedTimeValue(double time_in_seconds) {
  // Bound to the 52-bit mantissa of a double in microseconds (2^52 us ~=
  // 4.50e9 s ~= 142.8 years). Integers exceeding 52 bits are quantized when
  // converted to double; staying within this bound guarantees that converting
  // between AnimationTimeDelta (double seconds) and base::TimeDelta
  // (int64_t microseconds) and back preserves strict equality.
  constexpr double kMaxCompositorTimeSeconds =
      static_cast<double>(int64_t{1}
                          << (std::numeric_limits<double>::digits - 1)) /
      base::Time::kMicrosecondsPerSecond;
  return std::isfinite(time_in_seconds) &&
         std::abs(time_in_seconds) < kMaxCompositorTimeSeconds;
}

bool CompositorAnimations::ConvertTimingForCompositor(
    const Timing& timing,
    const Timing::NormalizedTiming& normalized_timing,
    std::optional<base::TimeDelta> hold_time,
    CompositorTiming& out,
    double animation_playback_rate,
    bool is_monotonic_timeline,
    bool is_boundary_aligned) {
  timing.AssertValid();

  if (!std::isfinite(animation_playback_rate) ||
      TimingCalculations::IsWithinAnimationTimeEpsilon(
          0, animation_playback_rate)) {
    return false;
  }

  // FIXME: Compositor does not know anything about endDelay.
  if (!normalized_timing.end_delay.is_zero()) {
    return false;
  }

  if (!timing.iteration_count ||
      normalized_timing.iteration_duration.is_zero() ||
      normalized_timing.iteration_duration.is_max()) {
    return false;
  }

  const double adjusted_iteration_count =
      std::isfinite(timing.iteration_count)
          ? timing.iteration_count
          : std::numeric_limits<double>::infinity();
  const double abs_playback_rate = std::abs(animation_playback_rate);
  if (!std::isfinite(adjusted_iteration_count) &&
      (animation_playback_rate < 0 ||
       !IsSupportedTimeValue(abs_playback_rate))) {
    return false;
  }

  // gfx::KeyframeModel::TrimTimeToCurrentIteration() stores the current
  // iteration index in a 32-bit signed int.
  const double iteration_start = timing.iteration_start;
  constexpr double kMaxIterationIndex = std::numeric_limits<int>::max();
  if (iteration_start > kMaxIterationIndex ||
      (std::isfinite(adjusted_iteration_count) &&
       iteration_start + adjusted_iteration_count > kMaxIterationIndex)) {
    return false;
  }

  // Compute the full time range [min_time_s, max_time_s] the composited
  // animation can produce, accounting for start_delay, duration,
  // iteration_start, and hold_time. Dividing by |playback_rate| < 1 stretches
  // the range in timeline time; a larger playback rate squeezes it.
  // TODO(crbug.com/401244300): Consider treating animations with an effectively
  // infinite iteration duration as static, since they don't require ticking on
  // the compositor or main.
  const double start_delay_s = normalized_timing.start_delay.InSecondsF();
  const double iteration_duration_s =
      normalized_timing.iteration_duration.InSecondsF();
  const double duration_s =
      std::isfinite(adjusted_iteration_count)
          ? iteration_duration_s * std::max(1.0, adjusted_iteration_count)
          : iteration_duration_s;
  const double start_offset_s = iteration_duration_s * iteration_start;

  double min_time_s = std::min(0.0, start_delay_s);
  double max_time_s = std::max(0.0, start_delay_s) + duration_s;
  // In cc, `hold_time` is the animation's current time at which the compositor
  // holds until the animation starts (computed from main-thread currentTime
  // during eligibility checks), and may lie outside the effect's active range.
  if (hold_time) {
    const double hold_time_s = hold_time->InSecondsF();
    min_time_s = std::min(min_time_s, hold_time_s);
    max_time_s = std::max(max_time_s, hold_time_s);
  }
  max_time_s += start_offset_s;

  if (abs_playback_rate < 1) {
    min_time_s /= abs_playback_rate;
    max_time_s /= abs_playback_rate;
  }
  if (!IsSupportedTimeValue(min_time_s) || !IsSupportedTimeValue(max_time_s) ||
      !IsSupportedTimeValue(max_time_s - min_time_s)) {
    return false;
  }

  out.start_delay = base::Seconds(start_delay_s);
  out.hold_time = hold_time;
  out.adjusted_iteration_count = adjusted_iteration_count;
  out.scaled_duration = normalized_timing.iteration_duration;
  out.direction = timing.direction;
  out.playback_rate = animation_playback_rate;
  out.fill_mode = timing.fill_mode == Timing::FillMode::AUTO
                      ? Timing::FillMode::NONE
                      : timing.fill_mode;
  out.auto_fills_on_finish = is_monotonic_timeline || is_boundary_aligned;
  out.iteration_start = iteration_start;

  DCHECK_GT(out.scaled_duration, AnimationTimeDelta());
  DCHECK(out.adjusted_iteration_count > 0 ||
         out.adjusted_iteration_count ==
             std::numeric_limits<double>::infinity());
  DCHECK(std::isfinite(out.playback_rate) && out.playback_rate);
  DCHECK_GE(out.iteration_start, 0);

  return true;
}

namespace {

void AddKeyframeToCurve(cc::KeyframedFilterAnimationCurve& curve,
                        Keyframe::PropertySpecificKeyframe* keyframe,
                        const CompositorKeyframeValue* value,
                        const TimingFunction& keyframe_timing_function,
                        bool is_backdrop_filter) {
  // Composited animations are not supported for html-in-canvas, and
  // drawElementImage() uses main-thread paint records rather than compositor
  // animation curves, so `is_in_canvas_subtree` can be false here.
  FilterEffectBuilder builder(gfx::RectF(), std::nullopt, 1, Color::kBlack,
                              mojom::blink::ColorScheme::kLight,
                              /*is_in_canvas_subtree=*/false);
  CompositorFilterOperations operations = builder.BuildFilterOperations(
      To<CompositorKeyframeFilterOperations>(value)->Operations(),
      is_backdrop_filter);
  DCHECK(!operations.HasReferenceFilter());
  std::unique_ptr<cc::FilterKeyframe> filter_keyframe =
      cc::FilterKeyframe::Create(base::Seconds(keyframe->Offset()),
                                 operations.ReleaseCcFilterOperations(),
                                 keyframe_timing_function.CloneToCC());
  curve.AddKeyframe(std::move(filter_keyframe));
}

void AddKeyframeToCurve(gfx::KeyframedFloatAnimationCurve& curve,
                        Keyframe::PropertySpecificKeyframe* keyframe,
                        const CompositorKeyframeValue* value,
                        const TimingFunction& keyframe_timing_function) {
  std::unique_ptr<gfx::FloatKeyframe> float_keyframe =
      gfx::FloatKeyframe::Create(
          base::Seconds(keyframe->Offset()),
          To<CompositorKeyframeDouble>(value)->ToDouble(),
          keyframe_timing_function.CloneToCC());
  curve.AddKeyframe(std::move(float_keyframe));
}

void AddKeyframeToCurve(gfx::KeyframedColorAnimationCurve& curve,
                        Keyframe::PropertySpecificKeyframe* keyframe,
                        const CompositorKeyframeValue* value,
                        const TimingFunction& keyframe_timing_function) {
  std::unique_ptr<gfx::ColorKeyframe> color_keyframe =
      gfx::ColorKeyframe::Create(base::Seconds(keyframe->Offset()),
                                 To<CompositorKeyframeColor>(value)->ToColor(),
                                 keyframe_timing_function.CloneToCC());
  curve.AddKeyframe(std::move(color_keyframe));
}

void AddKeyframeToCurve(gfx::KeyframedTransformAnimationCurve& curve,
                        Keyframe::PropertySpecificKeyframe* keyframe,
                        const CompositorKeyframeValue* value,
                        const TimingFunction& keyframe_timing_function,
                        const gfx::SizeF& box_size,
                        float zoom_factor) {
  const TransformOperations& operations =
      To<CompositorKeyframeTransform>(value)->GetTransformOperations();
  gfx::TransformOperations ops;
  if (zoom_factor != 1.0f) {
    ToGfxTransformOperations(operations.Zoom(zoom_factor), &ops, box_size);
  } else {
    ToGfxTransformOperations(operations, &ops, box_size);
  }

  std::unique_ptr<gfx::TransformKeyframe> transform_keyframe =
      gfx::TransformKeyframe::Create(base::Seconds(keyframe->Offset()), ops,
                                     keyframe_timing_function.CloneToCC());
  curve.AddKeyframe(std::move(transform_keyframe));
}

template <typename PlatformAnimationCurveType, typename... Args>
void AddKeyframesToCurve(PlatformAnimationCurveType& curve,
                         const PropertySpecificKeyframeVector& keyframes,
                         Args... parameters) {
  Keyframe::PropertySpecificKeyframe* last_keyframe = keyframes.back();
  for (const auto& keyframe : keyframes) {
    const TimingFunction* keyframe_timing_function = nullptr;
    // Ignore timing function of last frame.
    if (keyframe == last_keyframe)
      keyframe_timing_function = LinearTimingFunction::Shared();
    else
      keyframe_timing_function = &keyframe->Easing();

    const CompositorKeyframeValue* value =
        keyframe->GetCompositorKeyframeValue();
    AddKeyframeToCurve(curve, keyframe, value, *keyframe_timing_function,
                       parameters...);
  }
}

void AddKeyframesForPaintWorkletAnimation(
    gfx::KeyframedFloatAnimationCurve& curve) {
  curve.AddKeyframe(gfx::FloatKeyframe::Create(
      base::Seconds(0.0), 0.0, gfx::LinearTimingFunction::Create()));
  curve.AddKeyframe(gfx::FloatKeyframe::Create(
      base::Seconds(1.0), 1.0, gfx::LinearTimingFunction::Create()));
}

}  // namespace

bool CompositorAnimations::CompositedPropertyRequiresSnapshot(
    const PropertyHandle& property) {
  switch (property.GetCSSProperty().PropertyID()) {
    case CSSPropertyID::kClipPath:
    case CSSPropertyID::kBackgroundColor:
      return false;
    default:
      return true;
  }
}

void CompositorAnimations::GetAnimationOnCompositor(
    const Element& target_element,
    const Timing& timing,
    const Timing::NormalizedTiming& normalized_timing,
    int group,
    std::optional<base::TimeDelta> start_time,
    std::optional<base::TimeDelta> hold_time,
    const KeyframeEffectModelBase& effect,
    Vector<std::unique_ptr<cc::KeyframeModel>>& keyframe_models,
    double animation_playback_rate,
    bool is_monotonic_timeline,
    bool is_boundary_aligned) {
  DCHECK(keyframe_models.empty());
  CompositorTiming compositor_timing;
  bool timing_valid = ConvertTimingForCompositor(
      timing, normalized_timing, hold_time, compositor_timing,
      animation_playback_rate, is_monotonic_timeline, is_boundary_aligned);
  CHECK(timing_valid);

  auto properties = effect.DynamicProperties();
  DCHECK(!properties.empty());
  for (const auto& property : properties) {
    // If the animation duration is infinite, it doesn't make sense to scale
    // the keyframe offset, so use a scale of 1.0. This is connected to
    // the known issue of how the Web Animations spec handles infinite
    // durations. See https://github.com/w3c/web-animations/issues/142
    double scale = compositor_timing.scaled_duration.InSecondsF();
    if (!std::isfinite(scale))
      scale = 1.0;
    const PropertySpecificKeyframeVector& values =
        *effect.GetPropertySpecificKeyframes(property);

    std::unique_ptr<gfx::AnimationCurve> curve;
    DCHECK(timing.timing_function);
    std::optional<cc::KeyframeModel::TargetPropertyId> target_property_id =
        std::nullopt;
    CSSPropertyID css_property_id = property.GetCSSProperty().PropertyID();
    switch (css_property_id) {
      case CSSPropertyID::kOpacity: {
        auto float_curve = gfx::KeyframedFloatAnimationCurve::Create();
        AddKeyframesToCurve(*float_curve, values);
        float_curve->SetTimingFunction(timing.timing_function->CloneToCC());
        float_curve->set_scaled_duration(scale);
        curve = std::move(float_curve);
        target_property_id =
            cc::KeyframeModel::TargetPropertyId(cc::TargetProperty::OPACITY);
        break;
      }
      case CSSPropertyID::kFilter:
      case CSSPropertyID::kBackdropFilter: {
        auto filter_curve = cc::KeyframedFilterAnimationCurve::Create();
        AddKeyframesToCurve(*filter_curve, values,
                            css_property_id == CSSPropertyID::kBackdropFilter);
        filter_curve->SetTimingFunction(timing.timing_function->CloneToCC());
        filter_curve->set_scaled_duration(scale);
        curve = std::move(filter_curve);
        target_property_id = cc::KeyframeModel::TargetPropertyId(
            css_property_id == CSSPropertyID::kFilter
                ? cc::TargetProperty::FILTER
                : cc::TargetProperty::BACKDROP_FILTER);
        break;
      }
      case CSSPropertyID::kRotate:
      case CSSPropertyID::kScale:
      case CSSPropertyID::kTranslate:
      case CSSPropertyID::kTransform: {
        const LayoutObject& layout_object = *target_element.GetLayoutObject();
        gfx::SizeF box_size(
            ComputedStyleUtils::ReferenceBoxForTransform(layout_object).size());
        // CSS transforms operate in zoomed pixels, while SVG child transform
        // nodes operate in unzoomed SVG user units because zoom is applied at
        // the SVG root (see transform_helper::ComputeTransform3D()).
        float zoom_factor = 1.0f;
        if (RuntimeEnabledFeatures::
                CompositeZoomedSVGTransformAnimationsEnabled() &&
            layout_object.IsSVGChild()) {
          const float effective_zoom = layout_object.Style().EffectiveZoom();
          if (effective_zoom != 1.0f) {
            zoom_factor = 1.0f / effective_zoom;
            box_size.Scale(zoom_factor);
          }
        }
        auto transform_curve = gfx::KeyframedTransformAnimationCurve::Create();
        AddKeyframesToCurve(*transform_curve, values, box_size, zoom_factor);
        transform_curve->SetTimingFunction(timing.timing_function->CloneToCC());
        transform_curve->set_scaled_duration(scale);
        curve = std::move(transform_curve);
        switch (css_property_id) {
          case CSSPropertyID::kRotate:
            target_property_id =
                cc::KeyframeModel::TargetPropertyId(cc::TargetProperty::ROTATE);
            break;
          case CSSPropertyID::kScale:
            target_property_id =
                cc::KeyframeModel::TargetPropertyId(cc::TargetProperty::SCALE);
            break;
          case CSSPropertyID::kTranslate:
            target_property_id = cc::KeyframeModel::TargetPropertyId(
                cc::TargetProperty::TRANSLATE);
            break;
          case CSSPropertyID::kTransform:
            target_property_id = cc::KeyframeModel::TargetPropertyId(
                cc::TargetProperty::TRANSFORM);
            break;
          default:
            NOTREACHED() << "only possible cases for nested switch";
        }
        break;
      }
      case CSSPropertyID::kBackgroundColor:
      case CSSPropertyID::kClipPath: {
        CompositorPaintWorkletInput::NativePropertyType native_property_type =
            property.GetCSSProperty().PropertyID() ==
                    CSSPropertyID::kBackgroundColor
                ? CompositorPaintWorkletInput::NativePropertyType::
                      kBackgroundColor
                : CompositorPaintWorkletInput::NativePropertyType::kClipPath;
        auto float_curve = gfx::KeyframedFloatAnimationCurve::Create();

        AddKeyframesForPaintWorkletAnimation(*float_curve);

        float_curve->SetTimingFunction(timing.timing_function->CloneToCC());
        float_curve->set_scaled_duration(scale);
        curve = std::move(float_curve);
        target_property_id = cc::KeyframeModel::TargetPropertyId(
            cc::TargetProperty::NATIVE_PROPERTY, native_property_type);
        break;
      }
      case CSSPropertyID::kVariable: {
        // Create curve based on the keyframe value type
        if (values.front()->GetCompositorKeyframeValue()->IsColor()) {
          auto color_curve = gfx::KeyframedColorAnimationCurve::Create();
          AddKeyframesToCurve(*color_curve, values);
          color_curve->SetTimingFunction(timing.timing_function->CloneToCC());
          color_curve->set_scaled_duration(scale);
          curve = std::move(color_curve);
        } else {
          auto float_curve = gfx::KeyframedFloatAnimationCurve::Create();
          AddKeyframesToCurve(*float_curve, values);
          float_curve->SetTimingFunction(timing.timing_function->CloneToCC());
          float_curve->set_scaled_duration(scale);
          curve = std::move(float_curve);
        }
        target_property_id = cc::KeyframeModel::TargetPropertyId(
            cc::TargetProperty::CSS_CUSTOM_PROPERTY,
            property.CustomPropertyName().Utf8());
        break;
      }
      default:
        NOTREACHED();
    }
    DCHECK(curve.get());
    DCHECK(target_property_id.has_value());
    int keyframe_model_id = cc::AnimationIdProvider::NextKeyframeModelId();
    if (!group)
      group = cc::AnimationIdProvider::NextGroupId();
    std::unique_ptr<cc::KeyframeModel> keyframe_model =
        cc::KeyframeModel::Create(std::move(curve), keyframe_model_id, group,
                                  std::move(target_property_id.value()));

    if (start_time) {
      CHECK(IsSupportedTimeValue(start_time->InSecondsF()));
      keyframe_model->set_start_time(base::TimeTicks() + start_time.value());
    }

    // By default, it is a kInvalidElementId.
    CompositorElementId id;
    if (!IsNoOpVariableAnimation(property, target_element.GetLayoutObject())) {
      id = CompositorElementIdFromUniqueObjectId(
              target_element.GetLayoutObject()->UniqueId(),
              CompositorElementNamespaceForProperty(
                  property.GetCSSProperty().PropertyID()));
    }
    keyframe_model->set_element_id(id);
    keyframe_model->set_iterations(compositor_timing.adjusted_iteration_count);
    keyframe_model->set_iteration_start(compositor_timing.iteration_start);
    keyframe_model->set_hold_time(compositor_timing.hold_time);
    keyframe_model->set_start_delay(compositor_timing.start_delay);
    keyframe_model->set_direction(compositor_timing.direction);
    keyframe_model->set_playback_rate(compositor_timing.playback_rate);
    keyframe_model->set_fill_mode(compositor_timing.fill_mode);
    keyframe_model->set_auto_fills_on_finish(
        compositor_timing.auto_fills_on_finish);
    keyframe_models.push_back(std::move(keyframe_model));
  }
  DCHECK(!keyframe_models.empty());
}

bool CompositorAnimations::CanStartScrollTimelineOnCompositor(Node* target) {
  if (!target) {
    return false;
  }

  DocumentLifecycle::LifecycleState lifecycle_state =
      target->GetDocument().Lifecycle().GetState();

  DCHECK_GE(lifecycle_state, DocumentLifecycle::kLayoutClean);

  auto* layout_box = target->GetLayoutBox();
  if (!layout_box) {
    return false;
  }

  // Use cached paint properties when available.
  if (lifecycle_state >= DocumentLifecycle::kPrePaintClean) {
    if (auto* properties = layout_box->FirstFragment().PaintProperties()) {
      return properties->Scroll() && properties->Scroll()->UserScrollable();
    }
    return false;
  }

  // Slow-path used when called during PrePaint as we cannot guarantee we have
  // up to date paint properties. This case is hit when determining if a
  // clip-path animation is compositable. Maintaining a separate slow-path as
  // UserInputScrollable is non-trivial.
  PaintLayerScrollableArea* scrollable_area = layout_box->GetScrollableArea();
  if (!scrollable_area) {
    return false;
  }

  if (scrollable_area->UserInputScrollable(kVerticalScrollbar) ||
      scrollable_area->UserInputScrollable(kHorizontalScrollbar)) {
    return true;
  }

  return false;
}

CompositorAnimations::FailureReasons
CompositorAnimations::CheckCanStartSVGElementOnCompositor(
    const SVGElement& svg_element) {
  FailureReasons reasons = kNoFailure;
  if (svg_element.HasSMILAnimations()) {
    reasons |= kTargetHasIncompatibleAnimations;
  }
  if (const auto* layout_object = svg_element.GetLayoutObject()) {
    if (IsPartOfSVGResource(*layout_object)) {
      // If the element is either a resource container or a descendant of one,
      // we don't paint it directly, and thus animation can not be composited.
      reasons |= kTargetHasInvalidCompositingState;
    }
  }
  return reasons;
}

CompositorAnimations::FailureReasons
CompositorAnimations::CheckCanStartTransformAnimationOnCompositorForSVG(
    const SVGElement& svg_element) {
  FailureReasons reasons = kNoFailure;
  if (const auto* layout_object = svg_element.GetLayoutObject()) {
    if (layout_object->Style().EffectiveZoom() != 1 &&
        (!RuntimeEnabledFeatures::
             CompositeZoomedSVGTransformAnimationsEnabled() ||
         layout_object->IsSVGForeignObject())) {
      // TODO(crbug.com/40151604): If a foreignObject's effective zoom is not 1,
      // its transform node contains an additional scale which would be removed
      // by composited animation.
      reasons |= kTransformRelatedPropertyCannotBeAcceleratedOnTarget;
    } else if (layout_object->IsSVGTransformableContainer() &&
               To<LayoutSVGTransformableContainer>(layout_object)
                   ->HasAdditionalTransform()) {
      // TODO(crbug.com/40151604): Composited animation would replace the
      // element's CSS transform and drop any extra transform post-multiplied
      // into LocalToSVGParentTransform() (e.g. the additional translation
      // from a <use> element's x/y attributes, or the viewBox/x/y transform
      // on an <svg>/<symbol> viewport container).
      reasons |= kTransformRelatedPropertyCannotBeAcceleratedOnTarget;
    } else if (layout_object->TransformAffectsVectorEffect()) {
      // If the subtree has vector effect, transform affects paint thus
      // animation can not be composited.
      reasons |= kTransformRelatedPropertyCannotBeAcceleratedOnTarget;
    }
  }
  return reasons;
}

bool CompositorAnimations::CanStartTransformAnimationOnCompositorForSVG(
    const SVGElement& svg_element) {
  return CheckCanStartSVGElementOnCompositor(svg_element) == kNoFailure &&
         CheckCanStartTransformAnimationOnCompositorForSVG(svg_element) ==
             kNoFailure;
}

}  // namespace blink
