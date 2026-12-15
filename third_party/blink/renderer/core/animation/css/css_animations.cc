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

#include "third_party/blink/renderer/core/animation/css/css_animations.h"

#include <algorithm>
#include <bitset>
#include <ranges>
#include <tuple>

#include "base/memory/values_equivalent.h"
#include "base/no_destructor.h"
#include "third_party/blink/public/platform/platform.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_computed_effect_timing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_timeline_range_offset.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_cssnumericvalue_double.h"
#include "third_party/blink/renderer/core/animation/animation.h"
#include "third_party/blink/renderer/core/animation/animation_utils.h"
#include "third_party/blink/renderer/core/animation/compositor_animations.h"
#include "third_party/blink/renderer/core/animation/css/compositor_keyframe_value_factory.h"
#include "third_party/blink/renderer/core/animation/css/css_animation.h"
#include "third_party/blink/renderer/core/animation/css/css_keyframe_effect_model.h"
#include "third_party/blink/renderer/core/animation/css/css_timeline_map.h"
#include "third_party/blink/renderer/core/animation/css/css_transition.h"
#include "third_party/blink/renderer/core/animation/css_default_interpolation_type.h"
#include "third_party/blink/renderer/core/animation/css_interpolation_environment.h"
#include "third_party/blink/renderer/core/animation/deferred_timeline.h"
#include "third_party/blink/renderer/core/animation/document_animations.h"
#include "third_party/blink/renderer/core/animation/document_timeline.h"
#include "third_party/blink/renderer/core/animation/element_animations.h"
#include "third_party/blink/renderer/core/animation/inert_effect.h"
#include "third_party/blink/renderer/core/animation/interpolable_length.h"
#include "third_party/blink/renderer/core/animation/interpolable_transform_list.h"
#include "third_party/blink/renderer/core/animation/interpolation.h"
#include "third_party/blink/renderer/core/animation/interpolation_type.h"
#include "third_party/blink/renderer/core/animation/interpolation_types_map.h"
#include "third_party/blink/renderer/core/animation/keyframe_effect.h"
#include "third_party/blink/renderer/core/animation/keyframe_effect_model.h"
#include "third_party/blink/renderer/core/animation/timeline_trigger.h"
#include "third_party/blink/renderer/core/animation/timing.h"
#include "third_party/blink/renderer/core/animation/timing_calculations.h"
#include "third_party/blink/renderer/core/animation/transition_interpolation.h"
#include "third_party/blink/renderer/core/animation/worklet_animation_base.h"
#include "third_party/blink/renderer/core/css/css_keyframe_rule.h"
#include "third_party/blink/renderer/core/css/css_keyframes_rule.h"
#include "third_party/blink/renderer/core/css/css_primitive_value.h"
#include "third_party/blink/renderer/core/css/css_property_equality.h"
#include "third_party/blink/renderer/core/css/css_unparsed_declaration_value.h"
#include "third_party/blink/renderer/core/css/css_value_list.h"
#include "third_party/blink/renderer/core/css/media_values.h"
#include "third_party/blink/renderer/core/css/parser/css_variable_parser.h"
#include "third_party/blink/renderer/core/css/post_style_update_scope.h"
#include "third_party/blink/renderer/core/css/properties/computed_style_utils.h"
#include "third_party/blink/renderer/core/css/properties/css_property.h"
#include "third_party/blink/renderer/core/css/properties/css_property_ref.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/css/property_bitsets.h"
#include "third_party/blink/renderer/core/css/property_registry.h"
#include "third_party/blink/renderer/core/css/resolver/css_to_style_map.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/events/event_path.h"
#include "third_party/blink/renderer/core/dom/layout_tree_builder_traversal.h"
#include "third_party/blink/renderer/core/dom/named_animation_trigger_map.h"
#include "third_party/blink/renderer/core/dom/pseudo_element.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/events/animation_event.h"
#include "third_party/blink/renderer/core/events/transition_event.h"
#include "third_party/blink/renderer/core/frame/web_feature.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/layout/layout_object_inlines.h"
#include "third_party/blink/renderer/core/layout/physical_box_fragment.h"
#include "third_party/blink/renderer/core/paint/paint_layer.h"
#include "third_party/blink/renderer/core/probe/core_probes.h"
#include "third_party/blink/renderer/core/style/scoped_css_name.h"
#include "third_party/blink/renderer/core/style/style_base_data.h"
#include "third_party/blink/renderer/core/style/style_timeline_scope.h"
#include "third_party/blink/renderer/core/style/style_trigger_attachment.h"
#include "third_party/blink/renderer/core/style_property_shorthand.h"
#include "third_party/blink/renderer/platform/animation/timing_function.h"
#include "third_party/blink/renderer/platform/heap/collection_support/stable_sort.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/instrumentation/histogram.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/wtf/hash_set.h"

namespace blink {

using PropertySet = HashSet<CSSPropertyName>;

namespace {

class CSSAnimationProxy : public AnimationProxy {
 public:
  CSSAnimationProxy(AnimationTimeline* timeline,
                    bool has_trigger_attachments,
                    CSSAnimation* animation,
                    bool is_paused,
                    const std::optional<TimelineOffset>& range_start,
                    const std::optional<TimelineOffset>& range_end,
                    const Timing& timing);

  // AnimationProxy interface.
  bool AtScrollTimelineBoundary() const override {
    return at_scroll_timeline_boundary_;
  }
  std::optional<AnimationTimeDelta> TimelineDuration() const override {
    return timeline_duration_;
  }
  AnimationTimeDelta IntrinsicIterationDuration() const override {
    return intrinsic_iteration_duration_;
  }
  double PlaybackRate() const override { return playback_rate_; }
  bool Paused() const override { return is_paused_; }
  std::optional<AnimationTimeDelta> InheritedTime() const override {
    return inherited_time_;
  }

 private:
  static bool IdleTriggerAllowsVisualEffect(bool has_trigger_attachments,
                                            const Timing& timing);
  std::optional<AnimationTimeDelta> CalculateInheritedTime(
      AnimationTimeline* timeline,
      bool has_trigger_attachments,
      CSSAnimation* animation,
      const std::optional<TimelineOffset>& range_start,
      const std::optional<TimelineOffset>& range_end,
      const Timing& timing);

  double playback_rate_ = 1;
  std::optional<AnimationTimeDelta> inherited_time_;
  AnimationTimeDelta intrinsic_iteration_duration_;
  std::optional<AnimationTimeDelta> timeline_duration_;
  bool is_paused_;
  bool at_scroll_timeline_boundary_ = false;
};

CSSAnimationProxy::CSSAnimationProxy(
    AnimationTimeline* timeline,
    bool has_trigger_attachments,
    CSSAnimation* animation,
    bool is_paused,
    const std::optional<TimelineOffset>& range_start,
    const std::optional<TimelineOffset>& range_end,
    const Timing& timing)
    : is_paused_(is_paused) {
  std::optional<TimelineOffset> adjusted_range_start;
  std::optional<TimelineOffset> adjusted_range_end;
  if (animation) {
    playback_rate_ = animation->playbackRate();
    adjusted_range_start = animation->GetIgnoreCSSRangeStart()
                               ? animation->GetRangeStartInternal()
                               : range_start;
    adjusted_range_end = animation->GetIgnoreCSSRangeEnd()
                             ? animation->GetRangeEndInternal()
                             : range_end;
  } else {
    adjusted_range_start = range_start;
    adjusted_range_end = range_end;
  }

  intrinsic_iteration_duration_ =
      timeline ? timeline->CalculateIntrinsicIterationDuration(
                     adjusted_range_start, adjusted_range_end, timing)
               : AnimationTimeDelta();
  inherited_time_ =
      CalculateInheritedTime(timeline, has_trigger_attachments, animation,
                             adjusted_range_start, adjusted_range_end, timing);

  timeline_duration_ = timeline ? timeline->GetDuration() : std::nullopt;
  if (timeline && timeline->IsProgressBased() && timeline->CurrentTime()) {
    AnimationTimeDelta timeline_time = timeline->CurrentTime().value();
    at_scroll_timeline_boundary_ =
        timeline_time.is_zero() ||
        TimingCalculations::IsWithinAnimationTimeTolerance(
            timeline_time, timeline_duration_.value());
  }
}

std::optional<AnimationTimeDelta> CSSAnimationProxy::CalculateInheritedTime(
    AnimationTimeline* timeline,
    bool has_trigger_attachments,
    CSSAnimation* animation,
    const std::optional<TimelineOffset>& range_start,
    const std::optional<TimelineOffset>& range_end,
    const Timing& timing) {
  std::optional<AnimationTimeDelta> inherited_time;
  // Even in cases where current time is "preserved" the internal value may
  // change if using a scroll-driven animation since preserving the progress and
  // not the actual underlying time.
  std::optional<double> previous_progress;
  AnimationTimeline* previous_timeline = nullptr;

  if (animation) {
    // A cancelled CSS animation does not become active again due to an
    // animation update.
    if (animation->CalculateAnimationPlayState() ==
        V8AnimationPlayState::Enum::kIdle) {
      return std::nullopt;
    }

    // In most cases, current time is preserved on an animation update.
    inherited_time = animation->UnlimitedCurrentTime();
    if (inherited_time) {
      previous_progress =
          animation->TimeAsAnimationProgress(inherited_time.value());
    }
    previous_timeline = animation->TimelineInternal();
  }

  if (has_trigger_attachments && !animation) {
    // This is only to make sure the InertEffect doesn't cause a glitch in the
    // rendering for a newly created triggered animation. The preceding if
    // statement takes care of an existing idle animation. Triggering should not
    // affect an existing non-idle animation.
    if (!IdleTriggerAllowsVisualEffect(has_trigger_attachments, timing)) {
      return std::nullopt;
    }
  }

  bool range_changed =
      !animation || ((range_start != animation->GetRangeStartInternal() ||
                      range_end != animation->GetRangeEndInternal()) &&
                     !animation->StartTimeInternal());
  if (timeline && timeline->IsProgressBased()) {
    if (is_paused_ && timeline != previous_timeline) {
      if (!previous_progress) {
        return std::nullopt;
      }
      // Preserve current animation progress.
      AnimationTimeDelta iteration_duration =
          timeline->CalculateIntrinsicIterationDuration(animation, timing);
      AnimationTimeDelta active_duration =
          iteration_duration * timing.iteration_count;
      // TODO(kevers): Revisit once % delays are supported.
      return previous_progress.value() * active_duration;
    }

    if ((timeline == previous_timeline) && !range_changed) {
      return inherited_time;
    }

    // Running animation with an update that potentially affects the
    // animation's start time. Need to compute a new value for
    // inherited_time_.
    double relative_offset;
    TimelineRange timeline_range = timeline->GetTimelineRange();
    if (playback_rate_ >= 0) {
      relative_offset =
          range_start ? timeline_range.ToFractionalOffset(range_start.value())
                      : 0;
    } else {
      relative_offset =
          range_end ? timeline_range.ToFractionalOffset(range_end.value()) : 1;
    }
    if (timeline->CurrentTime()) {
      // This might not be correct for an animation with a sticky start time.
      AnimationTimeDelta pending_start_time =
          timeline->GetDuration().value() * relative_offset;
      return (timeline->CurrentTime().value() - pending_start_time) *
             playback_rate_;
    }
    return std::nullopt;
  }

  if (previous_timeline && previous_timeline->IsProgressBased() &&
      previous_progress) {
    // Going from a progress-based timeline to a document or null timeline.
    // In this case, we preserve the animation progress to avoid a
    // discontinuity.
    AnimationTimeDelta end_time = std::max(
        timing.start_delay.AsTimeValue() +
            TimingCalculations::MultiplyZeroAlwaysGivesZero(
                timing.iteration_duration.value_or(AnimationTimeDelta()),
                timing.iteration_count) +
            timing.end_delay.AsTimeValue(),
        AnimationTimeDelta());

    return previous_progress.value() * end_time;
  }

  if (!timeline) {
    // If changing from a monotonic-timeline to a null-timeline, current time
    // may become null.
    // TODO(https://github.com/w3c/csswg-drafts/issues/6412): Update once the
    // issue is resolved.
    if (previous_timeline && previous_timeline->IsMonotonicallyIncreasing() &&
        !is_paused_ && animation->StartTimeInternal() &&
        animation->CalculateAnimationPlayState() ==
            V8AnimationPlayState::Enum::kRunning) {
      return std::nullopt;
    }
    // A new animation with a null timeline will be stuck in the play or pause
    // pending state.
    if (!inherited_time && !animation) {
      return AnimationTimeDelta();
    }
  }

  // A timeline attached to a monotonic timeline that does not currently have a
  // time will start in either the play or paused state.
  if (timeline && timeline->IsMonotonicallyIncreasing() && !inherited_time) {
    return AnimationTimeDelta();
  }

  return inherited_time;
}

// static
bool CSSAnimationProxy::IdleTriggerAllowsVisualEffect(
    bool has_trigger_attachments,
    const Timing& timing) {
  if (!has_trigger_attachments) {
    return true;
  }

  // If an animation will be acted on by a trigger, depending on its
  // fill-mode, we might need to disable its visual effect before its trigger
  // acts on it.
  switch (timing.fill_mode) {
    case Timing::FillMode::BOTH:
      return true;
    case Timing::FillMode::BACKWARDS:
      return timing.direction == Timing::PlaybackDirection::NORMAL ||
             timing.direction == Timing::PlaybackDirection::ALTERNATE_NORMAL;
    case Timing::FillMode::FORWARDS:
      return timing.direction == Timing::PlaybackDirection::REVERSE ||
             timing.direction == Timing::PlaybackDirection::ALTERNATE_REVERSE;
    case Timing::FillMode::NONE:
    case Timing::FillMode::AUTO:
      return false;
  }

  NOTREACHED();
}

class CSSTransitionProxy : public AnimationProxy {
 public:
  explicit CSSTransitionProxy(std::optional<AnimationTimeDelta> current_time)
      : current_time_(current_time) {}

  // AnimationProxy interface.
  bool AtScrollTimelineBoundary() const override { return false; }
  std::optional<AnimationTimeDelta> TimelineDuration() const override {
    return std::nullopt;
  }
  AnimationTimeDelta IntrinsicIterationDuration() const override {
    return AnimationTimeDelta();
  }
  double PlaybackRate() const override { return 1; }
  bool Paused() const override { return false; }
  std::optional<AnimationTimeDelta> InheritedTime() const override {
    return current_time_;
  }

 private:
  std::optional<AnimationTimeDelta> current_time_;
};

// A keyframe can have an offset as a fixed percent or as a
// <timeline-range percent>. In the later case, we store the specified
// offset on the Keyframe, and delay the resolution that offset until later.
// (See ResolveTimelineOffset).
bool SetOffsets(Keyframe& keyframe, const KeyframeOffset& offset) {
  if (offset.name == TimelineOffset::NamedRange::kNone) {
    keyframe.SetOffset(offset.percent);
    return false;
  }

  TimelineOffset timeline_offset(offset.name,
                                 Length::Percent(100 * offset.percent));
  keyframe.SetOffset(std::nullopt);
  keyframe.SetTimelineOffset(timeline_offset);
  return true;
}

// Processes keyframe rules, extracting the timing function and properties being
// animated for each keyframe. The extraction process is doing more work that
// strictly required for the setup to step 6 in the spec
// (https://drafts.csswg.org/css-animations-2/#keyframes) as an optimization
// to avoid needing to process each rule multiple times to extract different
// properties.
StringKeyframeVector ProcessKeyframesRule(
    const StyleRuleKeyframes* keyframes_rule,
    const TreeScope* tree_scope,
    const Document& document,
    const ComputedStyle* parent_style,
    TimingFunction* default_timing_function,
    WritingDirectionMode writing_direction,
    bool& has_named_range_keyframes) {
  StringKeyframeVector keyframes;
  const HeapVector<Member<StyleRuleKeyframe>>& style_keyframes =
      keyframes_rule->Keyframes();
  for (const StyleRuleKeyframe* style_keyframe : style_keyframes) {
    auto* keyframe = MakeGarbageCollected<StringKeyframe>(tree_scope);
    const Vector<KeyframeOffset>& offsets = style_keyframe->Keys();
    DCHECK(!offsets.empty());

    has_named_range_keyframes |= SetOffsets(*keyframe, offsets[0]);
    keyframe->SetEasing(default_timing_function);
    const CSSPropertyValueSet& properties = style_keyframe->Properties();
    for (const CSSPropertyValue& property_reference : properties.Properties()) {
      CSSPropertyName property_name =
          property_reference
              .Name();  // Keep property_name.custom_property_ alive for at
                        // least as long as ref below.
      CSSPropertyRef ref(&property_name, document);
      const CSSProperty& property = ref.GetProperty();
      if (property.PropertyID() == CSSPropertyID::kAnimationComposition) {
        if (const auto* value_list =
                DynamicTo<CSSValueList>(property_reference.Value())) {
          if (const auto* identifier_value =
                  DynamicTo<CSSIdentifierValue>(value_list->Item(0))) {
            keyframe->SetComposite(
                identifier_value->ConvertTo<EffectModel::CompositeOperation>());
          }
        }
      } else if (property.PropertyID() ==
                 CSSPropertyID::kAnimationTimingFunction) {
        const CSSValue& value = property_reference.Value();
        scoped_refptr<TimingFunction> timing_function;
        if (value.IsInheritedValue() && parent_style->Animations()) {
          timing_function = parent_style->Animations()->TimingFunctionList()[0];
        } else if (auto* value_list = DynamicTo<CSSValueList>(value)) {
          MediaValues* media_values =
              MediaValues::CreateDynamicIfFrameExists(document.GetFrame());
          timing_function = CSSToStyleMap::MapAnimationTimingFunction(
              *media_values, value_list->Item(0));
        } else if (value.IsCSSWideKeyword()) {
          timing_function = CSSTimingData::InitialTimingFunction();
        } else {
          // Values like var() may be represented as unparsed at this stage and
          // cannot be mapped to a TimingFunction yet; fall back to the default.
          timing_function = default_timing_function
                                ? default_timing_function
                                : CSSTimingData::InitialTimingFunction();
        }
        keyframe->SetEasing(std::move(timing_function));
      } else if (!CSSAnimations::IsAnimationAffectingProperty(property)) {
        // Map Logical to physical property name.
        const CSSProperty& physical_property =
            property.ToPhysical(writing_direction);
        const CSSPropertyName& name = physical_property.GetCSSPropertyName();
        keyframe->SetCSSPropertyValue(name, property_reference.Value());
      }
    }
    keyframes.push_back(keyframe);

    // The last keyframe specified at a given offset is used.
    for (wtf_size_t j = 1; j < offsets.size(); ++j) {
      StringKeyframe* clone = To<StringKeyframe>(keyframe->Clone());
      has_named_range_keyframes |= SetOffsets(*clone, offsets[j]);
      keyframes.push_back(clone);
    }
  }
  for (wtf_size_t i = 0; i < keyframes.size(); i++) {
    keyframes[i]->SetIndex(i);
  }
  StableSort(keyframes, &Keyframe::LessThan);
  return keyframes;
}

// Finds the index of a keyframe with matching offset and easing.
std::optional<int> FindIndexOfMatchingKeyframe(
    const StringKeyframeVector& keyframes,
    wtf_size_t start_index,
    std::optional<double> offset,
    std::optional<TimelineOffset> timeline_offset,
    const TimingFunction& easing,
    const std::optional<EffectModel::CompositeOperation>& composite) {
  for (wtf_size_t i = start_index; i < keyframes.size(); i++) {
    StringKeyframe* keyframe = keyframes[i];
    // Keyframes are sorted by offset. Search can stop once we hit and offset
    // that exceeds the target value.
    if (offset && keyframe->Offset() && offset < keyframe->Offset()) {
      break;
    }

    // Timeline offsets do not need to be consecutive.
    if (timeline_offset != keyframe->GetTimelineOffset()) {
      continue;
    }

    if (easing.ToString() != keyframe->Easing().ToString()) {
      continue;
    }

    if (composite == keyframe->Composite()) {
      return i;
    }
  }
  return std::nullopt;
}

StringKeyframeEffectModel* CreateKeyframeEffectModel(
    StyleResolver* resolver,
    Element& element,
    const Element& animating_element,
    WritingDirectionMode writing_direction,
    const ComputedStyle* parent_style,
    const AtomicString& name,
    TimingFunction* default_timing_function,
    EffectModel::CompositeOperation composite,
    size_t animation_index,
    const TreeScope* name_tree_scope) {
  // The algorithm for constructing string keyframes for a CSS animation is
  // covered in the following spec:
  // https://drafts.csswg.org/css-animations-2/#keyframes

  // For a given target (pseudo-)element, element, animation name, and
  // position of the animation in element’s animation-name list, keyframe
  // objects are generated as follows:

  // 1. Let default timing function be the timing function at the position
  //    of the resolved value of the animation-timing-function for element,
  //    repeating the list as necessary as described in CSS Animations 1 §4.2
  //    The animation-name property.

  // 2. Let default composite be replace.

  // 3. Find the last @keyframes at-rule in document order with <keyframes-name>
  //    matching name.
  //    If there is no @keyframes at-rule with <keyframes-name> matching name,
  //    abort this procedure. In this case no animation is generated, and any
  //    existing animation matching name is canceled.

  StyleResolver::FindKeyframesRuleResult find_result =
      resolver->FindKeyframesRule(&element, &animating_element, name,
                                  name_tree_scope);
  const StyleRuleKeyframes* keyframes_rule = find_result.rule;
  DCHECK(keyframes_rule);

  // 4. Let keyframes be an empty sequence of keyframe objects.
  StringKeyframeVector keyframes;

  // 5. Let animated properties be an empty set of longhand CSS property names.
  PropertySet animated_properties;

  // Start and end properties are also tracked to simplify the process of
  // determining if the first and last keyframes are missing properties.
  PropertySet start_properties;
  PropertySet end_properties;

  PropertySet fixed_offset_properties;

  HashMap<String, PropertySet> timeline_offset_properties_map;

  // Properties that have already been processed at the current keyframe.
  PropertySet* current_offset_properties;

  // 6. Perform a stable sort of the keyframe blocks in the @keyframes rule by
  //    the offset specified in the keyframe selector, and iterate over the
  //    result in reverse applying the following steps:
  bool has_named_range_keyframes = false;
  keyframes = ProcessKeyframesRule(keyframes_rule, find_result.tree_scope,
                                   element.GetDocument(), parent_style,
                                   default_timing_function, writing_direction,
                                   has_named_range_keyframes);

  std::optional<double> last_offset;
  wtf_size_t merged_frame_count = 0;
  for (wtf_size_t i = keyframes.size(); i > 0; --i) {
    // 6.1 Let keyframe offset be the value of the keyframe selector converted
    //     to a value in the range 0 ≤ keyframe offset ≤ 1.
    int source_index = i - 1;
    StringKeyframe* rule_keyframe = keyframes[source_index];
    std::optional<double> keyframe_offset = rule_keyframe->Offset();
    std::optional<TimelineOffset> timeline_offset =
        rule_keyframe->GetTimelineOffset();

    if (!timeline_offset) {
      current_offset_properties = &fixed_offset_properties;
    } else {
      String key = timeline_offset->ToString();
      // insert() returns the existing entry when the key is present (without
      // overwriting) and creates it otherwise, so a single lookup suffices.
      current_offset_properties =
          &timeline_offset_properties_map.insert(key, PropertySet())
               .stored_value->value;
    }

    // 6.2 Let keyframe timing function be the value of the last valid
    //     declaration of animation-timing-function specified on the keyframe
    //     block, or, if there is no such valid declaration, default timing
    //     function.
    const TimingFunction& easing = rule_keyframe->Easing();

    // 6.3 Let keyframe composite be the value of the last valid declaration of
    // animation-composition specified on the keyframe block,
    // or, if there is no such valid declaration, default composite.
    std::optional<EffectModel::CompositeOperation> keyframe_composite =
        rule_keyframe->Composite();

    // 6.4 After converting keyframe timing function to its canonical form (e.g.
    //     such that step-end becomes steps(1, end)) let keyframe refer to the
    //     existing keyframe in keyframes with matching keyframe offset and
    //     timing function, if any.
    //     If there is no such existing keyframe, let keyframe be a new empty
    //     keyframe with offset, keyframe offset, and timing function, keyframe
    //     timing function, and prepend it to keyframes.

    // Prevent stomping a rule override by tracking properties applied at
    // the current offset.
    if (last_offset != keyframe_offset && !timeline_offset) {
      fixed_offset_properties.clear();
      last_offset = keyframe_offset;
    }

    // TODO(crbug.com/1408702): we should merge keyframes to the most left one,
    // not the most right one.
    // Avoid unnecessary creation of extra keyframes by merging into
    // existing keyframes.
    std::optional<int> existing_keyframe_index = FindIndexOfMatchingKeyframe(
        keyframes, source_index + merged_frame_count + 1, keyframe_offset,
        timeline_offset, easing, keyframe_composite);
    int target_index;
    if (existing_keyframe_index) {
      // Merge keyframe propoerties.
      target_index = existing_keyframe_index.value();
      merged_frame_count++;
    } else {
      target_index = source_index + merged_frame_count;
      if (target_index != source_index) {
        // Move keyframe to fill the gap.
        keyframes[target_index] = keyframes[source_index];
        source_index = target_index;
      }
    }

    // 6.5 Iterate over all declarations in the keyframe block and add them to
    //     keyframe such that:
    //     * All variable references are resolved to their current values.
    //     * Each shorthand property is expanded to its longhand subproperties.
    //     * All logical properties are converted to their equivalent physical
    //       properties.
    //     * For any expanded physical longhand properties that appear more than
    //       once, only the last declaration in source order is added.
    //       Note, since multiple keyframe blocks may specify the same keyframe
    //       offset, and since this algorithm iterates over these blocks in
    //       reverse, this implies that if any properties are encountered that
    //       have already added at this same keyframe offset, they should be
    //       skipped.
    //     * All property values are replaced with their computed values.
    // 6.6 Add each property name that was added to keyframe
    //     to animated properties.
    StringKeyframe* keyframe = keyframes[target_index];
    for (const auto& property : rule_keyframe->Properties()) {
      CSSPropertyName property_name = property.GetCSSPropertyName();

      // Since processing keyframes in reverse order, skipping properties that
      // have already been inserted prevents overwriting a later merged
      // keyframe.
      if (current_offset_properties->Contains(property_name)) {
        continue;
      }

      if (source_index != target_index) {
        keyframe->SetCSSPropertyValue(
            property.GetCSSPropertyName(),
            rule_keyframe->CssPropertyValue(property));
      }

      current_offset_properties->insert(property_name);
      animated_properties.insert(property_name);
      if (keyframe_offset == 0)
        start_properties.insert(property_name);
      else if (keyframe_offset == 1)
        end_properties.insert(property_name);
    }
  }

  // Compact the vector of keyframes if any keyframes have been merged.
  keyframes.EraseAt(0, merged_frame_count);

  // Steps 7 and 8 are for adding boundary (neutral) keyframes if needed.
  // These steps are deferred and handled in
  // KeyframeEffectModelBase::PropertySpecificKeyframeGroup::
  // AddSyntheticKeyframeIfRequired
  // The rationale for not adding here is as follows:
  //   1. Neutral keyframes are also needed for CSS transitions and
  //      programmatic animations. Avoid duplicating work.
  //   2. Keyframe ordering can change due to timeline offsets within keyframes.
  //      This reordering makes it cumbersome to have to remove and re-inject
  //      neutral keyframes if explicitly added.
  // NOTE: By not adding here, we need to explicitly inject into the set
  // generated in effect.getKeyframes().

  auto* model = MakeGarbageCollected<CssKeyframeEffectModel>(
      keyframes, composite, default_timing_function, has_named_range_keyframes);
  if (animation_index > 0 && model->HasSyntheticKeyframes()) {
    UseCounter::Count(element.GetDocument(),
                      WebFeature::kCSSAnimationsStackedNeutralKeyframe);
  }

  return model;
}

// Returns the start time of an animation given the start delay. A negative
// start delay results in the animation starting with non-zero progress.
AnimationTimeDelta StartTimeFromDelay(AnimationTimeDelta start_delay) {
  return start_delay < AnimationTimeDelta() ? -start_delay
                                            : AnimationTimeDelta();
}

// Timing functions for computing elapsed time of an event.

AnimationTimeDelta IntervalStart(const AnimationEffect& effect) {
  AnimationTimeDelta start_delay = effect.NormalizedTiming().start_delay;
  const AnimationTimeDelta active_duration =
      effect.NormalizedTiming().active_duration;
  // This fixes a problem where start_delay could be -0
  if (!start_delay.is_zero()) {
    start_delay = -start_delay;
  }
  return std::max(std::min(start_delay, active_duration), AnimationTimeDelta());
}

AnimationTimeDelta IntervalEnd(const AnimationEffect& effect) {
  const AnimationTimeDelta start_delay = effect.NormalizedTiming().start_delay;
  const AnimationTimeDelta end_delay = effect.NormalizedTiming().end_delay;
  const AnimationTimeDelta active_duration =
      effect.NormalizedTiming().active_duration;
  const AnimationTimeDelta target_effect_end =
      std::max(start_delay + active_duration + end_delay, AnimationTimeDelta());
  return std::max(std::min(target_effect_end - start_delay, active_duration),
                  AnimationTimeDelta());
}

AnimationTimeDelta IterationElapsedTime(const AnimationEffect& effect,
                                        double previous_iteration) {
  const double current_iteration = effect.CurrentIteration().value();
  const double iteration_boundary = (previous_iteration > current_iteration)
                                        ? current_iteration + 1
                                        : current_iteration;
  const double iteration_start = effect.SpecifiedTiming().iteration_start;
  const AnimationTimeDelta iteration_duration =
      effect.NormalizedTiming().iteration_duration;
  return iteration_duration * (iteration_boundary - iteration_start);
}

const CSSAnimationUpdate* GetPendingAnimationUpdate(Node& node) {
  Element* element = DynamicTo<Element>(node);
  if (!element)
    return nullptr;
  ElementAnimations* element_animations = element->GetElementAnimations();
  if (!element_animations)
    return nullptr;
  return &element_animations->CssAnimations().PendingUpdate();
}

// SpecifiedTimelines "zips" together name/axis/inset vectors such that
// individual name/axis/inset values can be accessed as a tuple.
//
// SpecifiedTimelines skips over entries with empty names (which
// represent "none"), because such entries should not yield timelines.
class SpecifiedTimelines {
  STACK_ALLOCATED();

 public:
  explicit SpecifiedTimelines(const ScopedCSSNameList* names,
                              const Vector<TimelineAxis>& axes,
                              const Vector<TimelineInset>* insets)
      : names_(names), axes_(axes), insets_(insets) {}

  class Iterator {
    STACK_ALLOCATED();

   public:
    Iterator(wtf_size_t index, const SpecifiedTimelines& timelines)
        : index_(index), timelines_(timelines) {}

    std::tuple<const ScopedCSSName*, TimelineAxis, TimelineInset> operator*()
        const {
      const ScopedCSSNameList* names = timelines_.names_;
      const Vector<TimelineAxis>& axes = timelines_.axes_;
      const Vector<TimelineInset>* insets = timelines_.insets_;

      const ScopedCSSName* name = names->GetNames()[index_].Get();
      TimelineAxis axis = axes.empty()
                              ? TimelineAxis::kBlock
                              : axes[std::min(index_, axes.size() - 1)];
      const TimelineInset& inset =
          (!insets || insets->empty())
              ? TimelineInset()
              : (*insets)[std::min(index_, insets->size() - 1)];

      return std::make_tuple(name, axis, inset);
    }

    void operator++() { index_ = timelines_.SkipPastNone(index_ + 1); }

    bool operator==(const Iterator& o) const { return index_ == o.index_; }

   private:
    wtf_size_t index_;
    const SpecifiedTimelines& timelines_;
  };

  Iterator begin() const { return Iterator(SkipPastNone(0), *this); }

  Iterator end() const { return Iterator(Size(), *this); }

 private:
  wtf_size_t Size() const { return names_ ? names_->GetNames().size() : 0; }

  wtf_size_t SkipPastNone(wtf_size_t start) const {
    wtf_size_t size = Size();
    wtf_size_t index = start;
    DCHECK_LE(index, size);
    // nullptr represents "none".
    while (index < size && !names_->GetNames()[index]) {
      ++index;
    }
    return index;
  }

  const ScopedCSSNameList* names_;
  const Vector<TimelineAxis>& axes_;
  const Vector<TimelineInset>* insets_;
};

class SpecifiedScrollTimelines : public SpecifiedTimelines {
  STACK_ALLOCATED();

 public:
  explicit SpecifiedScrollTimelines(const ComputedStyleBuilder& style_builder)
      : SpecifiedTimelines(style_builder.ScrollTimelineName(),
                           style_builder.ScrollTimelineAxis(),
                           /* insets */ nullptr) {}
};

class SpecifiedViewTimelines : public SpecifiedTimelines {
  STACK_ALLOCATED();

 public:
  explicit SpecifiedViewTimelines(const ComputedStyleBuilder& style_builder)
      : SpecifiedTimelines(style_builder.ViewTimelineName(),
                           style_builder.ViewTimelineAxis(),
                           &style_builder.ViewTimelineInset()) {}
};

// Invokes `callback` for each timeline we would end up with had
// `changed_timelines` been applied to `existing_timelines`.
template <typename TimelineType, typename CallbackFunc>
void ForEachTimeline(const CSSTimelineMap<TimelineType>* existing_timelines,
                     const CSSTimelineMap<TimelineType>* changed_timelines,
                     CallbackFunc callback) {
  // First, search through existing named timelines.
  if (existing_timelines) {
    for (auto [name, value] : *existing_timelines) {
      // Skip timelines that are changed; they will be handled by the next
      // for-loop.
      if (changed_timelines && changed_timelines->Contains(name)) {
        continue;
      }
      callback(name, value.Get());
    }
  }

  // Search through timelines created or modified this CSSAnimationUpdate.
  if (changed_timelines) {
    for (auto [name, value] : *changed_timelines) {
      if (!value) {
        // A value of nullptr means that a currently existing timeline
        // was removed.
        continue;
      }
      callback(name, value.Get());
    }
  }
}

// When calculating timeline updates, we initially assume that all timelines
// are going to be removed, and then erase the nullptr entries for timelines
// where we discover that this doesn't apply.
template <typename MapType>
MapType NullifyExistingTimelines(const MapType* existing_timelines) {
  MapType map;
  if (existing_timelines) {
    for (const auto& key : existing_timelines->Keys()) {
      map.Set(key, nullptr);
    }
  }
  return map;
}

template <typename TimelineType>
TimelineType* GetTimeline(const CSSTimelineMap<TimelineType>* timelines,
                          const AtomicString& name) {
  if (!timelines) {
    return nullptr;
  }
  auto i = timelines->find(name);
  return i != timelines->end() ? i->value.Get() : nullptr;
}

DeferredTimeline* GetTimelineAttachment(
    const TimelineAttachmentMap* timeline_attachments,
    ScrollTimeline* timeline) {
  if (!timeline_attachments) {
    return nullptr;
  }
  auto i = timeline_attachments->find(timeline);
  return i != timeline_attachments->end() ? i->value.Get() : nullptr;
}

Element* ParentElementForTimelineTraversal(Node& node) {
  return LayoutTreeBuilderTraversal::ParentElement(node);
}

Element* ResolveReferenceElement(Document& document,
                                 TimelineScroller scroller,
                                 Element* reference_element) {
  switch (scroller) {
    case TimelineScroller::kNearest:
    case TimelineScroller::kSelf:
      return reference_element;
    case TimelineScroller::kRoot:
      return document.ScrollingElementNoLayout();
  }
}

ScrollTimeline::ReferenceType ComputeReferenceType(TimelineScroller scroller) {
  switch (scroller) {
    case TimelineScroller::kNearest:
      return ScrollTimeline::ReferenceType::kNearestAncestor;
    case TimelineScroller::kRoot:
    case TimelineScroller::kSelf:
      return ScrollTimeline::ReferenceType::kSource;
  }
}

ScrollTimeline::ScrollAxis ComputeAxis(TimelineAxis axis) {
  switch (axis) {
    case TimelineAxis::kBlock:
      return ScrollTimeline::ScrollAxis::kBlock;
    case TimelineAxis::kInline:
      return ScrollTimeline::ScrollAxis::kInline;
    case TimelineAxis::kX:
      return ScrollTimeline::ScrollAxis::kX;
    case TimelineAxis::kY:
      return ScrollTimeline::ScrollAxis::kY;
  }

  NOTREACHED();
}

// The CSSScrollTimelineOptions and CSSViewTimelineOptions structs exist
// in order to avoid creating a new Scroll/ViewTimeline when doing so
// would anyway result in exactly the same Scroll/ViewTimeline that we
// already have. (See TimelineMatches functions).

struct CSSScrollTimelineOptions {
  STACK_ALLOCATED();

 public:
  CSSScrollTimelineOptions(Document& document,
                           TimelineScroller scroller,
                           Element* reference_element,
                           TimelineAxis axis,
                           const TreeScope* tree_scope)
      : reference_type(ComputeReferenceType(scroller)),
        reference_element(
            ResolveReferenceElement(document, scroller, reference_element)),
        axis(ComputeAxis(axis)),
        tree_scope(tree_scope) {}

  ScrollTimeline::ReferenceType reference_type;
  Element* reference_element;
  ScrollTimeline::ScrollAxis axis;
  const TreeScope* tree_scope;
};

struct CSSViewTimelineOptions {
  STACK_ALLOCATED();

 public:
  CSSViewTimelineOptions(Element* subject,
                         TimelineAxis axis,
                         TimelineInset inset,
                         const TreeScope* tree_scope)
      : subject(subject),
        axis(ComputeAxis(axis)),
        inset(inset),
        tree_scope(tree_scope) {}

  Element* subject;
  ScrollTimeline::ScrollAxis axis;
  TimelineInset inset;
  const TreeScope* tree_scope;
};

bool TimelineMatches(const ScrollTimeline& timeline,
                     const CSSScrollTimelineOptions& options) {
  return timeline.Matches(options.reference_type, options.reference_element,
                          options.axis, options.tree_scope);
}

bool TimelineMatches(const ViewTimeline& timeline,
                     const CSSViewTimelineOptions& options) {
  return timeline.Matches(options.subject, options.axis, options.inset,
                          options.tree_scope);
}

Vector<const CSSProperty*> PropertiesForTransitionAll(
    bool with_discrete,
    const ExecutionContext* execution_context) {
  Vector<const CSSProperty*> properties;
  for (CSSPropertyID id : CSSPropertyIDList()) {
    // Avoid creating overlapping transitions with perspective-origin and
    // transition-origin.
    // transition:all shouldn't expand to itself
    if (id == CSSPropertyID::kWebkitPerspectiveOriginX ||
        id == CSSPropertyID::kWebkitPerspectiveOriginY ||
        id == CSSPropertyID::kWebkitTransformOriginX ||
        id == CSSPropertyID::kWebkitTransformOriginY ||
        id == CSSPropertyID::kWebkitTransformOriginZ ||
        id == CSSPropertyID::kAll) {
      continue;
    }
    const CSSProperty& property = CSSProperty::Get(id);
    if (!property.IsProperty()) {
      continue;
    }
    if (!with_discrete && !property.IsInterpolable()) {
      continue;
    }
    if (CSSAnimations::IsAnimationAffectingProperty(property) ||
        property.IsShorthand()) {
      DCHECK(with_discrete);
      continue;
    }
    if (!property.IsWebExposed(execution_context)) {
      continue;
    }

    properties.push_back(&property);
  }
  return properties;
}

const StylePropertyShorthand& PropertiesForTransitionAllDiscrete(
    const ExecutionContext* execution_context) {
  static base::NoDestructor<Vector<const CSSProperty*>> properties(
      PropertiesForTransitionAll(true, execution_context));
  static StylePropertyShorthand property_shorthand(CSSPropertyID::kInvalid,
                                                   *properties);
  return property_shorthand;
}

const StylePropertyShorthand& PropertiesForTransitionAllNormal(
    const ExecutionContext* execution_context) {
  static base::NoDestructor<Vector<const CSSProperty*>> properties(
      PropertiesForTransitionAll(false, execution_context));
  static StylePropertyShorthand property_shorthand(CSSPropertyID::kInvalid,
                                                   *properties);
  return property_shorthand;
}

bool IsNonTransitionableTransformInterpolation(const InterpolationValue& start,
                                               const InterpolationValue& end) {
  const InterpolableValue* start_value = start.interpolable_value;
  if (!start_value || !start_value->IsTransformList()) {
    return false;
  }
  const TransformOperations start_operations =
      To<InterpolableTransformList>(start_value)->operations();

  const InterpolableValue* end_value = end.interpolable_value;
  if (!end_value || !end_value->IsTransformList()) {
    return false;
  }
  const TransformOperations end_operations =
      To<InterpolableTransformList>(end_value)->operations();

  return !start_operations.CanSmoothlyBlendWith(end_operations);
}

}  // namespace

void CSSAnimations::CalculateScrollTimelineUpdate(
    CSSAnimationUpdate& update,
    Element& animating_element,
    const ComputedStyleBuilder& style_builder) {
  const CSSAnimations::TimelineData* timeline_data =
      GetTimelineData(animating_element);
  const CSSScrollTimelineMap* existing_scroll_timelines =
      (timeline_data && !timeline_data->GetScrollTimelines().empty())
          ? &timeline_data->GetScrollTimelines()
          : nullptr;
  if ((style_builder.ScrollTimelineName() &&
       !style_builder.ScrollTimelineName()->GetNames().empty()) ||
      existing_scroll_timelines) {
    update.SetChangedScrollTimelines(CalculateChangedScrollTimelines(
        animating_element, existing_scroll_timelines, style_builder));
  }
}

void CSSAnimations::CalculateViewTimelineUpdate(
    CSSAnimationUpdate& update,
    Element& animating_element,
    const ComputedStyleBuilder& style_builder) {
  const CSSAnimations::TimelineData* timeline_data =
      GetTimelineData(animating_element);
  const CSSViewTimelineMap* existing_view_timelines =
      (timeline_data && !timeline_data->GetViewTimelines().empty())
          ? &timeline_data->GetViewTimelines()
          : nullptr;
  if ((style_builder.ViewTimelineName() &&
       !style_builder.ViewTimelineName()->GetNames().empty()) ||
      existing_view_timelines) {
    update.SetChangedViewTimelines(CalculateChangedViewTimelines(
        animating_element, existing_view_timelines, style_builder));
  }
}

void CSSAnimations::CalculateDeferredTimelineMapUpdate(
    CSSAnimationUpdate& update,
    Element& animating_element,
    const ComputedStyleBuilder& style_builder) {
  const StyleTimelineScope& new_filter = style_builder.TimelineScope();
  const CSSAnimations::TimelineData* timeline_data =
      GetTimelineData(animating_element);
  const CSSDeferredTimelineMap* existing_deferred_timeline_map =
      timeline_data ? &timeline_data->GetDeferredTimelineMap() : nullptr;
  const StyleTimelineScope& existing_filter =
      existing_deferred_timeline_map
          ? existing_deferred_timeline_map->GetFilter()
          : StyleTimelineScope();
  if (new_filter != existing_filter) {
    CSSDeferredTimelineMap new_map =
        existing_deferred_timeline_map
            ? CSSDeferredTimelineMap(*existing_deferred_timeline_map,
                                     std::move(new_filter))
            : CSSDeferredTimelineMap(std::move(new_filter));
    update.SetUpdatedDeferredTimelineMap(std::move(new_map));
  }
}

CSSScrollTimelineMap CSSAnimations::CalculateChangedScrollTimelines(
    Element& animating_element,
    const CSSScrollTimelineMap* existing_scroll_timelines,
    const ComputedStyleBuilder& style_builder) {
  CSSScrollTimelineMap changed_timelines =
      NullifyExistingTimelines(existing_scroll_timelines);

  Document& document = animating_element.GetDocument();

  for (auto [name, axis, inset] : SpecifiedScrollTimelines(style_builder)) {
    // Note: ScrollTimeline does not use insets.
    ScrollTimeline* existing_timeline =
        GetTimeline(existing_scroll_timelines, name->GetName());
    CSSScrollTimelineOptions options(document, TimelineScroller::kSelf,
                                     &animating_element, axis,
                                     name->GetTreeScope());
    if (existing_timeline && TimelineMatches(*existing_timeline, options)) {
      changed_timelines.erase(name->GetName());
      continue;
    }
    ScrollTimeline* new_timeline = MakeGarbageCollected<ScrollTimeline>(
        &document, options.reference_type, options.reference_element,
        options.axis, options.tree_scope);
    new_timeline->ServiceAnimations(kTimingUpdateOnDemand);
    changed_timelines.Set(name->GetName(), new_timeline);
  }

  return changed_timelines;
}

CSSViewTimelineMap CSSAnimations::CalculateChangedViewTimelines(
    Element& animating_element,
    const CSSViewTimelineMap* existing_view_timelines,
    const ComputedStyleBuilder& style_builder) {
  CSSViewTimelineMap changed_timelines =
      NullifyExistingTimelines(existing_view_timelines);

  for (auto [name, axis, inset] : SpecifiedViewTimelines(style_builder)) {
    ViewTimeline* existing_timeline =
        GetTimeline(existing_view_timelines, name->GetName());
    CSSViewTimelineOptions options(&animating_element, axis, inset,
                                   name->GetTreeScope());
    if (existing_timeline && TimelineMatches(*existing_timeline, options)) {
      changed_timelines.erase(name->GetName());
      continue;
    }
    ViewTimeline* new_timeline = MakeGarbageCollected<ViewTimeline>(
        &animating_element.GetDocument(), options.subject, options.axis,
        options.inset, options.tree_scope);
    new_timeline->ServiceAnimations(kTimingUpdateOnDemand);
    changed_timelines.Set(name->GetName(), new_timeline);
  }

  return changed_timelines;
}

// static
void CSSAnimations::UpdateNamedTriggers(Element& element,
                                        const CSSAnimationUpdate& update) {
  NamedAnimationTriggerMap* existing_trigger_map = element.NamedTriggers();
  NamedAnimationTriggerMap new_trigger_map;

  const ComputedStyle* style = element.GetComputedStyle();
  const CSSAnimationData* data = style ? style->Animations() : nullptr;
  bool is_update_needed = false;

  if (data) {
    const HeapVector<Member<const ScopedCSSName>>& trigger_names =
        data->TimelineTriggerNameList();

    for (wtf_size_t i = 0; i < trigger_names.size(); i++) {
      Member<const ScopedCSSName> name = trigger_names[i];
      if (!name) {
        continue;
      }

      TimelineTrigger* existing_trigger =
          DynamicTo<TimelineTrigger>(element.NamedTrigger(name));
      TimelineTrigger* new_trigger = CSSAnimations::ComputeTimelineTrigger(
          data, i, update, style->EffectiveZoom(), &element, existing_trigger);

      new_trigger_map.Set(name, new_trigger);
      if (new_trigger == existing_trigger) {
        continue;
      }

      is_update_needed = true;
    }
  }

  if (existing_trigger_map) {
    for (const auto& entry : *existing_trigger_map) {
      const ScopedCSSName* name = entry.key;
      if (new_trigger_map.Contains(name)) {
        continue;
      }

      // Make sure the rest of the DOM knows this name is now obsolete.
      is_update_needed = true;
    }
  }

  if (is_update_needed) {
    element.SetNamedTriggers(std::move(new_trigger_map));
  }
}

template <>
const CSSScrollTimelineMap*
CSSAnimations::GetExistingTimelines<CSSScrollTimelineMap>(
    const TimelineData* data) {
  return data ? &data->GetScrollTimelines() : nullptr;
}

template <>
const CSSScrollTimelineMap*
CSSAnimations::GetChangedTimelines<CSSScrollTimelineMap>(
    const CSSAnimationUpdate* update) {
  return update ? &update->ChangedScrollTimelines() : nullptr;
}

template <>
const CSSViewTimelineMap*
CSSAnimations::GetExistingTimelines<CSSViewTimelineMap>(
    const TimelineData* data) {
  return data ? &data->GetViewTimelines() : nullptr;
}

template <>
const CSSViewTimelineMap*
CSSAnimations::GetChangedTimelines<CSSViewTimelineMap>(
    const CSSAnimationUpdate* update) {
  return update ? &update->ChangedViewTimelines() : nullptr;
}

template <typename TimelineType, typename CallbackFunc>
void CSSAnimations::ForEachTimeline(const TimelineData* timeline_data,
                                    const CSSAnimationUpdate* update,
                                    CallbackFunc callback) {
  blink::ForEachTimeline<TimelineType, CallbackFunc>(
      GetExistingTimelines<CSSTimelineMap<TimelineType>>(timeline_data),
      GetChangedTimelines<CSSTimelineMap<TimelineType>>(update), callback);
}

template <typename TimelineType>
void CSSAnimations::CalculateChangedTimelineAttachments(
    Element& animating_element,
    const TimelineData* timeline_data,
    const CSSAnimationUpdate& update,
    const TimelineAttachmentMap* existing_attachments,
    TimelineAttachmentMap& result) {
  ForEachTimeline<TimelineType>(
      timeline_data, &update,
      [&animating_element, &update, &existing_attachments, &result](
          const AtomicString& name, TimelineType* attaching_timeline) {
        const TreeScope* tree_scope = attaching_timeline->GetTreeScope();
        if (!tree_scope) {
          tree_scope = &animating_element.GetTreeScope();
        }
        DeferredTimeline* new_deferred_timeline = FindAncestorDeferredTimeline(
            name, &animating_element, &update, tree_scope);
        DeferredTimeline* existing_deferred_timeline =
            GetTimelineAttachment(existing_attachments, attaching_timeline);
        if (existing_deferred_timeline == new_deferred_timeline) {
          // No change, remove explicit nullptr previously added by
          // CalculateTimelineAttachmentUpdate.
          result.erase(attaching_timeline);
        } else {
          result.Set(attaching_timeline, new_deferred_timeline);
        }
      });
}

void CSSAnimations::CalculateTimelineAttachmentUpdate(
    CSSAnimationUpdate& update,
    Element& animating_element) {
  const CSSAnimations::TimelineData* timeline_data =
      GetTimelineData(animating_element);

  if (update.ChangedScrollTimelines().empty() &&
      update.ChangedViewTimelines().empty() &&
      (!timeline_data || timeline_data->IsEmpty())) {
    return;
  }

  // We initially assume that all existing timeline attachments will be removed.
  // This is represented by  populating the TimelineAttachmentMap with explicit
  // nullptr values for each existing attachment.
  const TimelineAttachmentMap* existing_attachments =
      timeline_data ? &timeline_data->GetTimelineAttachments() : nullptr;
  TimelineAttachmentMap changed_attachments =
      NullifyExistingTimelines(existing_attachments);

  // Then, for each Scroll/ViewTimeline, we find the corresponding attachment
  // (i.e. DeferredTimeline), and either erase the explicit nullptr from
  // `changed_attachments` if it matched the existing timeline, or just add it
  // otherwise.
  CalculateChangedTimelineAttachments<ScrollTimeline>(
      animating_element, timeline_data, update, existing_attachments,
      changed_attachments);
  CalculateChangedTimelineAttachments<ViewTimeline>(
      animating_element, timeline_data, update, existing_attachments,
      changed_attachments);

  update.SetChangedTimelineAttachments(std::move(changed_attachments));
}

const CSSAnimations::TimelineData* CSSAnimations::GetTimelineData(
    const Element& element) {
  const ElementAnimations* element_animations = element.GetElementAnimations();
  return element_animations
             ? &element_animations->CssAnimations().timeline_data_
             : nullptr;
}

namespace {

bool TimelineMatchesScope(const ScrollTimeline& timeline,
                          const ScopedCSSName& target_name,
                          Document& document) {
  // Only imperative timelines can be missing a tree scope. Timelines passed to
  // this function come from CSSTimelineMap, which only stores timelines
  // declared via CSS rules with a defining tree scope. Imperative timelines do
  // not participate in name-based matching and must never reach here.
  const TreeScope* def_scope = timeline.GetTreeScope();
  CHECK(def_scope);

  const TreeScope* ref_scope = target_name.GetTreeScope();
  CHECK(ref_scope);

  if (!def_scope->IsInclusiveAncestorOf(*ref_scope)) {
    UseCounter::Count(document, WebFeature::kCSSTimelineTreeScopeMismatch);
    if (RuntimeEnabledFeatures::CSSTreeScopedScrollTimelineEnabled()) {
      return false;
    }
  }
  return true;
}

}  // namespace

ScrollSnapshotTimeline* CSSAnimations::FindTimelineForNode(
    const ScopedCSSName* target_name,
    Node* node,
    const CSSAnimationUpdate* update) {
  Element* element = DynamicTo<Element>(node);
  if (!element)
    return nullptr;
  const TimelineData* timeline_data = GetTimelineData(*element);
  if (ScrollTimeline* timeline = FindTimelineForElement<ScrollTimeline>(
          element->GetDocument(), target_name, timeline_data, update)) {
    return timeline;
  }
  if (ViewTimeline* timeline = FindTimelineForElement<ViewTimeline>(
          element->GetDocument(), target_name, timeline_data, update)) {
    return timeline;
  }
  return FindDeferredTimelineForElement(
      element->GetDocument(), target_name->GetName(), timeline_data, update);
}

template <typename TimelineType>
TimelineType* CSSAnimations::FindTimelineForElement(
    Document& document,
    const ScopedCSSName* target_name,
    const TimelineData* timeline_data,
    const CSSAnimationUpdate* update) {
  CHECK(target_name);
  const AtomicString& name = target_name->GetName();
  // Give changed timelines precedence, such that any updated timelines
  // (e.g. switching the timeline axis) are taken into account immediately.
  if (const CSSTimelineMap<TimelineType>* changed_timelines =
          GetChangedTimelines<CSSTimelineMap<TimelineType>>(update)) {
    auto it = changed_timelines->find(name);
    if (it != changed_timelines->end()) {
      return (it->value &&
              TimelineMatchesScope(*it->value, *target_name, document))
                 ? it->value
                 : nullptr;
    }
  }
  if (const CSSTimelineMap<TimelineType>* existing_timelines =
          GetExistingTimelines<CSSTimelineMap<TimelineType>>(timeline_data)) {
    auto it = existing_timelines->find(name);
    if (it != existing_timelines->end()) {
      return (it->value &&
              TimelineMatchesScope(*it->value, *target_name, document))
                 ? it->value
                 : nullptr;
    }
  }
  return nullptr;
}

DeferredTimeline* CSSAnimations::FindDeferredTimelineForElement(
    Document& document,
    const AtomicString& target_name,
    const TimelineData* timeline_data,
    const CSSAnimationUpdate* update) {
  const CSSDeferredTimelineMap* map =
      update ? update->UpdatedDeferredTimelineMap() : nullptr;
  if (!map) {
    map = timeline_data ? &timeline_data->GetDeferredTimelineMap() : nullptr;
  }
  return map ? map->Find(document, target_name) : nullptr;
}

// Find a ScrollSnapshotTimeline in inclusive ancestors.
//
namespace {

ScrollSnapshotTimeline* FindGlobalTimeline(const ScopedCSSName* target_name,
                                           Document& document) {
  const TreeScope* ref_scope =
      target_name ? target_name->GetTreeScope() : nullptr;
  if (!ref_scope) {
    ref_scope = &document;
  }
  DocumentAnimations& doc_animations = document.GetDocumentAnimations();
  for (const TreeScope* scope = ref_scope; scope;
       scope = scope->ParentTreeScope()) {
    if (DeferredTimeline* deferred =
            doc_animations.FindExistingGlobalDeferredTimeline(
                *scope, target_name->GetName())) {
      if (deferred->ExposedTimeline()) {
        return deferred;
      }
    }
  }
  return &doc_animations.GetGlobalDeferredTimeline(*ref_scope,
                                                   target_name->GetName());
}

}  // namespace

// The reason `update` is provided from the outside rather than just fetching
// it from ElementAnimations, is that for the current node we're resolving style
// for, the update hasn't actually been stored on ElementAnimations yet.
ScrollSnapshotTimeline* CSSAnimations::FindAncestorTimeline(
    const ScopedCSSName* target_name,
    Node* node,
    const CSSAnimationUpdate* update) {
  DCHECK(node);
  DCHECK(target_name);

  if (ScrollSnapshotTimeline* timeline =
          FindTimelineForNode(target_name, node, update)) {
    return timeline;
  }

  Element* parent_element = ParentElementForTimelineTraversal(*node);
  if (!parent_element) {
    UseCounter::Count(node->GetDocument(),
                      WebFeature::kCSSTimelineLookupFoundNothing);
    if (RuntimeEnabledFeatures::CSSTimelineScopeGlobalEnabled()) {
      return FindGlobalTimeline(target_name, node->GetDocument());
    }
    return nullptr;
  }
  return FindAncestorTimeline(target_name, parent_element,
                              GetPendingAnimationUpdate(*parent_element));
}

// Like FindAncestorTimeline, but only looks for DeferredTimelines.
// This is used to attach Scroll/ViewTimelines to any matching DeferredTimelines
// in the ancestor chain.
DeferredTimeline* CSSAnimations::FindAncestorDeferredTimeline(
    const AtomicString& name,
    Element* element,
    const CSSAnimationUpdate* update,
    const TreeScope* tree_scope) {
  DCHECK(element);
  const TimelineData* timeline_data = GetTimelineData(*element);
  if (!tree_scope || &element->GetTreeScope() == tree_scope) {
    if (DeferredTimeline* timeline = FindDeferredTimelineForElement(
            element->GetDocument(), name, timeline_data, update)) {
      return timeline;
    }
  }
  Element* parent_element = ParentElementForTimelineTraversal(*element);
  if (!parent_element) {
    if (RuntimeEnabledFeatures::CSSTimelineScopeGlobalEnabled()) {
      return &element->GetDocument()
                  .GetDocumentAnimations()
                  .GetGlobalDeferredTimeline(
                      tree_scope ? *tree_scope : element->GetTreeScope(), name);
    }
    return nullptr;
  }
  return FindAncestorDeferredTimeline(
      name, parent_element, GetPendingAnimationUpdate(*parent_element),
      tree_scope);
}

namespace {

ScrollTimeline* ComputeScrollFunctionTimeline(
    Element* element,
    const StyleTimeline::ScrollData& scroll_data,
    AnimationTimeline* existing_timeline) {
  Document& document = element->GetDocument();
  UseCounter::Count(element->GetDocument(),
                    WebFeature::kScrollFunctionTimeline);
  CSSScrollTimelineOptions options(document, scroll_data.GetScroller(),
                                   /* reference_element */ element,
                                   scroll_data.GetAxis(),
                                   &element->GetTreeScope());
  if (auto* scroll_timeline = DynamicTo<ScrollTimeline>(existing_timeline);
      scroll_timeline && TimelineMatches(*scroll_timeline, options)) {
    return scroll_timeline;
  }
  // TODO(crbug.com/1356482): Cache/re-use timelines created from scroll().
  return MakeGarbageCollected<ScrollTimeline>(&document, options.reference_type,
                                              options.reference_element,
                                              options.axis, options.tree_scope);
}

AnimationTimeline* ComputeViewFunctionTimeline(
    Element* element,
    const StyleTimeline::ViewData& view_data,
    AnimationTimeline* existing_timeline) {
  UseCounter::Count(element->GetDocument(), WebFeature::kViewFunctionTimeline);
  TimelineAxis axis = view_data.GetAxis();
  const TimelineInset& inset = view_data.GetInset();
  CSSViewTimelineOptions options(element, axis, inset,
                                 &element->GetTreeScope());

  if (auto* view_timeline = DynamicTo<ViewTimeline>(existing_timeline);
      view_timeline && TimelineMatches(*view_timeline, options)) {
    return view_timeline;
  }

  ViewTimeline* new_timeline = MakeGarbageCollected<ViewTimeline>(
      &element->GetDocument(), options.subject, options.axis, options.inset,
      options.tree_scope);
  return new_timeline;
}

}  // namespace

AnimationTimeline* CSSAnimations::ComputeTimeline(
    Element* element,
    const StyleTimeline& style_timeline,
    const CSSAnimationUpdate& update,
    AnimationTimeline* existing_timeline) {
  Document& document = element->GetDocument();
  if (style_timeline.IsKeyword()) {
    if (style_timeline.GetKeyword() == CSSValueID::kAuto)
      return &document.Timeline();
    DCHECK_EQ(style_timeline.GetKeyword(), CSSValueID::kNone);
    return nullptr;
  }
  if (style_timeline.IsName()) {
    return FindAncestorTimeline(style_timeline.GetScopedName(), element,
                                &update);
  }
  if (style_timeline.IsView()) {
    return ComputeViewFunctionTimeline(element, style_timeline.GetView(),
                                       existing_timeline);
  }
  DCHECK(style_timeline.IsScroll());
  return ComputeScrollFunctionTimeline(element, style_timeline.GetScroll(),
                                       existing_timeline);
}

bool TimelineTriggerBoundariesMatch(
    const TimelineTrigger::RangeBoundary* existing_boundary,
    const TimelineTrigger::RangeBoundary* new_boundary) {
  if (existing_boundary->IsString()) {
    return new_boundary->IsString() &&
           new_boundary->GetAsString() == existing_boundary->GetAsString();
  }

  if (new_boundary->IsString()) {
    return false;
  }

  TimelineRangeOffset* existing_range_offset =
      existing_boundary->GetAsTimelineRangeOffset();
  TimelineRangeOffset* new_range_offset =
      new_boundary->GetAsTimelineRangeOffset();

  // Must have same range name.
  if (existing_range_offset->rangeName().AsEnum() !=
      new_range_offset->rangeName().AsEnum()) {
    return false;
  }

  // Must have same range offset.
  if (existing_range_offset->offset() && new_range_offset->offset()) {
    return existing_range_offset->offset()->Equals(*new_range_offset->offset());
  }

  return !existing_range_offset->offset() && !new_range_offset->offset();
}

bool TimelineTriggerRangeBoundariesUnchanged(
    TimelineTrigger* const trigger,
    TimelineTrigger::RangeBoundary* new_activation_range_start,
    const TimelineTrigger::RangeBoundary* new_activation_range_end,
    const TimelineTrigger::RangeBoundary* new_active_range_start,
    const TimelineTrigger::RangeBoundary* new_active_range_end) {
  DCHECK(trigger);
  return TimelineTriggerBoundariesMatch(trigger->ActivationRangeStart(),
                                        new_activation_range_start) &&
         TimelineTriggerBoundariesMatch(trigger->ActivationRangeEnd(),
                                        new_activation_range_end) &&
         TimelineTriggerBoundariesMatch(trigger->ActiveRangeStart(),
                                        new_active_range_start) &&
         TimelineTriggerBoundariesMatch(trigger->ActiveRangeEnd(),
                                        new_active_range_end);
}

namespace {

// Holds the range boundaries declared by the timeline-trigger at |index| in
// |data|, for comparing an existing trigger with its CSS declaration (and for
// creating a replacement trigger when they differ).
struct TimelineTriggerBoundaries {
  STACK_ALLOCATED();

 public:
  TimelineTriggerBoundaries(const CSSAnimationData& data,
                            wtf_size_t index,
                            float zoom)
      : activation_start(Animation::ToRangeBoundary(
            CSSAnimationData::GetRepeated(
                data.TimelineTriggerActivationRangeStartList(),
                index),
            zoom)),
        activation_end(Animation::ToRangeBoundary(
            CSSAnimationData::GetRepeated(
                data.TimelineTriggerActivationRangeEndList(),
                index),
            zoom)),
        active_start(Animation::ToRangeBoundary(
            CSSAnimationData::GetRepeated(
                data.TimelineTriggerActiveRangeStartList(),
                index),
            zoom)),
        active_end(Animation::ToRangeBoundary(
            CSSAnimationData::GetRepeated(
                data.TimelineTriggerActiveRangeEndList(),
                index),
            zoom)) {}

  Animation::RangeBoundary* activation_start;
  Animation::RangeBoundary* activation_end;
  Animation::RangeBoundary* active_start;
  Animation::RangeBoundary* active_end;
};

// Returns true if |trigger| uses |timeline| and |boundaries|, i.e. it still
// matches its CSS declaration.
bool TimelineTriggerMatches(TimelineTrigger& trigger,
                            AnimationTimeline* timeline,
                            const TimelineTriggerBoundaries& boundaries) {
  return trigger.GetTimelineInternal() == timeline &&
         TimelineTriggerRangeBoundariesUnchanged(
             &trigger, boundaries.activation_start, boundaries.activation_end,
             boundaries.active_start, boundaries.active_end);
}

}  // namespace

// TODO(crbug.com/473568234): This function constructs only a single
// TimelineTriggerRange for a TimelineTrigger object. When we support multiple
// timelines, it should construct more than one TimelineTriggerRange.
TimelineTrigger* CSSAnimations::ComputeTimelineTrigger(
    const CSSAnimationData* data,
    wtf_size_t animation_index,
    const CSSAnimationUpdate& update,
    float zoom,
    Element* element,
    TimelineTrigger* existing_trigger) {
  AnimationTimeline* existing_timeline =
      (existing_trigger ? existing_trigger->GetTimelineInternal() : nullptr);
  AnimationTimeline* new_timeline =
      ComputeTimeline(element, data->GetTimelineTriggerSource(animation_index),
                      update, existing_timeline);
  TimelineTriggerBoundaries boundaries(*data, animation_index, zoom);

  if (existing_trigger &&
      TimelineTriggerMatches(*existing_trigger, new_timeline, boundaries)) {
    return existing_trigger;
  }

  TimelineTriggerRange* range = MakeGarbageCollected<TimelineTriggerRange>(
      new_timeline, boundaries.activation_start, boundaries.activation_end,
      boundaries.active_start, boundaries.active_end);

  HeapVector<Member<TimelineTriggerRange>> ranges;
  ranges.push_back(range);

  TimelineTriggerRangeList* range_list =
      MakeGarbageCollected<TimelineTriggerRangeList>(ranges);

  return MakeGarbageCollected<TimelineTrigger>(range_list);
}

// static
void CSSAnimations::CalculateNamedTriggerUpdate(
    CSSAnimationUpdate& update,
    Element& animating_element,
    const ComputedStyleBuilder& style_builder) {
  // Check for declared names that don't have a matching existing trigger.
  const CSSAnimationData* data = style_builder.Animations();
  if (data) {
    const HeapVector<Member<const ScopedCSSName>>& names =
        data->TimelineTriggerNameList();
    for (wtf_size_t i = 0; i < names.size(); i++) {
      if (!names[i]) {
        continue;
      }
      auto* trigger =
          DynamicTo<TimelineTrigger>(animating_element.NamedTrigger(names[i]));
      if (trigger &&
          TimelineTriggerMatches(
              *trigger,
              ComputeTimeline(&animating_element,
                              data->GetTimelineTriggerSource(i), update,
                              trigger->GetTimelineInternal()),
              TimelineTriggerBoundaries(*data, i,
                                        style_builder.EffectiveZoom()))) {
        continue;
      }
      update.SetNeedsNamedTriggerUpdate();
      return;
    }
  }

  // Check for existing triggers that no longer match a declared name.
  if (const NamedAnimationTriggerMap* existing_triggers =
          animating_element.NamedTriggers()) {
    if (!existing_triggers->empty() && !data) {
      update.SetNeedsNamedTriggerUpdate();
      return;
    }
    for (const auto& entry : *existing_triggers) {
      if (std::ranges::none_of(data->TimelineTriggerNameList(),
                               [&](const Member<const ScopedCSSName>& name) {
                                 return base::ValuesEquivalent(name, entry.key);
                               })) {
        update.SetNeedsNamedTriggerUpdate();
        return;
      }
    }
  }
}

CSSAnimations::CSSAnimations() = default;

namespace {

const KeyframeEffectModelBase* GetKeyframeEffectModelBase(
    const AnimationEffect* effect) {
  if (!effect)
    return nullptr;
  const EffectModel* model = nullptr;
  if (auto* keyframe_effect = DynamicTo<KeyframeEffect>(effect))
    model = keyframe_effect->Model();
  else if (auto* inert_effect = DynamicTo<InertEffect>(effect))
    model = inert_effect->Model();
  if (!model || !model->IsKeyframeEffectModel())
    return nullptr;
  return To<KeyframeEffectModelBase>(model);
}

bool ComputedValuesEqual(const PropertyHandle& property,
                         const ComputedStyle& a,
                         const ComputedStyle& b) {
  // If zoom hasn't changed, compare internal values (stored with zoom applied)
  // for speed. Custom properties are never zoomed so they are checked here too.
  if (a.EffectiveZoom() == b.EffectiveZoom() ||
      property.IsCSSCustomProperty()) {
    return CSSPropertyEquality::PropertiesEqual(property, a, b);
  }

  // If zoom has changed, we must construct and compare the unzoomed
  // computed values.
  if (property.GetCSSProperty().PropertyID() == CSSPropertyID::kTransform) {
    // Transform lists require special handling in this case to deal with
    // layout-dependent interpolation which does not yet have a CSSValue.
    return a.Transform().Zoom(1 / a.EffectiveZoom()) ==
           b.Transform().Zoom(1 / b.EffectiveZoom());
  } else {
    const CSSValue* a_val =
        ComputedStyleUtils::ComputedPropertyValue(property.GetCSSProperty(), a);
    const CSSValue* b_val =
        ComputedStyleUtils::ComputedPropertyValue(property.GetCSSProperty(), b);
    // Computed values can be null if not able to parse.
    if (a_val && b_val)
      return *a_val == *b_val;
    // Fallback to the zoom-unaware comparator if either value could not be
    // parsed.
    return CSSPropertyEquality::PropertiesEqual(property, a, b);
  }
}

// Same as `ComputedValuesEqual`, but correctly handles unregistered custom
// properties. For unregistered custom properties, `GetVariableValue` always
// returns nullptr, so equality must be determined by comparing the raw token
// data returned by `GetVariableData`.
bool ComputedTransitionValuesEqual(const PropertyHandle& property,
                                   bool is_unregistered_custom_property,
                                   const ComputedStyle& a,
                                   const ComputedStyle& b) {
  if (is_unregistered_custom_property) {
    const AtomicString& name = property.CustomPropertyName();
    return base::ValuesEquivalent(a.GetVariableData(name),
                                  b.GetVariableData(name));
  }
  return ComputedValuesEqual(property, a, b);
}

}  // namespace

void CSSAnimations::CalculateCompositorAnimationUpdate(
    CSSAnimationUpdate& update,
    Element& animating_element,
    Element& element,
    const ComputedStyle& style,
    const ComputedStyle* old_style,
    const ComputedStyle* parent_style,
    bool was_viewport_resized,
    bool force_update) {
  ElementAnimations* element_animations =
      animating_element.GetElementAnimations();

  // If the change in style is only due to the Blink-side animation update, we
  // do not need to update the compositor-side animations. The compositor is
  // already changing the same properties and as such this update would provide
  // no new information.
  if (!element_animations || element_animations->IsAnimationStyleChange()) {
    return;
  }

  if (!old_style || old_style->IsEnsuredInDisplayNone() ||
      (!old_style->HasCurrentCompositableAnimation() &&
       !element_animations->HasCompositedPaintWorkletAnimation())) {
    return;
  }

  bool transform_zoom_changed =
      (old_style->HasCurrentTranslateAnimation() ||
       old_style->HasCurrentTransformAnimation()) &&
      old_style->EffectiveZoom() != style.EffectiveZoom();

  const auto& snapshot = [&](AnimationEffect* effect) {
    const KeyframeEffectModelBase* keyframe_effect =
        GetKeyframeEffectModelBase(effect);
    if (!keyframe_effect)
      return false;

    if (force_update ||
        ((transform_zoom_changed || was_viewport_resized) &&
         (keyframe_effect->Affects(PropertyHandle(GetCSSPropertyTransform())) ||
          keyframe_effect->Affects(PropertyHandle(GetCSSPropertyTranslate())))))
      keyframe_effect->InvalidateCompositorKeyframesSnapshot();

    if (keyframe_effect->SnapshotAllCompositorKeyframesIfNecessary(
            element, style, parent_style)) {
      return true;
    } else if (keyframe_effect->HasSyntheticKeyframes() &&
               keyframe_effect->SnapshotNeutralCompositorKeyframes(
                   element, *old_style, style, parent_style)) {
      return true;
    }
    return false;
  };

  Animation::DeferredCompositingReasons deferred_compositing_reasons = 0;
  for (auto& entry : element_animations->Animations()) {
    Animation& animation = *entry.key;
    if (snapshot(animation.effect())) {
      update.UpdateCompositorKeyframes(&animation);
    }
    deferred_compositing_reasons |= animation.GetDeferredCompositingReasons();
  }

  if (deferred_compositing_reasons !=
      Animation::DeferredCompositingProperty::kNoPaintWorklet) {
    element_animations->RecalcCompositedStatusForKeyframeChange(
        animating_element, style, deferred_compositing_reasons, force_update);
  }

  for (auto& entry : element_animations->GetWorkletAnimations()) {
    WorkletAnimationBase& animation = *entry;
    if (snapshot(animation.GetEffect()))
      animation.InvalidateCompositingState();
  }
}

void CSSAnimations::CalculateTimelineUpdate(
    CSSAnimationUpdate& update,
    Element& animating_element,
    const ComputedStyleBuilder& style_builder) {
  CalculateScrollTimelineUpdate(update, animating_element, style_builder);
  CalculateViewTimelineUpdate(update, animating_element, style_builder);
  CalculateDeferredTimelineMapUpdate(update, animating_element, style_builder);
  CalculateTimelineAttachmentUpdate(update, animating_element);
}

void CSSAnimations::CalculateAnimationUpdate(
    CSSAnimationUpdate& update,
    Element& animating_element,
    Element& element,
    const ComputedStyleBuilder& style_builder,
    const ComputedStyle* old_style,
    const ComputedStyle* parent_style,
    StyleResolver* resolver,
    bool can_trigger_animations) {
  ElementAnimations* element_animations =
      animating_element.GetElementAnimations();

  bool is_animation_style_change =
      !can_trigger_animations ||
      (element_animations && element_animations->IsAnimationStyleChange());

#if !DCHECK_IS_ON()
  // If we're in an animation style change, no animations can have started, been
  // cancelled or changed play state. When DCHECK is enabled, we verify this
  // optimization.
  if (is_animation_style_change) {
    CalculateAnimationActiveInterpolations(update, animating_element);
    return;
  }
#endif

  const WritingDirectionMode writing_direction =
      style_builder.GetWritingDirection();

  // Rebuild the keyframe model for a CSS animation if it may have been
  // invalidated by a change to the text direction or writing mode.
  bool logical_property_mapping_change =
      !old_style || old_style->GetWritingDirection() != writing_direction;

  if (logical_property_mapping_change && element_animations) {
    // Update computed keyframes for any running animations that depend on
    // logical properties.
    for (auto& entry : element_animations->Animations()) {
      Animation* animation = entry.key;
      if (auto* keyframe_effect =
              DynamicTo<KeyframeEffect>(animation->effect())) {
        keyframe_effect->SetLogicalPropertyResolutionContext(writing_direction);
        animation->UpdateIfNecessary();
      }
    }
  }

  const CSSAnimationData* animation_data = style_builder.Animations();
  const CSSAnimations* css_animations =
      element_animations ? &element_animations->CssAnimations() : nullptr;

  Vector<bool> cancel_running_animation_flags(
      css_animations ? css_animations->running_animations_.size() : 0);
  for (bool& flag : cancel_running_animation_flags)
    flag = true;

  if (animation_data &&
      (style_builder.Display() != EDisplay::kNone ||
       (old_style && old_style->Display() != EDisplay::kNone))) {
    const HeapVector<Member<const ScopedCSSName>>& name_list =
        animation_data->NameList();
    for (wtf_size_t i = 0; i < name_list.size(); ++i) {
      const ScopedCSSName* scoped_name = name_list[i];
      if (!scoped_name) {
        continue;
      }
      const AtomicString& name = scoped_name->GetName();
      const TreeScope* name_tree_scope = scoped_name->GetTreeScope();

      // Find n where this is the nth occurrence of this animation name.
      wtf_size_t name_index = 0;
      for (wtf_size_t j = 0; j < i; j++) {
        if (name_list[j] && name_list[j]->GetName() == name) {
          name_index++;
        }
      }

      const bool is_paused =
          CSSTimingData::GetRepeated(animation_data->PlayStateList(), i) ==
          EAnimPlayState::kPaused;

      Timing timing = animation_data->ConvertToTiming(i);
      // We need to copy timing to a second object for cases where the original
      // is modified and we still need original values.
      Timing specified_timing = timing;
      scoped_refptr<TimingFunction> keyframe_timing_function =
          timing.timing_function;
      timing.timing_function = Timing().timing_function;

      StyleRuleKeyframes* keyframes_rule =
          resolver
              ->FindKeyframesRule(&element, &animating_element, name,
                                  name_tree_scope)
              .rule;
      if (!keyframes_rule)
        continue;  // Cancel the animation if there's no style rule for it.

      const StyleTimeline& style_timeline = animation_data->GetTimeline(i);

      const std::optional<TimelineOffset>& range_start =
          animation_data->GetRepeated(animation_data->RangeStartList(), i);
      const std::optional<TimelineOffset>& range_end =
          animation_data->GetRepeated(animation_data->RangeEndList(), i);
      const EffectModel::CompositeOperation composite =
          animation_data->GetComposition(i);

      const RunningAnimation* existing_animation = nullptr;
      wtf_size_t existing_animation_index = 0;

      if (css_animations) {
        for (wtf_size_t j = 0; j < css_animations->running_animations_.size();
             j++) {
          const RunningAnimation& running_animation =
              *css_animations->running_animations_[j];
          if (running_animation.name == name &&
              running_animation.name_index == name_index) {
            existing_animation = &running_animation;
            existing_animation_index = j;
            break;
          }
        }
      }

      if (existing_animation) {
        cancel_running_animation_flags[existing_animation_index] = false;
        CSSAnimation* animation =
            DynamicTo<CSSAnimation>(existing_animation->animation.Get());
        animation->SetAnimationIndex(i);
        const bool was_paused =
            CSSTimingData::GetRepeated(existing_animation->play_state_list,
                                       i) == EAnimPlayState::kPaused;

        // Explicit calls to web-animation play controls override changes to
        // play state via the animation-play-state style. Ensure that the new
        // play state based on animation-play-state differs from the current
        // play state and that the change is not blocked by a sticky state.
        bool toggle_pause_state = false;
        bool will_be_playing = false;
        const V8AnimationPlayState::Enum play_state =
            animation->CalculateAnimationPlayState();
        if (is_paused != was_paused && !animation->GetIgnoreCSSPlayState()) {
          switch (play_state) {
            case V8AnimationPlayState::Enum::kIdle:
              break;

            case V8AnimationPlayState::Enum::kPaused:
              toggle_pause_state = !is_paused;
              will_be_playing = !is_paused;
              break;

            case V8AnimationPlayState::Enum::kRunning:
            case V8AnimationPlayState::Enum::kFinished:
              toggle_pause_state = is_paused;
              will_be_playing = !is_paused;
              break;

            default:
              // kUnset and kPending.
              NOTREACHED();
          }
        } else if (!animation->GetIgnoreCSSPlayState()) {
          will_be_playing =
              !is_paused && play_state != V8AnimationPlayState::Enum::kIdle;
        } else {
          will_be_playing =
              (play_state == V8AnimationPlayState::Enum::kRunning) ||
              (play_state == V8AnimationPlayState::Enum::kFinished);
        }

        AnimationTimeline* timeline = existing_animation->Timeline();
        if (!is_animation_style_change && !animation->GetIgnoreCSSTimeline()) {
          timeline = ComputeTimeline(&animating_element, style_timeline, update,
                                     existing_animation->Timeline());
        }

        bool range_changed =
            ((range_start != existing_animation->RangeStart()) &&
             !animation->GetIgnoreCSSRangeStart()) ||
            ((range_end != existing_animation->RangeEnd()) &&
             !animation->GetIgnoreCSSRangeEnd());

        const Member<const StyleTriggerAttachmentVector>
            existing_trigger_attachments = animation->GetTriggerAttachments();
        Member<const StyleTriggerAttachmentVector> trigger_attachments;
        if (RuntimeEnabledFeatures::AnimationTriggerEnabled() &&
            !animation->GetIgnoreCSSTrigger()) {
          trigger_attachments = animation_data->GetTriggerAttachments(i);
        }
        DCHECK(!trigger_attachments || !trigger_attachments->empty());
        if (keyframes_rule != existing_animation->style_rule ||
            keyframes_rule->Version() !=
                existing_animation->style_rule_version ||
            existing_animation->specified_timing != specified_timing ||
            is_paused != was_paused || logical_property_mapping_change ||
            timeline != existing_animation->Timeline() || range_changed ||
            !TriggerAttachmentsEqual(trigger_attachments,
                                     existing_trigger_attachments)) {
          DCHECK(!is_animation_style_change);

          CSSAnimationProxy animation_proxy(timeline, trigger_attachments,
                                            animation, !will_be_playing,
                                            range_start, range_end, timing);
          update.UpdateAnimation(
              existing_animation_index, animation,
              *MakeGarbageCollected<InertEffect>(
                  CreateKeyframeEffectModel(
                      resolver, element, animating_element, writing_direction,
                      parent_style, name, keyframe_timing_function.get(),
                      composite, i, name_tree_scope),
                  timing, animation_proxy),
              specified_timing, keyframes_rule, timeline,
              animation_data->PlayStateList(), range_start, range_end,
              trigger_attachments);
          if (toggle_pause_state)
            update.ToggleAnimationIndexPaused(existing_animation_index);
        }
      } else if (style_builder.Display() != EDisplay::kNone ||
                 (old_style &&
                  old_style->GetBaseComputedStyleOrThis()->Display() !=
                      EDisplay::kNone)) {
        DCHECK(!is_animation_style_change);
        AnimationTimeline* timeline =
            ComputeTimeline(&animating_element, style_timeline, update,
                            /* existing_timeline */ nullptr);
        const Member<const StyleTriggerAttachmentVector> trigger_attachments =
            RuntimeEnabledFeatures::AnimationTriggerEnabled()
                ? animation_data->GetTriggerAttachments(i)
                : nullptr;
        DCHECK(!trigger_attachments || !trigger_attachments->empty());
        CSSAnimationProxy animation_proxy(timeline, trigger_attachments,
                                          /* animation */ nullptr, is_paused,
                                          range_start, range_end, timing);
        update.StartAnimation(
            name, name_index, i,
            *MakeGarbageCollected<InertEffect>(
                CreateKeyframeEffectModel(resolver, element, animating_element,
                                          writing_direction, parent_style, name,
                                          keyframe_timing_function.get(),
                                          composite, i, name_tree_scope),
                timing, animation_proxy),
            specified_timing, keyframes_rule, timeline,
            animation_data->PlayStateList(), range_start, range_end,
            trigger_attachments);
      }
    }
  }

  for (wtf_size_t i = 0; i < cancel_running_animation_flags.size(); i++) {
    if (cancel_running_animation_flags[i]) {
      DCHECK(css_animations && !is_animation_style_change);
      update.CancelAnimation(
          i, *css_animations->running_animations_[i]->animation);
    }
  }

  CalculateAnimationActiveInterpolations(update, animating_element);
}

AnimationEffect::EventDelegate* CSSAnimations::CreateEventDelegate(
    Element* element,
    const PropertyHandle& property_handle,
    const AnimationEffect::EventDelegate* old_event_delegate) {
  const CSSAnimations::TransitionEventDelegate* old_transition_delegate =
      DynamicTo<CSSAnimations::TransitionEventDelegate>(old_event_delegate);
  Timing::Phase previous_phase =
      old_transition_delegate ? old_transition_delegate->getPreviousPhase()
                              : Timing::kPhaseNone;
  return MakeGarbageCollected<TransitionEventDelegate>(element, property_handle,
                                                       previous_phase);
}

AnimationEffect::EventDelegate* CSSAnimations::CreateEventDelegate(
    Element* element,
    const AtomicString& animation_name,
    const AnimationEffect::EventDelegate* old_event_delegate) {
  const CSSAnimations::AnimationEventDelegate* old_animation_delegate =
      DynamicTo<CSSAnimations::AnimationEventDelegate>(old_event_delegate);
  Timing::Phase previous_phase =
      old_animation_delegate ? old_animation_delegate->getPreviousPhase()
                             : Timing::kPhaseNone;
  std::optional<double> previous_iteration =
      old_animation_delegate ? old_animation_delegate->getPreviousIteration()
                             : std::nullopt;
  return MakeGarbageCollected<AnimationEventDelegate>(
      element, animation_name, previous_phase, previous_iteration);
}

void CSSAnimations::SnapshotCompositorKeyframes(
    Element& element,
    CSSAnimationUpdate& update,
    const ComputedStyle& style,
    const ComputedStyle* parent_style) {
  const auto& snapshot = [&element, &style,
                          parent_style](const AnimationEffect* effect) {
    const KeyframeEffectModelBase* keyframe_effect =
        GetKeyframeEffectModelBase(effect);
    if (keyframe_effect) {
      keyframe_effect->SnapshotAllCompositorKeyframesIfNecessary(element, style,
                                                                 parent_style);
    }
  };

  ElementAnimations* element_animations = element.GetElementAnimations();
  if (element_animations) {
    for (auto& entry : element_animations->Animations())
      snapshot(entry.key->effect());
  }

  for (const auto& new_animation : update.NewAnimations())
    snapshot(new_animation.effect.Get());

  for (const auto& updated_animation : update.AnimationsWithUpdates())
    snapshot(updated_animation.effect.Get());

  for (const auto& new_transition : update.NewTransitions())
    snapshot(new_transition.value->effect.Get());
}

namespace {

bool AffectsBackgroundColor(const AnimationEffect& effect) {
  return effect.Affects(PropertyHandle(GetCSSPropertyBackgroundColor()));
}

bool HasAnimationTrigger(size_t animation_index,
                         ComputedStyleBuilder& builder) {
  CSSAnimationData* data = builder.Animations();
  return data && animation_index < data->NameList().size() &&
         data->GetTriggerAttachments(animation_index);
}

// Returns true if the backdrop-filter value of `effect` may change, i.e. if the
// animation needs a composited backdrop-filter effect. An animation whose value
// can't change, such as the view transition group animation from the old
// element's `none` value to the underlying `none` value, doesn't need one,
// which would require render surfaces for the animating element and for its
// backdrop root. This uses the same static property check as
// CompositorAnimations, which only animates dynamic properties on the
// compositor.
bool BackdropFilterMayChange(const AnimationEffect& effect,
                             const ComputedStyleBuilder& builder) {
  if (!RuntimeEnabledFeatures::
          SkipCompositingStaticBackdropFilterAnimationEnabled()) {
    return true;
  }
  const KeyframeEffectModelBase* model = GetKeyframeEffectModelBase(&effect);
  // The base style is set by StyleResolver::ApplyAnimatedStyle() before the
  // animation flags are updated, and it's kept in the resulting computed style,
  // so CompositorAnimations checks against the same base style.
  const ComputedStyle* base_style = builder.GetBaseComputedStyle();
  if (!model || !base_style) {
    return true;
  }
  return model->IsDynamicProperty(
      PropertyHandle(GetCSSPropertyBackdropFilter()), *base_style);
}

void UpdateAnimationFlagsForEffect(const AnimationEffect& effect,
                                   const CascadeFilter& filter,
                                   ComputedStyleBuilder& builder) {
  auto affects = [&](const CSSProperty& property) {
    return filter.Accepts(property) && effect.Affects(PropertyHandle(property));
  };
  if (affects(GetCSSPropertyOpacity()))
    builder.SetHasCurrentOpacityAnimation(true);
  bool affects_transform = false;
  if (affects(GetCSSPropertyTransform())) {
    builder.SetHasCurrentTransformAnimation(true);
    affects_transform = true;
  }
  if (affects(GetCSSPropertyRotate())) {
    builder.SetHasCurrentRotateAnimation(true);
    affects_transform = true;
  }
  if (affects(GetCSSPropertyScale())) {
    builder.SetHasCurrentScaleAnimation(true);
    affects_transform = true;
  }
  if (affects(GetCSSPropertyTranslate())) {
    builder.SetHasCurrentTranslateAnimation(true);
    affects_transform = true;
  }
  if (affects_transform &&
      !builder.HasCurrentNonAxisAlignedTransformAnimation() &&
      RuntimeEnabledFeatures::
          TrackTransformAnimationAxisAlignmentInStyleEnabled()) {
    const KeyframeEffectModelBase* model = GetKeyframeEffectModelBase(&effect);
    if (!model || !model->PreservesTransformAxisAlignment()) {
      builder.SetHasCurrentNonAxisAlignedTransformAnimation(true);
    }
  }
  if (affects(GetCSSPropertyFilter()))
    builder.SetHasCurrentFilterAnimation(true);
  if (affects(GetCSSPropertyBackdropFilter())) {
    builder.SetHasCurrentBackdropFilterAnimation(true);
    if (BackdropFilterMayChange(effect, builder)) {
      builder.SetHasCurrentDynamicBackdropFilterAnimation(true);
    }
  }
  if (affects(GetCSSPropertyClipPath())) {
    builder.SetHasCurrentClipPathAnimation(true);
  }
  if (filter.Accepts(GetCSSPropertyBackgroundColor()) &&
      AffectsBackgroundColor(effect))
    builder.SetHasCurrentBackgroundColorAnimation(true);
}

// Called for animations that are newly created or updated.
void UpdateAnimationFlagsForInertEffect(
    const InertEffect& effect,
    const CascadeFilter& filter,
    ComputedStyleBuilder& builder,
    std::optional<size_t> animation_index = std::nullopt) {
  bool has_triggers = RuntimeEnabledFeatures::AnimationTriggerEnabled() &&
                      animation_index.has_value() &&
                      HasAnimationTrigger(*animation_index, builder);

  if (!effect.IsCurrent() && !has_triggers) {
    // If the animation has triggers, the triggers will eventually make it
    // current. Ensure that we create the necessary property nodes.
    return;
  }

  UpdateAnimationFlagsForEffect(effect, filter, builder);
}

bool AnimationHasTriggers(const Animation& animation,
                          ComputedStyleBuilder& builder) {
  if (!RuntimeEnabledFeatures::AnimationTriggerEnabled()) {
    return false;
  }
  const CSSAnimation* css_animation = DynamicTo<CSSAnimation>(&animation);
  return css_animation &&
         HasAnimationTrigger(css_animation->AnimationIndex(), builder);
}

// Called for existing animations that are not modified in this update.
void UpdateAnimationFlagsForAnimation(const Animation& animation,
                                      const CascadeFilter& filter,
                                      ComputedStyleBuilder& builder) {
  const AnimationEffect& effect = *animation.effect();
  if (!effect.IsCurrent() && !effect.IsInEffect() &&
      !AnimationHasTriggers(animation, builder)) {
    return;
  }

  UpdateAnimationFlagsForEffect(effect, filter, builder);
}

// Records this element as the source of tracked properties animated on it.
// Mirrors the cascade: transitions beat everything, animations lose to
// !important.
void UpdateAnimatedSources(const CSSAnimationUpdate& update,
                           Element& animating_element,
                           ComputedStyleBuilder& builder) {
  // Set by ApplyAnimatedStyle() before interpolations are applied.
  const StyleBaseData* base_data = builder.BaseData();
  const CSSBitset* important_set =
      base_data ? base_data->GetBaseImportantSet() : nullptr;
  for (const auto& entry : update.ActiveInterpolationsForAnimations()) {
    const CSSPropertyID id = entry.key.GetCSSProperty().PropertyID();
    if (important_set && important_set->Has(id)) {
      continue;
    }
    builder.SetAnimatedSource(id, animating_element);
  }
  // Transitions replace the value outright, so they override the above.
  for (const auto& entry : update.ActiveInterpolationsForTransitions()) {
    builder.SetAnimatedSource(entry.key.GetCSSProperty().PropertyID(),
                              animating_element);
  }
}

}  // namespace

void CSSAnimations::UpdateAnimationFlags(Element& animating_element,
                                         CSSAnimationUpdate& update,
                                         ComputedStyleBuilder& builder) {
  const CascadeFilter filter = animating_element.GetCascadeFilter();
  for (const auto& new_animation : update.NewAnimations()) {
    UpdateAnimationFlagsForInertEffect(*new_animation.effect, filter, builder,
                                       new_animation.name_index);
  }

  for (const auto& updated_animation : update.AnimationsWithUpdates()) {
    if (RuntimeEnabledFeatures::
            TrackTransformAnimationAxisAlignmentInStyleEnabled()) {
      if (auto* existing_effect =
              DynamicTo<KeyframeEffect>(updated_animation.animation->effect());
          existing_effect &&
          (existing_effect->GetIgnoreCSSKeyframes() ||
           existing_effect->SpecifiedTiming().HasTimingOverrides())) {
        // When setKeyframes() or updateTiming() detached keyframes or timing
        // from CSS updates, the CSS InertEffect may disagree with the effect
        // MaybeApplyPendingUpdate() will preserve. Evaluate flags against the
        // effective keyframes whenever either timing is current/in-effect.
        if (existing_effect->EffectTarget() == &animating_element &&
            (updated_animation.effect->IsCurrent() ||
             existing_effect->IsCurrent() || existing_effect->IsInEffect() ||
             AnimationHasTriggers(*updated_animation.animation, builder))) {
          const AnimationEffect& effective_effect =
              existing_effect->GetIgnoreCSSKeyframes()
                  ? static_cast<const AnimationEffect&>(*existing_effect)
                  : static_cast<const AnimationEffect&>(
                        *updated_animation.effect);
          UpdateAnimationFlagsForEffect(effective_effect, filter, builder);
        }
        continue;
      }
    }
    UpdateAnimationFlagsForInertEffect(*updated_animation.effect, filter,
                                       builder);
  }

  for (const auto& entry : update.NewTransitions())
    UpdateAnimationFlagsForInertEffect(*entry.value->effect, filter, builder);

  if (auto* element_animations = animating_element.GetElementAnimations()) {
    HeapHashSet<Member<const Animation>> cancelled_transitions =
        CreateCancelledTransitionsSet(element_animations, update);
    const HeapHashSet<Member<const Animation>>& suppressed_animations =
        update.SuppressedAnimations();

    auto is_suppressed = [&cancelled_transitions, &suppressed_animations](
                             const Animation& animation) -> bool {
      return suppressed_animations.Contains(&animation) ||
             cancelled_transitions.Contains(&animation);
    };

    for (auto& entry : element_animations->Animations()) {
      if (!is_suppressed(*entry.key))
        UpdateAnimationFlagsForAnimation(*entry.key, filter, builder);
    }

    for (auto& entry : element_animations->GetWorkletAnimations()) {
      // TODO(majidvp): we should check the effect's phase before updating the
      // style once the timing of effect is ready to use.
      // https://crbug.com/814851.
      UpdateAnimationFlagsForEffect(*entry->GetEffect(), filter, builder);
    }

    EffectStack& effect_stack = element_animations->GetEffectStack();

    if (builder.HasCurrentOpacityAnimation()) {
      builder.SetIsRunningOpacityAnimationOnCompositor(
          effect_stack.HasActiveAnimationsOnCompositor(
              PropertyHandle(GetCSSPropertyOpacity())));
    }
    if (builder.HasCurrentTransformAnimation()) {
      builder.SetIsRunningTransformAnimationOnCompositor(
          effect_stack.HasActiveAnimationsOnCompositor(
              PropertyHandle(GetCSSPropertyTransform())));
    }
    if (builder.HasCurrentScaleAnimation()) {
      builder.SetIsRunningScaleAnimationOnCompositor(
          effect_stack.HasActiveAnimationsOnCompositor(
              PropertyHandle(GetCSSPropertyScale())));
    }
    if (builder.HasCurrentRotateAnimation()) {
      builder.SetIsRunningRotateAnimationOnCompositor(
          effect_stack.HasActiveAnimationsOnCompositor(
              PropertyHandle(GetCSSPropertyRotate())));
    }
    if (builder.HasCurrentTranslateAnimation()) {
      builder.SetIsRunningTranslateAnimationOnCompositor(
          effect_stack.HasActiveAnimationsOnCompositor(
              PropertyHandle(GetCSSPropertyTranslate())));
    }
    if (builder.HasCurrentFilterAnimation()) {
      builder.SetIsRunningFilterAnimationOnCompositor(
          effect_stack.HasActiveAnimationsOnCompositor(
              PropertyHandle(GetCSSPropertyFilter())));
    }
    if (builder.HasCurrentBackdropFilterAnimation()) {
      builder.SetIsRunningBackdropFilterAnimationOnCompositor(
          effect_stack.HasActiveAnimationsOnCompositor(
              PropertyHandle(GetCSSPropertyBackdropFilter())));
    }
  }

  if (RuntimeEnabledFeatures::TrackAnimatedSourcesEnabled()) {
    // TODO(freedebreuil): Investigate whether filter should be passed in here
    // as well.
    UpdateAnimatedSources(update, animating_element, builder);
  }
}

void CSSAnimations::MaybeApplyPendingUpdate(Element* element) {
  previous_active_interpolations_for_animations_.clear();
  if (pending_update_.IsEmpty()) {
    return;
  }

  previous_active_interpolations_for_animations_.swap(
      pending_update_.ActiveInterpolationsForAnimations());

  if (!pending_update_.HasUpdates()) {
    ClearPendingUpdate();
    return;
  }

  for (auto [name, value] : pending_update_.ChangedScrollTimelines()) {
    timeline_data_.SetScrollTimeline(name, value.Get());
  }
  for (auto [name, value] : pending_update_.ChangedViewTimelines()) {
    timeline_data_.SetViewTimeline(name, value.Get());
  }
  for (auto [attaching_timeline, deferred_timeline] :
       pending_update_.ChangedTimelineAttachments()) {
    if (DeferredTimeline* existing_deferred_timeline =
            timeline_data_.GetTimelineAttachment(attaching_timeline)) {
      existing_deferred_timeline->DetachTimeline(attaching_timeline);
    }
    if (deferred_timeline) {
      deferred_timeline->AttachTimeline(attaching_timeline);
    }
    timeline_data_.SetTimelineAttachment(attaching_timeline, deferred_timeline);
  }
  if (std::optional<CSSDeferredTimelineMap> updated_deferred_timeline_map =
          pending_update_.TakeUpdatedDeferredTimelineMap()) {
    timeline_data_.SetDeferredTimelineMap(
        std::move(updated_deferred_timeline_map.value()));
  }

  for (wtf_size_t paused_index :
       pending_update_.AnimationIndicesWithPauseToggled()) {
    CSSAnimation* animation = DynamicTo<CSSAnimation>(
        running_animations_[paused_index]->animation.Get());

    if (animation->Paused()) {
      if (!animation->PausedForTrigger()) {
        animation->Unpause();
        animation->ResetIgnoreCSSPlayState();
      }
    } else {
      animation->pause();
      animation->ResetIgnoreCSSPlayState();
    }
    if (animation->Outdated())
      animation->Update(kTimingUpdateOnDemand);
  }

  for (const auto& animation : pending_update_.UpdatedCompositorKeyframes()) {
    animation->SetCompositorPending(
        Animation::CompositorPendingReason::kPendingEffectChange);
  }

  for (const auto& entry : pending_update_.AnimationsWithUpdates()) {
    if (entry.animation->effect()) {
      auto* effect = To<KeyframeEffect>(entry.animation->effect());
      if (!effect->GetIgnoreCSSKeyframes())
        effect->SetModel(entry.effect->Model());
      effect->UpdateSpecifiedTiming(entry.effect->SpecifiedTiming());
    }
    CSSAnimation& css_animation = To<CSSAnimation>(*entry.animation);
    if (css_animation.TimelineInternal() != entry.timeline) {
      css_animation.setTimeline(entry.timeline);
      css_animation.ResetIgnoreCSSTimeline();
    }
    css_animation.SetRange(entry.range_start, entry.range_end);

    css_animation.SetTriggerAttachments(entry.trigger_attachments);
    if (entry.trigger_attachments) {
      element->GetDocument()
          .GetDocumentAnimations()
          .AddCSSAnimationNeedingTriggerAttachment(&css_animation);
    }
    css_animation.SetTriggerActionPlayState(
        entry.play_state_list[entry.index % entry.play_state_list.size()]);
    running_animations_[entry.index]->Update(entry);
    entry.animation->Update(kTimingUpdateOnDemand);
  }

  const Vector<wtf_size_t>& cancelled_indices =
      pending_update_.CancelledAnimationIndices();
  for (wtf_size_t i = cancelled_indices.size(); i-- > 0;) {
    DCHECK(i == cancelled_indices.size() - 1 ||
           cancelled_indices[i] < cancelled_indices[i + 1]);
    Animation& animation =
        *running_animations_[cancelled_indices[i]]->animation;
    animation.ClearOwningElement();
    if (animation.IsCSSAnimation()) {
      animation.cancel();
    }
    animation.Update(kTimingUpdateOnDemand);
    running_animations_.EraseAt(cancelled_indices[i]);
  }

  for (const auto& entry : pending_update_.NewAnimations()) {
    const InertEffect* inert_animation = entry.effect.Get();
    AnimationEventDelegate* event_delegate =
        MakeGarbageCollected<AnimationEventDelegate>(element, entry.name);
    auto* effect = MakeGarbageCollected<KeyframeEffect>(
        element, inert_animation->Model(), inert_animation->SpecifiedTiming(),
        KeyframeEffect::kDefaultPriority, event_delegate);
    auto* animation = MakeGarbageCollected<CSSAnimation>(
        element->GetExecutionContext(), entry.timeline, effect,
        entry.position_index, entry.name);
    animation->SetTriggerActionPlayState(
        entry.play_state_list[entry.name_index % entry.play_state_list.size()]);

    if (entry.trigger_attachments) {
      // Pause the trigger in anticipation of later finding the attached
      // trigger. This allows the animation to show up in getAnimations.
      animation->pause();
      animation->SetPausedForTrigger(true);
      element->GetDocument()
          .GetDocumentAnimations()
          .AddCSSAnimationNeedingTriggerAttachment(animation);
    } else {
      animation->play();
    }

    if (inert_animation->Paused()) {
      animation->pause();
    }
    animation->SetTriggerAttachments(entry.trigger_attachments);
    animation->ResetIgnoreCSSPlayState();
    animation->SetRange(entry.range_start, entry.range_end);
    animation->ResetIgnoreCSSRangeStart();
    animation->ResetIgnoreCSSRangeEnd();
    animation->Update(kTimingUpdateOnDemand);
    running_animations_.push_back(
        MakeGarbageCollected<RunningAnimation>(animation, entry));
  }

  // Track retargeted transitions that are running on the compositor in order
  // to update their start times.
  HashSet<PropertyHandle> retargeted_compositor_transitions;
  for (const PropertyHandle& property :
       pending_update_.CancelledTransitions()) {
    DCHECK(transitions_.Contains(property));

    Animation* animation = transitions_.Take(property)->animation;
    auto* effect = To<KeyframeEffect>(animation->effect());
    if (effect && effect->HasActiveAnimationsOnCompositor(property) &&
        pending_update_.NewTransitions().Contains(property) &&
        !animation->Limited()) {
      retargeted_compositor_transitions.insert(property);
    }
    animation->ClearOwningElement();
    animation->cancel();
    // After cancellation, transitions must be downgraded or they'll fail
    // to be considered when retriggering themselves. This can happen if
    // the transition is captured through getAnimations then played.
    effect = DynamicTo<KeyframeEffect>(animation->effect());
    if (effect)
      effect->DowngradeToNormal();
    animation->Update(kTimingUpdateOnDemand);
  }

  for (const PropertyHandle& property : pending_update_.FinishedTransitions()) {
    // This transition can also be cancelled and finished at the same time.
    // Take() returns a null Member when the key is absent, so it doubles as
    // the presence check.
    if (RunningTransition* running = transitions_.Take(property)) {
      Animation* animation = running->animation;
      // Transition must be downgraded
      if (auto* effect = DynamicTo<KeyframeEffect>(animation->effect())) {
        effect->DowngradeToNormal();
      }
      if (!animation->Inactive() && animation->TimelineInternal()) {
        animation->TimelineInternal()->ScheduleServiceOnNextFrame();
      }
    }
  }

  HashSet<PropertyHandle> suppressed_transitions;

  if (!pending_update_.NewTransitions().empty()) {
    element->GetDocument()
        .GetDocumentAnimations()
        .IncrementTrasitionGeneration();
  }

  for (const auto& entry : pending_update_.NewTransitions()) {
    const CSSAnimationUpdate::NewTransition* new_transition = entry.value;
    const PropertyHandle& property = new_transition->property;

    if (suppressed_transitions.Contains(property))
      continue;

    const InertEffect* inert_animation = new_transition->effect.Get();
    TransitionEventDelegate* event_delegate =
        MakeGarbageCollected<TransitionEventDelegate>(element, property);

    KeyframeEffectModelBase* model = inert_animation->Model();

    auto* transition_effect = MakeGarbageCollected<KeyframeEffect>(
        element, model, inert_animation->SpecifiedTiming(),
        KeyframeEffect::kTransitionPriority, event_delegate);
    auto* animation = MakeGarbageCollected<CSSTransition>(
        element->GetExecutionContext(), &(element->GetDocument().Timeline()),
        transition_effect,
        element->GetDocument().GetDocumentAnimations().TransitionGeneration(),
        property);

    animation->play();

    // Set the current time as the start time for retargeted transitions
    if (retargeted_compositor_transitions.Contains(property)) {
      animation->setStartTime(element->GetDocument().Timeline().currentTime(),
                              ASSERT_NO_EXCEPTION);
    }
    animation->Update(kTimingUpdateOnDemand);

    RunningTransition* running_transition =
        MakeGarbageCollected<RunningTransition>(
            animation, new_transition->from, new_transition->to,
            new_transition->reversing_adjusted_start_value,
            new_transition->reversing_shortening_factor);
    transitions_.Set(property, running_transition);

    if (RuntimeEnabledFeatures::EventTimingMatchingHTMLEnabled()) {
      event_delegate->OnEventCondition(*transition_effect,
                                       transition_effect->GetPhase());
    }
  }

  if (pending_update_.NeedsNamedTriggerUpdate()) {
    UpdateNamedTriggers(*element, pending_update_);
  }

  ClearPendingUpdate();
}

HeapHashSet<Member<const Animation>>
CSSAnimations::CreateCancelledTransitionsSet(
    ElementAnimations* element_animations,
    CSSAnimationUpdate& update) {
  HeapHashSet<Member<const Animation>> cancelled_transitions;
  if (!update.CancelledTransitions().empty()) {
    DCHECK(element_animations);
    const TransitionMap& transition_map =
        element_animations->CssAnimations().transitions_;
    for (const PropertyHandle& property : update.CancelledTransitions()) {
      DCHECK(transition_map.Contains(property));
      cancelled_transitions.insert(
          transition_map.at(property)->animation.Get());
    }
  }
  return cancelled_transitions;
}

bool CSSAnimations::CanCalculateTransitionUpdateForProperty(
    TransitionUpdateState& state,
    const PropertyHandle& property) {
  // TODO(crbug.com/1226772): We should transition if an !important property
  // changes even when an animation is running.
  if (state.update.ActiveInterpolationsForAnimations().Contains(property) ||
      (state.animating_element.GetElementAnimations() &&
       state.animating_element.GetElementAnimations()
           ->CssAnimations()
           .previous_active_interpolations_for_animations_.Contains(
               property))) {
    UseCounter::Count(state.animating_element.GetDocument(),
                      WebFeature::kCSSTransitionBlockedByAnimation);
    return false;
  }
  return true;
}

void CSSAnimations::CalculateTransitionUpdateForPropertyHandle(
    TransitionUpdateState& state,
    const CSSTransitionData::TransitionAnimationType type,
    const PropertyHandle& property,
    wtf_size_t transition_index,
    bool animate_all) {
  if (state.listed_properties) {
    state.listed_properties->insert(property);
  }

  if (!CanCalculateTransitionUpdateForProperty(state, property))
    return;

  bool is_animation_affecting = false;
  if (!animate_all || type != CSSTransitionData::kTransitionKnownProperty) {
    is_animation_affecting =
        IsAnimationAffectingProperty(property.GetCSSProperty());
  } else {
    // For transition:all, the standard properties (kTransitionKnownProperty)
    // to calculate update is filtered by PropertiesForTransitionAll(), which
    // will have a check on IsAnimationAffectingProperty(). All the filtered
    // properties stored in the static |properties| will return false on such
    // check. So we can bypass this check here to reduce the repeated overhead
    // for standard properties update of transition:all.
    DCHECK_EQ(false, IsAnimationAffectingProperty(property.GetCSSProperty()));
  }
  if (is_animation_affecting) {
    return;
  }
  if (!state.transition_data && !state.active_transitions) {
    return;
  }

  const ComputedStyle& after_change_style =
      CalculateAfterChangeStyle(state, &property);
  const PropertyRegistry* registry =
      state.animating_element.GetDocument().GetPropertyRegistry();
  const bool is_unregistered_custom_property =
      property.IsCSSCustomProperty() &&
      (!registry || !registry->Registration(property.CustomPropertyName()));

  const RunningTransition* running_transition = nullptr;
  if (state.active_transitions) {
    TransitionMap::const_iterator active_transition_iter =
        state.active_transitions->find(property);
    if (active_transition_iter != state.active_transitions->end()) {
      running_transition = active_transition_iter->value;
      if (ComputedTransitionValuesEqual(
              property, is_unregistered_custom_property, after_change_style,
              *running_transition->to)) {
        return;
      }
      if (running_transition->animation->CalculateAnimationPlayState() ==
          V8AnimationPlayState::Enum::kFinished) {
        // The previous transition has already completed (it may still be in
        // `active_transitions` awaiting removal in `MaybeApplyPendingUpdate()`
        // or awaiting an animation frame after an on-demand timing update).
        // Finish it rather than canceling it, and do not treat it as an
        // interrupted running transition.
        state.update.FinishTransition(property);
        running_transition = nullptr;
      } else {
        state.update.CancelTransition(property);
        DCHECK(!state.animating_element.GetElementAnimations() ||
               !state.animating_element.GetElementAnimations()
                    ->IsAnimationStyleChange());
      }
    }
  }

  // In the default configuration (transition: all 0s) we continue and cancel
  // transitions but do not start them.
  if (!state.transition_data) {
    return;
  }

  const ComputedStyle& before_change_style =
      CalculateBeforeChangeStyle(state, &property);
  if (ComputedTransitionValuesEqual(property, is_unregistered_custom_property,
                                    before_change_style, after_change_style)) {
    return;
  }

  InterpolationTypesMap map(registry, state.animating_element.GetDocument());
  CSSInterpolationEnvironment old_environment(
      property, map, *state.before_change_style, after_change_style);
  CSSInterpolationEnvironment new_environment(property, map, after_change_style,
                                              after_change_style);
  const InterpolationType* transition_type = nullptr;
  InterpolationValue start = nullptr;
  InterpolationValue end = nullptr;
  bool discrete_interpolation = true;

  for (const auto& interpolation_type : *map.Get(property)) {
    start = interpolation_type->MaybeConvertUnderlyingValue(old_environment);
    transition_type = interpolation_type.Get();
    if (!start) {
      continue;
    }
    end = interpolation_type->MaybeConvertUnderlyingValue(new_environment);
    if (!end) {
      continue;
    }

    // If MaybeMergeSingles succeeds, then the two values have a defined
    // interpolation behavior. However, some properties like display and
    // content-visibility have an interpolation which behaves like a discrete
    // interpolation, so we use IsDiscrete to determine whether it should
    // transition by default.
    if (interpolation_type->MaybeMergeSingles(start.Clone(), end.Clone())) {
      if (!interpolation_type->IsDiscrete()) {
        discrete_interpolation = false;
      }
      break;
    }
  }

  auto behavior = CSSTimingData::GetRepeated(
      state.transition_data->BehaviorList(), transition_index);

  // If no smooth interpolation exists between the old and new values and
  // transition-behavior didn't indicate that we should do a discrete
  // transition, then don't start a transition.
  if (discrete_interpolation &&
      behavior != CSSTransitionData::TransitionBehavior::kAllowDiscrete) {
    state.update.UnstartTransition(property);
    return;
  }

  bool is_attr_tainted = false;
  if (property.IsCSSCustomProperty()) {
    const Document& document = state.animating_element.GetDocument();
    CSSPropertyName property_name = property.GetCSSPropertyName();
    CSSPropertyRef custom_ref(&property_name, document);
    CSSVariableData* old_data = before_change_style.GetVariableData(
        property.CustomPropertyName(), custom_ref.GetProperty().IsInherited());
    CSSVariableData* new_data = after_change_style.GetVariableData(
        property.CustomPropertyName(), custom_ref.GetProperty().IsInherited());
    is_attr_tainted = (old_data && old_data->IsAttrTainted()) ||
                      (new_data && new_data->IsAttrTainted());
  }

  if (!start || !end) {
    const Document& document = state.animating_element.GetDocument();
    const CSSValue* start_css_value =
        AnimationUtils::KeyframeValueFromComputedStyle(
            property, before_change_style, document,
            state.animating_element.GetLayoutObject());
    const CSSValue* end_css_value =
        AnimationUtils::KeyframeValueFromComputedStyle(
            property, after_change_style, document,
            state.animating_element.GetLayoutObject());
    if (is_unregistered_custom_property) {
      bool missing_start = !start_css_value && end_css_value;
      bool missing_end = start_css_value && !end_css_value;
      // Use an empty CSSUnparsedDeclarationValue as a sentinel when one side
      // is missing so the discrete flip works (e.g. "unset -> value").
      if (missing_start || missing_end) {
        auto* empty_value = MakeGarbageCollected<CSSUnparsedDeclarationValue>(
            MakeGarbageCollected<CSSVariableData>(),
            /*parser_context=*/nullptr);
        if (missing_start) {
          start_css_value = empty_value;
        } else {
          end_css_value = empty_value;
        }
      }
    }
    if (!start_css_value || !end_css_value) {
      // TODO(crbug.com/1425925): Handle newly registered custom properties
      // correctly. If that bug is fixed, then this should never happen.
      return;
    }
    start = InterpolationValue(
        MakeGarbageCollected<InterpolableList>(0),
        MakeGarbageCollected<CSSDefaultNonInterpolableValue>(start_css_value),
        is_attr_tainted);
    end = InterpolationValue(
        MakeGarbageCollected<InterpolableList>(0),
        MakeGarbageCollected<CSSDefaultNonInterpolableValue>(end_css_value),
        is_attr_tainted);
  }

  // If the interpolated transform lists contain any singular matrices, a
  // smooth transition is not possible since the matrices cannot be decomposed.
  // A singular matrix can also be encountered when forced to fall back on
  // matrix composition due to the presence of unpaired transforms in the lists.
  if (behavior != CSSTransitionData::TransitionBehavior::kAllowDiscrete &&
      IsNonTransitionableTransformInterpolation(start, end)) {
    state.update.UnstartTransition(property);
    return;
  }

  // If we have multiple transitions on the same property, we will use the
  // last one since we iterate over them in order.

  Timing timing = state.transition_data->ConvertToTiming(transition_index);
  // CSS Transitions always have a valid duration (i.e. the value 'auto' is not
  // supported), so iteration_duration will always be set.
  if (timing.start_delay.AsTimeValue() + timing.iteration_duration.value() <=
      AnimationTimeDelta()) {
    // We may have started a transition in a prior CSSTransitionData update,
    // this CSSTransitionData update needs to override them.
    // TODO(alancutter): Just iterate over the CSSTransitionDatas in reverse and
    // skip any properties that have already been visited so we don't need to
    // "undo" work like this.
    state.update.UnstartTransition(property);
    return;
  }

  const ComputedStyle* reversing_adjusted_start_value =
      state.before_change_style;
  double reversing_shortening_factor = 1;

  if (running_transition &&
      ComputedValuesEqual(
          property, after_change_style,
          *running_transition->reversing_adjusted_start_value)) {
    // Interrupted transition.
    AnimationEffect* effect = running_transition->animation->effect();
    const std::optional<double> interrupted_progress =
        effect ? effect->Progress() : std::nullopt;
    if (interrupted_progress) {
      reversing_adjusted_start_value = running_transition->to;
      reversing_shortening_factor =
          ClampTo((interrupted_progress.value() *
                   running_transition->reversing_shortening_factor) +
                      (1 - running_transition->reversing_shortening_factor),
                  0.0, 1.0);
      timing.iteration_duration.value() *= reversing_shortening_factor;
      if (timing.start_delay.AsTimeValue() < AnimationTimeDelta()) {
        timing.start_delay.Scale(reversing_shortening_factor);
      }
    }
  }

  TransitionKeyframeVector keyframes;

  TransitionKeyframe* start_keyframe =
      MakeGarbageCollected<TransitionKeyframe>(property);
  start_keyframe->SetValue(MakeGarbageCollected<TypedInterpolationValue>(
      transition_type, start.interpolable_value->Clone(),
      start.non_interpolable_value, start.is_attr_tainted || is_attr_tainted));
  start_keyframe->SetOffset(0);
  start_keyframe->SetIsAttrTainted(start.is_attr_tainted || is_attr_tainted);
  keyframes.push_back(start_keyframe);

  TransitionKeyframe* end_keyframe =
      MakeGarbageCollected<TransitionKeyframe>(property);
  end_keyframe->SetValue(MakeGarbageCollected<TypedInterpolationValue>(
      transition_type, end.interpolable_value->Clone(),
      end.non_interpolable_value, end.is_attr_tainted || is_attr_tainted));
  end_keyframe->SetOffset(1);
  end_keyframe->SetIsAttrTainted(end.is_attr_tainted || is_attr_tainted);
  keyframes.push_back(end_keyframe);

  if (property.GetCSSProperty().IsCompositableProperty() &&
      CompositorAnimations::CompositedPropertyRequiresSnapshot(property)) {
    CompositorKeyframeValue* from = CompositorKeyframeValueFactory::Create(
        property, *state.before_change_style, start_keyframe->Offset().value());
    CompositorKeyframeValue* to = CompositorKeyframeValueFactory::Create(
        property, after_change_style, end_keyframe->Offset().value());
    start_keyframe->SetCompositorValue(from);
    end_keyframe->SetCompositorValue(to);
  }

  auto* model = MakeGarbageCollected<TransitionKeyframeEffectModel>(keyframes);
  state.update.StartTransition(
      property, state.before_change_style, &after_change_style,
      reversing_adjusted_start_value, reversing_shortening_factor,
      *MakeGarbageCollected<InertEffect>(
          model, timing, CSSTransitionProxy(AnimationTimeDelta())));
  DCHECK(!state.animating_element.GetElementAnimations() ||
         !state.animating_element.GetElementAnimations()
              ->IsAnimationStyleChange());
}

void CSSAnimations::CalculateTransitionUpdateForProperty(
    TransitionUpdateState& state,
    const CSSTransitionData::TransitionProperty& transition_property,
    wtf_size_t transition_index,
    WritingDirectionMode writing_direction) {
  switch (transition_property.property_type) {
    case CSSTransitionData::kTransitionUnknownProperty:
      CalculateTransitionUpdateForCustomProperty(state, transition_property,
                                                 transition_index);
      break;
    case CSSTransitionData::kTransitionKnownProperty:
      CalculateTransitionUpdateForStandardProperty(
          state, transition_property, transition_index, writing_direction);
      break;
    case CSSTransitionData::kTransitionLayoutSize: {
      // TODO(crbug.com/584989408): Decide whether `layout(...)` should also
      // suppress regular transitions on corresponding `min-*`/`max-*`
      // properties.
      const CSSProperty& physical_property =
          CSSProperty::Get(transition_property.unresolved_property)
              .ToPhysical(writing_direction);
      state.update.UnstartTransition(PropertyHandle(physical_property));
      break;
    }
    default:
      break;
  }
}

void CSSAnimations::CalculateTransitionUpdateForCustomProperty(
    TransitionUpdateState& state,
    const CSSTransitionData::TransitionProperty& transition_property,
    wtf_size_t transition_index) {
  DCHECK_EQ(transition_property.property_type,
            CSSTransitionData::kTransitionUnknownProperty);

  if (!CSSVariableParser::IsValidVariableName(
          transition_property.property_string)) {
    return;
  }

  CSSPropertyID resolved_id =
      ResolveCSSPropertyID(transition_property.unresolved_property);
  bool animate_all = resolved_id == CSSPropertyID::kAll;

  CalculateTransitionUpdateForPropertyHandle(
      state, transition_property.property_type,
      PropertyHandle(transition_property.property_string), transition_index,
      animate_all);
}

void CSSAnimations::CalculateTransitionUpdateForStandardProperty(
    TransitionUpdateState& state,
    const CSSTransitionData::TransitionProperty& transition_property,
    wtf_size_t transition_index,
    WritingDirectionMode writing_direction) {
  DCHECK_EQ(transition_property.property_type,
            CSSTransitionData::kTransitionKnownProperty);

  CSSPropertyID resolved_id =
      ResolveCSSPropertyID(transition_property.unresolved_property);
  bool animate_all = resolved_id == CSSPropertyID::kAll;
  bool with_discrete =
      state.transition_data &&
      CSSTimingData::GetRepeated(state.transition_data->BehaviorList(),
                                 transition_index) ==
          CSSTransitionData::TransitionBehavior::kAllowDiscrete;
  if (animate_all &&
      CalculateTransitionUpdateForAll(state, with_discrete, transition_index,
                                      writing_direction)) {
    return;
  }

  // NOTE: If CalculateTransitionUpdateForAll() returned false, the loop below
  // will still handle “transition: all” correctly, just a bit slower.
  const StylePropertyShorthand& property_list =
      animate_all
          ? PropertiesForTransitionAll(
                with_discrete, state.animating_element.GetExecutionContext())
          : shorthandForProperty(resolved_id);

  // If not a shorthand we only execute one iteration of this loop, and
  // refer to the property directly.
  for (unsigned i = 0; !i || i < property_list.length(); ++i) {
    CSSPropertyID longhand_id =
        property_list.length() ? property_list.properties()[i]->PropertyID()
                               : resolved_id;
    DCHECK_GE(longhand_id, kFirstCSSProperty);
    const CSSProperty& property =
        CSSProperty::Get(longhand_id).ToPhysical(writing_direction);
    PropertyHandle property_handle = PropertyHandle(property);

    CalculateTransitionUpdateForPropertyHandle(
        state, transition_property.property_type, property_handle,
        transition_index, animate_all);
  }
}

bool CSSAnimations::CalculateTransitionUpdateForAll(
    TransitionUpdateState& state,
    bool with_discrete,
    wtf_size_t transition_index,
    WritingDirectionMode writing_direction) {
  // For “animate: all”, there are so many properties to compare that it's
  // better to do it all in one go (which allows us to skip unchanged groups)
  // and then use that as a pre-filter. However, the comparison requires us
  // to know the before- and after-change styles up-front; if there are
  // animations in the parent, these are calculated dynamically based
  // on which property we are interested in (we may need to recalculate
  // parents, but only up to the point where someone explicitly sets
  // the property in question) and the code isn't ready for calculating that
  // for “every relevant property”. Thus, we only do this if we don't have
  // any animation in an ancestor; this is not a fundamental limitation
  // and could be lifted if need be.
  if (state.style_recalc_context.has_animating_ancestor) {
    return false;
  }

  const ComputedStyle& before_change_style =
      CalculateBeforeChangeStyle(state, /*transitioning_property=*/nullptr);
  const ComputedStyle& after_change_style =
      CalculateAfterChangeStyle(state, /*transitioning_property=*/nullptr);

  // TransitionAllDiff() isn't ready for comparing changes in zoom
  // (see ComputedValuesEqual() above).
  if (before_change_style.EffectiveZoom() !=
      after_change_style.EffectiveZoom()) {
    return false;
  }

  CSSBitset diff = with_discrete ? ComputedStyle::TransitionAllWithDiscreteDiff(
                                       before_change_style, after_change_style)
                                 : ComputedStyle::TransitionAllDiff(
                                       before_change_style, after_change_style);
  if (!diff.HasAny() && !state.active_transitions) {
    return true;
  }

  const StylePropertyShorthand& property_list = PropertiesForTransitionAll(
      with_discrete, state.animating_element.GetExecutionContext());

  // Very similar to the loop in CalculateTransitionUpdateForStandardProperty(),
  // just a bit more streamlined and adding the Has() check.
  for (const CSSProperty* logical_property : property_list.properties()) {
    const CSSProperty& property =
        logical_property->ToPhysical(writing_direction);
    if (!diff.Has(logical_property->PropertyID()) &&
        !(state.active_transitions &&
          state.active_transitions->Contains(PropertyHandle(property)))) {
      continue;
    }
    CalculateTransitionUpdateForPropertyHandle(
        state, CSSTransitionData::kTransitionKnownProperty,
        PropertyHandle(property), transition_index, /*animate_all=*/true);
  }
  return true;
}

void CSSAnimations::CalculateTransitionUpdate(
    CSSAnimationUpdate& update,
    Element& animating_element,
    const ComputedStyleBuilder& style_builder,
    const ComputedStyle* old_style,
    const StyleRecalcContext& style_recalc_context,
    bool can_trigger_animations) {
  if (animating_element.GetDocument().FinishingOrIsPrinting()) {
    return;
  }

  ElementAnimations* element_animations =
      animating_element.GetElementAnimations();
  const TransitionMap* active_transitions =
      element_animations ? &element_animations->CssAnimations().transitions_
                         : nullptr;
  const CSSTransitionData* transition_data = style_builder.Transitions();
  const WritingDirectionMode writing_direction =
      style_builder.GetWritingDirection();

  const bool animation_style_recalc =
      !can_trigger_animations ||
      (element_animations && element_animations->IsAnimationStyleChange());

  HashSet<PropertyHandle> listed_properties;
  bool any_transition_had_transition_all = false;

#if DCHECK_IS_ON()
  DCHECK(!old_style || !old_style->IsEnsuredInDisplayNone())
      << "Should always pass nullptr instead of ensured styles";
  const ComputedStyle* scope_old_style =
      PostStyleUpdateScope::GetOldStyle(animating_element);

  bool is_starting_style = old_style && old_style->IsStartingStyle();

  bool force_starting_style = false;
  probe::ForceStartingStyle(&animating_element, &force_starting_style);
  // Check all pseudo element parents and originating element for pseudo
  // elements.
  Element* parent_element = &animating_element;
  while (!force_starting_style && parent_element->IsPseudoElement()) {
    parent_element = parent_element->parentElement();
    probe::ForceStartingStyle(parent_element, &force_starting_style);
  }

  DCHECK(old_style == scope_old_style ||
         !scope_old_style && is_starting_style || force_starting_style)
      << "The old_style passed in should be the style for the element at the "
         "beginning of the lifecycle update, or a style based on the "
         "@starting-style style";
#endif

  if (!animation_style_recalc &&
      CanStartTransitionsForStyle(old_style, animating_element.GetDocument())) {
    // TODO: Don't run transitions if style.Display() == EDisplay::kNone
    // and display is not transitioned. I.e. display is actually none.
    // Don't bother updating listed_properties unless we need it below.
    HashSet<PropertyHandle>* listed_properties_maybe =
        active_transitions ? &listed_properties : nullptr;
    TransitionUpdateState state = {update,
                                   animating_element,
                                   *old_style,
                                   *style_builder.GetBaseComputedStyle(),
                                   /*before_change_style=*/nullptr,
                                   /*after_change_style=*/nullptr,
                                   active_transitions,
                                   listed_properties_maybe,
                                   transition_data,
                                   style_recalc_context};

    if (transition_data) {
      for (wtf_size_t transition_index = 0;
           transition_index < transition_data->PropertyList().size();
           ++transition_index) {
        const CSSTransitionData::TransitionProperty& transition_property =
            transition_data->PropertyList()[transition_index];
        if (transition_property.unresolved_property == CSSPropertyID::kAll) {
          any_transition_had_transition_all = true;
          // We don't need to build listed_properties (which is expensive for
          // 'all').
          state.listed_properties = nullptr;
        }
        CalculateTransitionUpdateForProperty(
            state, transition_property, transition_index, writing_direction);
      }
    } else if (active_transitions && active_transitions->size()) {
      // !transition_data implies transition: all 0s
      any_transition_had_transition_all = true;
      CSSTransitionData::TransitionProperty default_property(
          CSSPropertyID::kAll);
      CalculateTransitionUpdateForProperty(state, default_property, 0,
                                           writing_direction);
    }
  }

  if (active_transitions) {
    for (const auto& entry : *active_transitions) {
      const PropertyHandle& property = entry.key;
      Animation* animation = entry.value->animation;
      if (animation->CalculateAnimationPlayState() ==
          V8AnimationPlayState::Enum::kFinished) {
        update.FinishTransition(property);
      } else if (!any_transition_had_transition_all &&
                 !animation_style_recalc &&
                 !listed_properties.Contains(property)) {
        update.CancelTransition(property);
      } else if (animation->Inactive()) {
        update.FinishTransition(property);
      }
    }
  }

  CalculateTransitionActiveInterpolations(update, animating_element);
}

const ComputedStyle& CSSAnimations::CalculateBeforeChangeStyle(
    TransitionUpdateState& state,
    const PropertyHandle* transitioning_property) {
  // Lazy evaluation of the before change style. We only need to update where
  // we are transitioning from if the final destination is changing.

  bool is_starting_style = state.old_style.IsStartingStyle();
  if (state.before_change_style) {
    if (!is_starting_style ||
        state.before_change_style_is_accurate_for_starting_style) {
      // The cached before_change_style is valid.
      return *state.before_change_style;
    }
  }

  CHECK(!state.before_change_style_is_accurate_for_starting_style);

  // By calling GetBaseComputedStyleOrThis, we're using the style from the
  // previous frame if no base style is found. Elements that have not been
  // animated will not have a base style. Elements that were previously
  // animated, but where all previously running animations have stopped may
  // also be missing a base style. In both cases, the old style is equivalent
  // to the base computed style.
  const ComputedStyle* base_style =
      state.old_style.GetBaseComputedStyleOrThis();
  if (is_starting_style && state.style_recalc_context.has_animating_ancestor) {
    // before-change style for @starting-style inherits from the after-change
    // style of the parent.
    if (const ComputedStyle* after_change_style =
            EnsureAfterChangeStyleIfNecessary(state, state.old_style,
                                              *transitioning_property,
                                              /* for_starting_style */ true)) {
      base_style = after_change_style;
      state.before_change_style_is_accurate_for_starting_style = true;
    }
  }

  CHECK(base_style);

  ActiveInterpolationsMap interpolations_map;
  ElementAnimations* element_animations =
      state.animating_element.GetElementAnimations();
  if (element_animations) {
    const TransitionMap& transition_map =
        element_animations->CssAnimations().transitions_;

    // Assemble list of animations in composite ordering.
    // TODO(crbug.com/1082401): Per spec, the before change style should include
    // all declarative animations. Currently, only including transitions.
    HeapVector<Member<Animation>> animations;
    for (const auto& entry : transition_map) {
      RunningTransition* transition = entry.value;
      Animation* animation = transition->animation;
      animations.push_back(animation);
    }
    std::sort(animations.begin(), animations.end(),
              [](Animation* a, Animation* b) {
                return Animation::HasLowerCompositeOrdering(
                    a, b, Animation::CompareAnimationsOrdering::kPointerOrder);
              });

    // Sample animations and add to the interpolatzions map.
    for (Animation* animation : animations) {
      V8CSSNumberish* current_time_numberish = animation->currentTime();
      if (!current_time_numberish)
        continue;

      // CSSNumericValue is not yet supported, verify that it is not used
      DCHECK(!current_time_numberish->IsCSSNumericValue());

      std::optional<AnimationTimeDelta> current_time =
          ANIMATION_TIME_DELTA_FROM_MILLISECONDS(
              current_time_numberish->GetAsDouble());

      auto* effect = DynamicTo<KeyframeEffect>(animation->effect());
      if (!effect)
        continue;

      auto* inert_animation_for_sampling = MakeGarbageCollected<InertEffect>(
          effect->Model(), effect->SpecifiedTiming(),
          CSSTransitionProxy(current_time));

      HeapVector<Member<Interpolation>> sample;
      inert_animation_for_sampling->Sample(sample);

      for (const auto& interpolation : sample) {
        PropertyHandle handle = interpolation->GetProperty();
        auto interpolation_map_entry =
            interpolations_map.insert(handle, nullptr);
        if (interpolation_map_entry.is_new_entry) {
          interpolation_map_entry.stored_value->value =
              MakeGarbageCollected<ActiveInterpolations>();
        }
        auto& active_interpolations =
            *interpolation_map_entry.stored_value->value;
        if (!interpolation->DependsOnUnderlyingValue())
          active_interpolations.clear();
        active_interpolations.push_back(interpolation);
      }
    }
  }

  // With no transitions to sample, the before-change style is the base style.
  // Avoid resolving a copy of it.
  if (interpolations_map.empty()) {
    state.before_change_style = base_style;
    return *base_style;
  }

  state.before_change_style =
      state.animating_element.GetDocument()
          .GetStyleResolver()
          .BeforeChangeStyleForTransitionUpdate(
              state.animating_element, *base_style, interpolations_map);
  return *state.before_change_style;
}

namespace {

HeapVector<Member<Element>> CollectAncestorsToEnsure(Element& element,
                                                     Element& root) {
  HeapVector<Member<Element>> ancestors;
  Element* ancestor = &element;
  do {
    ancestor = LayoutTreeBuilderTraversal::ParentElement(*ancestor);
    CHECK(ancestor);
    ancestors.push_back(ancestor);
  } while (ancestor != root);
  return ancestors;
}

}  // namespace

const ComputedStyle& CSSAnimations::EnsureAfterChangeStyle(
    Element& animating_element,
    Element& after_change_root,
    const StyleRecalcContext& style_recalc_context,
    bool for_starting_style) {
  HeapVector<Member<Element>> ancestors =
      CollectAncestorsToEnsure(animating_element, after_change_root);
  Element* parent =
      LayoutTreeBuilderTraversal::ParentElement(*ancestors.back());
  const ComputedStyle* parent_style = nullptr;
  const ComputedStyle* layout_parent_style = nullptr;
  if (parent) {
    parent_style = parent->GetComputedStyle();
    if (LayoutTreeBuilderTraversal::IsLayoutParent(*parent)) {
      layout_parent_style = parent_style;
    } else if (Element* layout_parent =
                   LayoutTreeBuilderTraversal::LayoutParentElement(*parent)) {
      layout_parent_style = layout_parent->GetComputedStyle();
    }
  }

  StyleResolver& resolver = animating_element.GetDocument().GetStyleResolver();
  StyleRecalcContext context =
      StyleRecalcContext::FromAncestors(*ancestors.back());
  for (Element* ancestor : std::views::reverse(ancestors)) {
    // Set the old_style to make sure @starting-style rules do not apply. Even
    // when cascading for before-change style, @starting-style should not apply
    // to ancestors.
    context.old_style = ancestor->GetComputedStyle();
    const ComputedStyle& after_change_style = resolver.ResolveBaseStyle(
        *ancestor, parent_style, layout_parent_style, context);
    parent_style = &after_change_style;
    if (LayoutTreeBuilderTraversal::IsLayoutParent(*ancestor)) {
      layout_parent_style = parent_style;
    }
    if (after_change_style.IsContainerForSizeContainerQueries()) {
      context.size_container = ancestor;
    }
  }
  context = style_recalc_context;
  // Let the old_style be nullptr if @starting-style rules should apply.
  if (for_starting_style) {
    context.old_style = nullptr;
  }
  return resolver.ResolveBaseStyle(animating_element, parent_style,
                                   layout_parent_style, context);
}

const ComputedStyle* CSSAnimations::EnsureAfterChangeStyleIfNecessary(
    TransitionUpdateState& state,
    const ComputedStyle& base_style,
    const PropertyHandle& transitioning_property,
    bool for_starting_style) {
  bool is_inherited = transitioning_property.GetCSSProperty().IsInherited();
  if (!is_inherited && !base_style.HasExplicitInheritance()) {
    // The property value cannot possibly have been inherited. No need to
    // cascade the after-change style separately.
    return nullptr;
  }

  // The outermost ancestor with animations.
  Element* after_change_style_root = nullptr;
  // Set to true if the after-change style needs to be cascaded separately
  // because an ancestor is transitioning the relevant property without the
  // property value changing anywhere in the ancestor chain.
  bool needs_after_change_style = false;

  for (Element* ancestor =
           LayoutTreeBuilderTraversal::ParentElement(state.animating_element);
       ancestor;
       ancestor = LayoutTreeBuilderTraversal::ParentElement(*ancestor)) {
    const ComputedStyle& ancestor_style = ancestor->ComputedStyleRef();
    if (!needs_after_change_style &&
        !ComputedValuesEqual(transitioning_property, ancestor_style,
                             base_style)) {
      // The property was overridden in the child, no need to look further as no
      // ancestor animations can affect the after-change style for this element.
      break;
    }
    if (const CSSAnimationUpdate* pending_update =
            GetPendingAnimationUpdate(*ancestor)) {
      after_change_style_root = ancestor;
      if (pending_update->HasActiveInterpolationsForProperty(
              transitioning_property)) {
        // The property value is animated by this ancestor.
        needs_after_change_style = true;
      }
    }
    if (!needs_after_change_style && !is_inherited &&
        !ancestor_style.HasExplicitInheritance()) {
      // The property value cannot possibly have been inherited as an animated
      // value. No need to continue looking for ancestors.
      break;
    }
  }

  if (!needs_after_change_style) {
    return nullptr;
  }

  CHECK(after_change_style_root);
  return &EnsureAfterChangeStyle(
      state.animating_element, *after_change_style_root,
      state.style_recalc_context, for_starting_style);
}

const ComputedStyle& CSSAnimations::CalculateAfterChangeStyle(
    TransitionUpdateState& state,
    const PropertyHandle* transitioning_property) {
  if (!state.style_recalc_context.has_animating_ancestor) {
    return state.base_style;
  }
  DCHECK(transitioning_property);
  if (!state.after_change_style) {
    state.after_change_style = EnsureAfterChangeStyleIfNecessary(
        state, state.base_style, *transitioning_property,
        /* for_starting_style */ false);
  }
  if (state.after_change_style) {
    return *state.after_change_style;
  }
  return state.base_style;
}

void CSSAnimations::Cancel(const Document& document) {
  const StyleEngine& style_engine = document.GetStyleEngine();
  CHECK(!style_engine.InApplyAnimatedStyle());
  CHECK(!style_engine.InApplyAnimationUpdate());

  for (const auto& running_animation : running_animations_) {
    Animation* animation = running_animation->animation;
    // If a CSS animation with no active fill (e.g., animating `display` on an
    // element whose base style is `display: none`) has already reached the
    // finished state, avoid canceling it so it remains finished and any
    // pending finish notification or `animationend` event can complete.
    // TODO(crbug.com/386304676): Investigate the edge case where a finished
    // CSS animation with a forwards fill (`IsInEffect()`) is canceled before
    // its finished promise has resolved (e.g. during an on-demand style update
    // under `ScriptForbiddenScope`).
    if (animation->CalculateAnimationPlayState() ==
            V8AnimationPlayState::Enum::kFinished &&
        (!animation->effect() || !animation->effect()->IsInEffect())) {
      if (!animation->Inactive() && animation->TimelineInternal()) {
        animation->TimelineInternal()->ScheduleServiceOnNextFrame();
      }
      continue;
    }
    animation->cancel();
    animation->Update(kTimingUpdateOnDemand);
  }

  for (const auto& entry : transitions_) {
    Animation* animation = entry.value->animation;
    if (animation->CalculateAnimationPlayState() ==
        V8AnimationPlayState::Enum::kFinished) {
      // A transition that has already reached its end (either finished on the
      // animation frame and still awaiting removal in
      // `MaybeApplyPendingUpdate()`, or advanced to the after phase during an
      // on-demand timing update) has completed and must not be canceled.
      if (auto* effect = DynamicTo<KeyframeEffect>(animation->effect())) {
        effect->DowngradeToNormal();
      }
      if (!animation->Inactive() && animation->TimelineInternal()) {
        animation->TimelineInternal()->ScheduleServiceOnNextFrame();
      }
    } else {
      animation->cancel();
      animation->Update(kTimingUpdateOnDemand);
    }
  }

  for (auto [attaching_timeline, deferred_timeline] :
       timeline_data_.GetTimelineAttachments()) {
    deferred_timeline->DetachTimeline(attaching_timeline);
  }

  running_animations_.clear();
  transitions_.clear();
  timeline_data_.Clear();
  pending_update_.Clear();
}

void CSSAnimations::TimelineData::SetScrollTimeline(const AtomicString& name,
                                                    ScrollTimeline* timeline) {
  if (timeline == nullptr) {
    scroll_timelines_.erase(name);
  } else {
    scroll_timelines_.Set(name, timeline);
  }
}

void CSSAnimations::TimelineData::SetViewTimeline(const AtomicString& name,
                                                  ViewTimeline* timeline) {
  if (timeline == nullptr) {
    view_timelines_.erase(name);
  } else {
    view_timelines_.Set(name, timeline);
  }
}

void CSSAnimations::TimelineData::SetTimelineAttachment(
    ScrollTimeline* attached_timeline,
    DeferredTimeline* deferred_timeline) {
  if (deferred_timeline == nullptr) {
    timeline_attachments_.erase(attached_timeline);
  } else {
    timeline_attachments_.Set(attached_timeline, deferred_timeline);
  }
}

DeferredTimeline* CSSAnimations::TimelineData::GetTimelineAttachment(
    ScrollTimeline* attached_timeline) {
  auto i = timeline_attachments_.find(attached_timeline);
  return i != timeline_attachments_.end() ? i->value.Get() : nullptr;
}

void CSSAnimations::TimelineData::Trace(blink::Visitor* visitor) const {
  visitor->Trace(scroll_timelines_);
  visitor->Trace(view_timelines_);
  visitor->Trace(deferred_timeline_map_);
  visitor->Trace(timeline_attachments_);
}

namespace {

bool IsCustomPropertyHandle(const PropertyHandle& property) {
  return property.IsCSSCustomProperty();
}

bool IsFontAffectingPropertyHandle(const PropertyHandle& property) {
  if (property.IsCSSCustomProperty()) {
    return false;
  }
  return property.GetCSSProperty().AffectsFont();
}

bool IsLineHeightPropertyHandle(const PropertyHandle& property) {
  return property == PropertyHandle(GetCSSPropertyLineHeight());
}

bool IsZoomPropertyHandle(const PropertyHandle& property) {
  return property == PropertyHandle(GetCSSPropertyZoom());
}

bool IsHighPriorityPropertyHandle(const PropertyHandle& property) {
  if (property.IsCSSCustomProperty()) {
    return false;
  }
  const CSSProperty& css_property = property.GetCSSProperty();
  if (!IsHighPriority(css_property.PropertyID())) {
    return false;
  }
  // Font-affecting properties are handled separately (only invalidating base
  // style when font-relative units are present).
  if (css_property.AffectsFont()) {
    return false;
  }
  switch (css_property.PropertyID()) {
    // Handled separately in CanReuseBaseComputedStyle() behind its feature
    // flag.
    case CSSPropertyID::kZoom:
    // Color resolves currentcolor at used-value time, except when accent-color
    // depends on currentcolor (handled separately via
    // IsAnimatingColorProperty()).
    case CSSPropertyID::kColor:
    case CSSPropertyID::kInternalVisitedColor:
      return false;
    default:
      return true;
  }
}

bool IsColorPropertyHandle(const PropertyHandle& property) {
  return property == PropertyHandle(GetCSSPropertyColor());
}

bool IsDisplayPropertyHandle(const PropertyHandle& property) {
  return property == PropertyHandle(GetCSSPropertyDisplay());
}

void AdoptActiveAnimationInterpolations(
    EffectStack* effect_stack,
    CSSAnimationUpdate& update,
    const HeapVector<Member<const InertEffect>>* new_animations,
    const HeapHashSet<Member<const Animation>>* suppressed_animations) {
  ActiveInterpolationsMap interpolations(EffectStack::ActiveInterpolations(
      effect_stack, new_animations, suppressed_animations,
      KeyframeEffect::kDefaultPriority));
  update.AdoptActiveInterpolationsForAnimations(interpolations);
}

}  // namespace

void CSSAnimations::CalculateAnimationActiveInterpolations(
    CSSAnimationUpdate& update,
    const Element& animating_element) {
  ElementAnimations* element_animations =
      animating_element.GetElementAnimations();
  EffectStack* effect_stack =
      element_animations ? &element_animations->GetEffectStack() : nullptr;

  if (update.NewAnimations().empty() && update.SuppressedAnimations().empty()) {
    AdoptActiveAnimationInterpolations(effect_stack, update, nullptr, nullptr);
    return;
  }

  HeapVector<Member<const InertEffect>> new_effects;
  for (const auto& new_animation : update.NewAnimations())
    new_effects.push_back(new_animation.effect);

  // Animations with updates use a temporary InertEffect for the current frame.
  for (const auto& updated_animation : update.AnimationsWithUpdates())
    new_effects.push_back(updated_animation.effect);

  AdoptActiveAnimationInterpolations(effect_stack, update, &new_effects,
                                     &update.SuppressedAnimations());
}

void CSSAnimations::CalculateTransitionActiveInterpolations(
    CSSAnimationUpdate& update,
    const Element& animating_element) {
  ElementAnimations* element_animations =
      animating_element.GetElementAnimations();
  EffectStack* effect_stack =
      element_animations ? &element_animations->GetEffectStack() : nullptr;

  ActiveInterpolationsMap active_interpolations_for_transitions;
  if (update.NewTransitions().empty() &&
      update.CancelledTransitions().empty()) {
    active_interpolations_for_transitions = EffectStack::ActiveInterpolations(
        effect_stack, nullptr, nullptr, KeyframeEffect::kTransitionPriority);
  } else {
    HeapVector<Member<const InertEffect>> new_transitions;
    for (const auto& entry : update.NewTransitions())
      new_transitions.push_back(entry.value->effect.Get());

    HeapHashSet<Member<const Animation>> cancelled_animations =
        CreateCancelledTransitionsSet(element_animations, update);

    active_interpolations_for_transitions = EffectStack::ActiveInterpolations(
        effect_stack, &new_transitions, &cancelled_animations,
        KeyframeEffect::kTransitionPriority);
  }

  const ActiveInterpolationsMap& animations =
      update.ActiveInterpolationsForAnimations();
  // Properties being animated by animations don't get values from transitions
  // applied.
  if (!animations.empty() && !active_interpolations_for_transitions.empty()) {
    for (const auto& entry : animations)
      active_interpolations_for_transitions.erase(entry.key);
  }

  update.AdoptActiveInterpolationsForTransitions(
      active_interpolations_for_transitions);
}

CSSAnimations::AnimationEventDelegate::AnimationEventDelegate(
    Element* animation_target,
    const AtomicString& name,
    Timing::Phase previous_phase,
    std::optional<double> previous_iteration)
    : animation_target_(animation_target),
      event_target_(
          &EventPath::EventTargetRespectingTargetRules(*animation_target)),
      name_(name),
      previous_phase_(previous_phase),
      previous_iteration_(previous_iteration) {}

EventTarget* CSSAnimations::AnimationEventDelegate::GetEventTarget() const {
  DCHECK(!animation_target_->isConnected() ||
         event_target_.Get() ==
             &EventPath::EventTargetRespectingTargetRules(*animation_target_));
  return event_target_.Get();
}

void CSSAnimations::AnimationEventDelegate::MaybeDispatch(
    Document::ListenerType listener_type,
    const AtomicString& event_name,
    const AnimationTimeDelta& elapsed_time,
    Animation* animation) {
  if (animation_target_->GetDocument().HasListenerType(listener_type)) {
    String pseudo_element_name =
        PseudoElement::PseudoElementNameForEvents(animation_target_);
    AnimationEvent* event = AnimationEvent::Create(
        event_name, name_, elapsed_time, pseudo_element_name, animation);

    EventTarget* event_target = GetEventTarget();
    if (!event_target) {
      // TODO(crbug.com/1483390): Investigate why event target may be null.
      // This condition only appears to be possible for a disposed pseudo-
      // element. Though in this case, any attached CSS animations should be
      // canceled. This workaround is safe since there is no originating
      // element to listen to the event.
      return;
    }

    event->SetTarget(event_target);
    GetDocument().EnqueueAnimationFrameEvent(event);
  }
}

bool CSSAnimations::AnimationEventDelegate::RequiresIterationEvents(
    const AnimationEffect& animation_node) {
  return GetDocument().HasListenerType(Document::kAnimationIterationListener);
}

void CSSAnimations::AnimationEventDelegate::OnEventCondition(
    const AnimationEffect& animation_node,
    Timing::Phase current_phase) {
  const std::optional<double> current_iteration =
      animation_node.CurrentIteration();

  Animation* animation = animation_node.GetAnimation();

  // See http://drafts.csswg.org/css-animations-2/#event-dispatch
  // When multiple events are dispatched for a single phase transition,
  // the animationstart event is to be dispatched before the animationend
  // event.

  // The following phase transitions trigger an animationstart event:
  //   idle or before --> active or after
  //   after --> active or before
  const bool phase_change = previous_phase_ != current_phase;
  const bool was_idle_or_before = (previous_phase_ == Timing::kPhaseNone ||
                                   previous_phase_ == Timing::kPhaseBefore);
  const bool is_active_or_after = (current_phase == Timing::kPhaseActive ||
                                   current_phase == Timing::kPhaseAfter);
  const bool is_active_or_before = (current_phase == Timing::kPhaseActive ||
                                    current_phase == Timing::kPhaseBefore);
  const bool was_after = (previous_phase_ == Timing::kPhaseAfter);
  if (phase_change && ((was_idle_or_before && is_active_or_after) ||
                       (was_after && is_active_or_before))) {
    AnimationTimeDelta elapsed_time =
        was_after ? IntervalEnd(animation_node) : IntervalStart(animation_node);
    MaybeDispatch(Document::kAnimationStartListener,
                  event_type_names::kAnimationstart, elapsed_time, animation);
  }

  // The following phase transitions trigger an animationend event:
  //   idle, before or active--> after
  //   active or after--> before
  const bool was_active_or_after = (previous_phase_ == Timing::kPhaseActive ||
                                    previous_phase_ == Timing::kPhaseAfter);
  const bool is_after = (current_phase == Timing::kPhaseAfter);
  const bool is_before = (current_phase == Timing::kPhaseBefore);
  if (phase_change && (is_after || (was_active_or_after && is_before))) {
    AnimationTimeDelta elapsed_time =
        is_after ? IntervalEnd(animation_node) : IntervalStart(animation_node);
    MaybeDispatch(Document::kAnimationEndListener,
                  event_type_names::kAnimationend, elapsed_time, animation);
  }

  // The following phase transitions trigger an animationcalcel event:
  //   not idle and not after --> idle
  if (phase_change && current_phase == Timing::kPhaseNone &&
      previous_phase_ != Timing::kPhaseAfter) {
    // TODO(crbug.com/1059968): Determine if animation direction or playback
    // rate factor into the calculation of the elapsed time.
    AnimationTimeDelta cancel_time = animation_node.GetCancelTime();
    MaybeDispatch(Document::kAnimationCancelListener,
                  event_type_names::kAnimationcancel, cancel_time, animation);
  }

  if (!phase_change && current_phase == Timing::kPhaseActive &&
      previous_iteration_ != current_iteration) {
    // We fire only a single event for all iterations that terminate
    // between a single pair of samples. See http://crbug.com/275263. For
    // compatibility with the existing implementation, this event uses
    // the elapsedTime for the first iteration in question.
    DCHECK(previous_iteration_ && current_iteration);
    const AnimationTimeDelta elapsed_time =
        IterationElapsedTime(animation_node, previous_iteration_.value());
    MaybeDispatch(Document::kAnimationIterationListener,
                  event_type_names::kAnimationiteration, elapsed_time,
                  animation);
  }

  previous_iteration_ = current_iteration;
  previous_phase_ = current_phase;
}

void CSSAnimations::AnimationEventDelegate::Trace(Visitor* visitor) const {
  visitor->Trace(animation_target_);
  visitor->Trace(event_target_);
  AnimationEffect::EventDelegate::Trace(visitor);
}

CSSAnimations::TransitionEventDelegate::TransitionEventDelegate(
    Element* transition_target,
    const PropertyHandle& property,
    Timing::Phase previous_phase)
    : property_(property),
      transition_target_(transition_target),
      event_target_(
          &EventPath::EventTargetRespectingTargetRules(*transition_target)),
      previous_phase_(previous_phase) {}

EventTarget* CSSAnimations::TransitionEventDelegate::GetEventTarget() const {
  DCHECK(!transition_target_->isConnected() ||
         event_target_.Get() ==
             &EventPath::EventTargetRespectingTargetRules(*transition_target_));
  return event_target_.Get();
}

void CSSAnimations::TransitionEventDelegate::OnEventCondition(
    const AnimationEffect& animation_node,
    Timing::Phase current_phase) {
  if (current_phase == previous_phase_)
    return;

  Animation* animation = animation_node.GetAnimation();

  if (GetDocument().HasListenerType(Document::kTransitionRunListener)) {
    if (previous_phase_ == Timing::kPhaseNone) {
      EnqueueEvent(
          event_type_names::kTransitionrun,
          StartTimeFromDelay(animation_node.NormalizedTiming().start_delay),
          animation);
    }
  }

  if (GetDocument().HasListenerType(Document::kTransitionStartListener)) {
    if ((current_phase == Timing::kPhaseActive ||
         current_phase == Timing::kPhaseAfter) &&
        (previous_phase_ == Timing::kPhaseNone ||
         previous_phase_ == Timing::kPhaseBefore)) {
      EnqueueEvent(
          event_type_names::kTransitionstart,
          StartTimeFromDelay(animation_node.NormalizedTiming().start_delay),
          animation);
    } else if ((current_phase == Timing::kPhaseActive ||
                current_phase == Timing::kPhaseBefore) &&
               previous_phase_ == Timing::kPhaseAfter) {
      // If the transition is progressing backwards it is considered to have
      // started at the end position.
      EnqueueEvent(event_type_names::kTransitionstart,
                   animation_node.NormalizedTiming().iteration_duration,
                   animation);
    }
  }

  if (GetDocument().HasListenerType(Document::kTransitionEndListener)) {
    if (current_phase == Timing::kPhaseAfter &&
        (previous_phase_ == Timing::kPhaseActive ||
         previous_phase_ == Timing::kPhaseBefore ||
         previous_phase_ == Timing::kPhaseNone)) {
      EnqueueEvent(event_type_names::kTransitionend,
                   animation_node.NormalizedTiming().iteration_duration,
                   animation);
    } else if (current_phase == Timing::kPhaseBefore &&
               (previous_phase_ == Timing::kPhaseActive ||
                previous_phase_ == Timing::kPhaseAfter)) {
      // If the transition is progressing backwards it is considered to have
      // ended at the start position.
      EnqueueEvent(
          event_type_names::kTransitionend,
          StartTimeFromDelay(animation_node.NormalizedTiming().start_delay),
          animation);
    }
  }

  if (GetDocument().HasListenerType(Document::kTransitionCancelListener)) {
    if (current_phase == Timing::kPhaseNone &&
        previous_phase_ != Timing::kPhaseAfter) {
      // Per the css-transitions-2 spec, transitioncancel is fired with the
      // "active time of the animation at the moment it was cancelled,
      // calculated using a fill mode of both".
      std::optional<AnimationTimeDelta> cancel_active_time =
          TimingCalculations::CalculateActiveTime(
              animation_node.NormalizedTiming(), Timing::FillMode::BOTH,
              animation_node.LocalTime(), previous_phase_);
      // Being the FillMode::BOTH the only possibility to get a null
      // cancel_active_time is that previous_phase_ is kPhaseNone. This cannot
      // happen because we know that current_phase == kPhaseNone and
      // current_phase != previous_phase_ (see early return at the beginning).
      DCHECK(cancel_active_time);
      EnqueueEvent(event_type_names::kTransitioncancel,
                   cancel_active_time.value(), animation);
    }
  }

  previous_phase_ = current_phase;
}

void CSSAnimations::TransitionEventDelegate::EnqueueEvent(
    const AtomicString& type,
    const AnimationTimeDelta& elapsed_time,
    Animation* animation) {
  String property_name =
      property_.IsCSSCustomProperty()
          ? property_.CustomPropertyName()
          : property_.GetCSSProperty().GetPropertyNameString();
  String pseudo_element =
      PseudoElement::PseudoElementNameForEvents(transition_target_);
  TransitionEvent* event = TransitionEvent::Create(
      type, property_name, elapsed_time, pseudo_element, animation);
  event->SetTarget(GetEventTarget());
  GetDocument().EnqueueAnimationFrameEvent(event);
}

void CSSAnimations::TransitionEventDelegate::Trace(Visitor* visitor) const {
  visitor->Trace(transition_target_);
  visitor->Trace(event_target_);
  AnimationEffect::EventDelegate::Trace(visitor);
}

const StylePropertyShorthand& CSSAnimations::PropertiesForTransitionAll(
    bool with_discrete,
    const ExecutionContext* execution_context) {
  if (with_discrete) [[unlikely]] {
    return PropertiesForTransitionAllDiscrete(execution_context);
  }
  return PropertiesForTransitionAllNormal(execution_context);
}

// Properties that affect animations are not allowed to be affected by
// animations.
// https://w3.org/TR/web-animations-1/#animating-properties
bool CSSAnimations::IsAnimationAffectingProperty(const CSSProperty& property) {
  return kAnimationAffectingProperties.Has(property.PropertyID());
}

bool CSSAnimations::IsAffectedByKeyframesFromScope(
    const Element& element,
    const TreeScope& tree_scope) {
  // Animated elements are affected by @keyframes rules from the same scope
  // and from their shadow sub-trees if they are shadow hosts.
  if (element.GetTreeScope() == tree_scope)
    return true;
  if (!IsShadowHost(element))
    return false;
  if (tree_scope.RootNode() == tree_scope.GetDocument())
    return false;
  return To<ShadowRoot>(tree_scope.RootNode()).host() == element;
}

bool CSSAnimations::IsAnimatingCustomProperties(
    const ElementAnimations* element_animations) {
  return element_animations &&
         element_animations->GetEffectStack().AffectsProperties(
             IsCustomPropertyHandle);
}

bool CSSAnimations::IsAnimatingStandardProperties(
    const ElementAnimations* element_animations,
    const CSSBitset* bitset,
    KeyframeEffect::Priority priority) {
  if (!element_animations || !bitset)
    return false;
  return element_animations->GetEffectStack().AffectsProperties(*bitset,
                                                                priority);
}

bool CSSAnimations::IsAnimatingFontAffectingProperties(
    const ElementAnimations* element_animations) {
  return element_animations &&
         element_animations->GetEffectStack().AffectsProperties(
             IsFontAffectingPropertyHandle);
}

bool CSSAnimations::IsAnimatingLineHeightProperty(
    const ElementAnimations* element_animations) {
  return element_animations &&
         element_animations->GetEffectStack().AffectsProperties(
             IsLineHeightPropertyHandle);
}

bool CSSAnimations::IsAnimatingZoomProperty(
    const ElementAnimations* element_animations) {
  return element_animations &&
         element_animations->GetEffectStack().AffectsProperties(
             IsZoomPropertyHandle);
}

bool CSSAnimations::IsAnimatingHighPriorityProperties(
    const ElementAnimations* element_animations) {
  return element_animations &&
         element_animations->GetEffectStack().AffectsProperties(
             IsHighPriorityPropertyHandle);
}

bool CSSAnimations::IsAnimatingColorProperty(
    const ElementAnimations* element_animations) {
  return element_animations &&
         element_animations->GetEffectStack().AffectsProperties(
             IsColorPropertyHandle);
}

bool CSSAnimations::IsAnimatingRevert(
    const ElementAnimations* element_animations) {
  return element_animations && element_animations->GetEffectStack().HasRevert();
}

bool CSSAnimations::IsAnimatingDisplayProperty(
    const ElementAnimations* element_animations) {
  return element_animations &&
         element_animations->GetEffectStack().AffectsProperties(
             IsDisplayPropertyHandle);
}

void CSSAnimations::Trace(Visitor* visitor) const {
  visitor->Trace(timeline_data_);
  visitor->Trace(transitions_);
  visitor->Trace(pending_update_);
  visitor->Trace(running_animations_);
  visitor->Trace(previous_active_interpolations_for_animations_);
}

void CSSAnimations::RunningAnimation::Trace(Visitor* visitor) const {
  visitor->Trace(animation);
  visitor->Trace(style_rule);
}

}  // namespace blink
