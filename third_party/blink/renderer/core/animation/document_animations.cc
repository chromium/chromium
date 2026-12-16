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

#include "third_party/blink/renderer/core/animation/document_animations.h"

#include <algorithm>

#include "cc/animation/animation_host.h"
#include "cc/animation/animation_timeline.h"
#include "third_party/blink/public/platform/platform.h"
#include "third_party/blink/renderer/core/animation/animation_clock.h"
#include "third_party/blink/renderer/core/animation/animation_timeline.h"
#include "third_party/blink/renderer/core/animation/animation_trigger.h"
#include "third_party/blink/renderer/core/animation/css/css_animation.h"
#include "third_party/blink/renderer/core/animation/keyframe_effect.h"
#include "third_party/blink/renderer/core/animation/pending_animations.h"
#include "third_party/blink/renderer/core/animation/worklet_animation_controller.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/named_animation_trigger_map.h"
#include "third_party/blink/renderer/core/dom/scripted_animation_controller.h"
#include "third_party/blink/renderer/core/dom/tree_scope.h"
#include "third_party/blink/renderer/core/execution_context/agent.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/layout/layout_box.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/layout/physical_box_fragment.h"
#include "third_party/blink/renderer/core/page/chrome_client.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/page/page_animator.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/scheduler/public/event_loop.h"

namespace blink {

namespace {

void UpdateAnimationTiming(
    Document& document,
    const HeapHashSet<WeakMember<AnimationTimeline>>& timelines,
    TimingUpdateReason reason) {
  HeapVector<Member<AnimationTimeline>> timelines_to_service(timelines);
  for (auto& timeline : timelines_to_service) {
    timeline->ServiceAnimations(reason);
  }
  document.GetWorkletAnimationController().UpdateAnimationTimings(reason);
}
}  // namespace

// static
void DocumentAnimations::FindRelevantTriggerAttachments(
    CSSAnimation& animation,
    TriggerScopedNameMap& global_trigger_map,
    TriggerAttachmentMap& relevant_attachments_out) {
  const Member<const StyleTriggerAttachmentVector>&
      animation_trigger_attachments = animation.GetTriggerAttachments();
  if (!animation_trigger_attachments) {
    return;
  }

  const Element* owning_element = animation.OwningElement();
  if (!owning_element) {
    return;
  }

  // Map to accumulate triggers defined on elements in the ancestry of the
  // owning element. These are to be checked first before looking at the global
  // list.
  TriggerScopedNameMap* ancestor_trigger_map =
      MakeGarbageCollected<TriggerScopedNameMap>();

  const Element* element = owning_element;
  while (element) {
    if (NamedAnimationTriggerMap* element_named_triggers =
            element->NamedTriggers()) {
      for (const auto& named_trigger : element_named_triggers->Keys()) {
        TriggerScopedName* trigger_scoped_name =
            ToTriggerScopedName(*named_trigger, *element);
        // Within the ancestry, the nearest ancestor with the name is selected,
        // so keep the first entry found. insert() no-ops when the key is
        // already present, matching that "skip if already found" semantics in a
        // single lookup.
        ancestor_trigger_map->insert(trigger_scoped_name, element);
      }
    }

    element = element->parentElement();
  }

  const auto add_relevant_trigger =
      [&](const Element* source, TriggerScopedName* trigger_scoped_name,
          const StyleTriggerAttachment* attachment) {
        AnimationTrigger* trigger =
            source->NamedTrigger(trigger_scoped_name->GetScopedName());
        DCHECK(trigger);
        relevant_attachments_out.Set(trigger_scoped_name,
                                     std::make_pair(trigger, attachment));
      };

  for (const auto& attachment : *animation_trigger_attachments) {
    TriggerScopedName* trigger_scoped_name =
        ToTriggerScopedName(*attachment->TriggerName(), *owning_element);

    auto it = ancestor_trigger_map->find(trigger_scoped_name);
    if (it != ancestor_trigger_map->end()) {
      add_relevant_trigger(it->value, trigger_scoped_name, attachment);
      continue;
    }

    // If we didn't find a name in the ancestry, search the global map.
    it = global_trigger_map.find(trigger_scoped_name);
    if (it != global_trigger_map.end()) {
      add_relevant_trigger(it->value, trigger_scoped_name, attachment);
    }
  }
}

// static
void DocumentAnimations::UpdateTriggerAttachments(
    CSSAnimation& animation,
    const TriggerAttachmentMap& relevant_attachments) {
  HeapHashMap<Member<const TriggerScopedName>, Member<AnimationTrigger>>
      named_trigger_attachments_copy;
  // Clear old trigger associations. Associations that are still relevant will
  // get added below.
  animation.NamedTriggerAttachments().swap(named_trigger_attachments_copy);

  const auto& relevant_attachment_values = relevant_attachments.Values();
  // Remove obsolete triggers.
  for (const auto& [scope, trigger] : named_trigger_attachments_copy) {
    // As only a single trigger is allowed per animation, we need to first
    // remove obsolete triggers before relevant triggers can be attached.
    if (std::any_of(
            relevant_attachment_values.begin(),
            relevant_attachment_values.end(),
            [&](const std::pair<Member<AnimationTrigger>,
                                Member<const StyleTriggerAttachment>>& pair) {
              return pair.first == trigger;
            })) {
      continue;
    }

    trigger->removeAnimation(&animation);
  }

  for (const auto& [scope, trigger_attachment] : relevant_attachments) {
    AnimationTrigger* trigger = trigger_attachment.first;
    const StyleTriggerAttachment* attachment = trigger_attachment.second;

    animation.SetNamedTriggerAttachment(scope, trigger);
    attachment->Attach(*trigger, *scope, animation);
  }
}

DocumentAnimations::DocumentAnimations(Document* document)
    : document_(document) {}

void DocumentAnimations::AddTimeline(AnimationTimeline& timeline) {
  timelines_.insert(&timeline);
}

void DocumentAnimations::UpdateAnimationTimingForAnimationFrame() {
  // https://w3.org/TR/web-animations-1/#timelines
  ScriptedAnimationController& controller =
      document_->GetScriptedAnimationController();

  // 1. Update the current time of all timelines associated with doc passing now
  //    as the timestamp.
  wtf_size_t start_index = controller.EventQueueSize();
  UpdateAnimationTiming(*document_, timelines_, kTimingUpdateForAnimationFrame);
  controller.SortAnimationEvents(start_index);

  // 2. Remove replaced animations for doc.
  ReplaceableAnimationsMap replaceable_animations_map;
  for (auto& timeline : timelines_)
    timeline->getReplaceableAnimations(&replaceable_animations_map);
  RemoveReplacedAnimations(&replaceable_animations_map);

  // 3. Perform a microtask checkpoint
  // This is to ensure that any microtasks queued up as a result of resolving or
  // rejecting Promise objects as part of updating timelines run their callbacks
  // prior to dispatching animation events and generating the next main frame.
  start_index = controller.EventQueueSize();
  document_->GetAgent().event_loop()->PerformMicrotaskCheckpoint();
  controller.SortAnimationEvents(start_index);
}

bool DocumentAnimations::NeedsAnimationTimingUpdate() {
  for (auto& timeline : timelines_) {
    if (timeline->HasOutdatedAnimation() ||
        timeline->NeedsAnimationTimingUpdate())
      return true;
  }
  return false;
}

void DocumentAnimations::UpdateAnimationTimingIfNeeded() {
  if (NeedsAnimationTimingUpdate())
    UpdateAnimationTiming(*document_, timelines_, kTimingUpdateOnDemand);
}

void DocumentAnimations::ExecutePendingCompositorTriggerNotifications() {
  // Iterate over a copy, as any triggers constructed while executing the
  // notifications are added to `triggers_`.
  HeapVector<Member<AnimationTrigger>> triggers(triggers_);
  for (AnimationTrigger* trigger : triggers) {
    trigger->ExecutePendingCompositorNotifications();
  }
}

void DocumentAnimations::UpdateAnimations(
    DocumentLifecycle::LifecycleState required_lifecycle_state,
    const PaintArtifactCompositor* paint_artifact_compositor,
    bool compositor_properties_updated) {
  DCHECK(document_->Lifecycle().GetState() >= required_lifecycle_state);

  if (compositor_properties_updated)
    MarkPendingIfCompositorPropertyAnimationChanges(paint_artifact_compositor);

  if (document_->GetPendingAnimations().Update(paint_artifact_compositor)) {
    DCHECK(document_->View());
    document_->View()->ScheduleAnimation(cc::BeginMainFrameReason::kAnimation);
  }

  UpdateCompositorAnimationTriggers(paint_artifact_compositor);

  document_->GetWorkletAnimationController().UpdateAnimationStates();
  document_->GetFrame()->ScheduleNextServiceForPostLayoutSnapshotClients();
  for (auto& timeline : timelines_) {
    // ScrollSnapshotTimelines are already handled as PostLayoutSnapshotClients
    // above.
    if (!timeline->IsScrollSnapshotTimeline()) {
      timeline->ScheduleNextService();
    }
  }
}

void DocumentAnimations::MarkPendingIfCompositorPropertyAnimationChanges(
    const PaintArtifactCompositor* paint_artifact_compositor) {
  for (auto& timeline : timelines_) {
    timeline->MarkPendingIfCompositorPropertyAnimationChanges(
        paint_artifact_compositor);
  }
}

size_t DocumentAnimations::GetAnimationsCount() {
  wtf_size_t total_animations_count = 0;
  if (document_->View()) {
    if (document_->View()->GetCompositorAnimationHost()) {
      for (auto& timeline : timelines_) {
        if (timeline->HasAnimations())
          total_animations_count += timeline->AnimationsNeedingUpdateCount();
      }
    }
  }
  return total_animations_count;
}

void DocumentAnimations::MarkAnimationsCompositorPending() {
  for (auto& timeline : timelines_)
    timeline->MarkAnimationsCompositorPending();
}

void DocumentAnimations::CancelCompositorAnimationsAndMarkForRestart() {
  for (auto& timeline : timelines_) {
    for (const auto& animation : timeline->GetAnimations()) {
      animation->RestartAnimationOnCompositor();
      animation->CancelAnimationOnCompositor();
    }
  }
}

HeapVector<Member<Animation>> DocumentAnimations::getAnimations(
    const TreeScope& tree_scope) {
  // This method implements the Document::getAnimations method defined in the
  // web-animations-1 spec.
  // https://w3.org/TR/web-animations-1/#extensions-to-the-documentorshadowroot-interface-mixin
  document_->UpdateStyleAndLayoutTree();
  HeapVector<Member<Animation>> animations;
  if (document_->GetPage())
    animations = document_->GetPage()->Animator().GetAnimations(tree_scope);
  else
    GetAnimationsTargetingTreeScope(animations, tree_scope);

  std::sort(animations.begin(), animations.end(), Animation::CompareAnimations);
  return animations;
}

void SVGImageAnimationsToReset::Trace(Visitor* visitor) const {
  visitor->Trace(animations_to_resume_);
}

void SVGImageAnimationsToReset::Clear() {
  animations_to_resume_.clear();
}

void SVGImageAnimationsToReset::Add(CSSAnimation& animation) {
  animations_to_resume_.push_back(animation);
}

void SVGImageAnimationsToReset::Resume() {
  HeapVector<Member<CSSAnimation>> animations_to_resume;
  animations_to_resume.swap(animations_to_resume_);
  for (CSSAnimation* animation : animations_to_resume) {
    if (!animation || animation->ReplaceStateRemoved() ||
        !animation->effect()) {
      continue;
    }
    animation->Unpause();
  }
}

bool SVGImageAnimationsToReset::HasAnimationForTesting(
    const CSSAnimation& animation) const {
  for (const CSSAnimation* animation_to_resume : animations_to_resume_) {
    if (animation_to_resume == &animation) {
      return true;
    }
  }
  return false;
}

void DocumentAnimations::PrepareAnimationsForSVGImageReset(
    SVGImageAnimationsToReset& animations_to_reset) {
  DCHECK(document_);
  DCHECK(document_->View());
  DCHECK(document_->GetFrame());
  DCHECK(document_->GetFrame()->GetChromeClient().IsIsolatedSVGChromeClient());

  // Called only from the isolated SVG image reset path. Rewind CSS animations
  // to time=0 and collect the ones that were running so the caller can resume
  // them later. Explicitly paused animations keep their paused state and are
  // not collected for resuming.
  animations_to_reset.Clear();
  for (auto& timeline : timelines_) {
    for (const auto& animation : timeline->GetAnimations()) {
      auto* css_animation = DynamicTo<CSSAnimation>(animation.Get());
      if (!css_animation || css_animation->ReplaceStateRemoved() ||
          !css_animation->effect()) {
        continue;
      }
      const bool should_resume_after_paint = !css_animation->Paused();
      css_animation->SetCurrentTimeInternal(AnimationTimeDelta());
      if (should_resume_after_paint) {
        css_animation->pause();
        animations_to_reset.Add(*css_animation);
      }
    }
  }
}

void DocumentAnimations::DetachCompositorTimelines() {
  if (!Platform::Current()->IsThreadedAnimationEnabled() ||
      !document_->GetSettings()->GetAcceleratedCompositingEnabled() ||
      !document_->GetPage())
    return;

  for (auto& timeline : timelines_) {
    cc::AnimationTimeline* compositor_timeline = timeline->CompositorTimeline();
    if (!compositor_timeline)
      continue;

    if (cc::AnimationHost* host =
            document_->GetPage()->GetChromeClient().GetCompositorAnimationHost(
                *document_->GetFrame())) {
      host->DetachAnimationTimeline(compositor_timeline);
    }
  }
}

void DocumentAnimations::DetachCompositorTriggers() {
  if (!Platform::Current()->IsThreadedAnimationEnabled() ||
      !document_->GetSettings()->GetAcceleratedCompositingEnabled() ||
      !document_->GetPage()) {
    return;
  }

  for (auto& trigger : triggers_) {
    cc::AnimationTrigger* compositor_trigger = trigger->CompositorTrigger();
    if (!compositor_trigger) {
      continue;
    }

    if (cc::AnimationHost* host =
            document_->GetPage()->GetChromeClient().GetCompositorAnimationHost(
                *document_->GetFrame())) {
      host->DetachTrigger(compositor_trigger);
    }
  }
}

void DocumentAnimations::Trace(Visitor* visitor) const {
  visitor->Trace(document_);
  visitor->Trace(timelines_);
  visitor->Trace(triggers_);
  visitor->Trace(css_animations_needing_trigger_attachment_);
  visitor->Trace(global_deferred_timelines_by_scope_);
}

DeferredTimeline& DocumentAnimations::GetGlobalDeferredTimeline(
    const TreeScope& tree_scope,
    const AtomicString& name) {
  auto result =
      global_deferred_timelines_by_scope_.insert(&tree_scope, nullptr);
  if (result.is_new_entry) {
    result.stored_value->value =
        MakeGarbageCollected<TreeScopeDeferredTimelineMap>();
  }
  return *result.stored_value->value->Map().Find(*document_, name);
}

DeferredTimeline* DocumentAnimations::FindExistingGlobalDeferredTimeline(
    const TreeScope& tree_scope,
    const AtomicString& name) const {
  auto it = global_deferred_timelines_by_scope_.find(&tree_scope);
  if (it == global_deferred_timelines_by_scope_.end() || !it->value) {
    return nullptr;
  }
  return it->value->Map().FindExisting(name);
}

void DocumentAnimations::GetAnimationsTargetingTreeScope(
    HeapVector<Member<Animation>>& animations,
    const TreeScope& tree_scope) {
  // This method follows the timelines in a given docmuent and append all the
  // animations to the reference animations.
  for (auto& timeline : timelines_) {
    for (const auto& animation : timeline->GetAnimations()) {
      if (animation->ReplaceStateRemoved())
        continue;
      if (!animation->effect() || (!animation->effect()->IsCurrent() &&
                                   !animation->effect()->IsInEffect())) {
        continue;
      }
      auto* effect = DynamicTo<KeyframeEffect>(animation->effect());
      Element* target = effect->target();
      if (!target || !target->isConnected())
        continue;
      Element* effect_target = effect->EffectTarget();
      if (effect_target && effect_target != target &&
          effect->pseudoElement().empty()) {
        // When target() was sanitized to the host for an internal user-agent
        // shadow element (effect_target != target with no pseudoElement), scope
        // the animation to the connected effect_target so it is not exposed on
        // the host (even if effect_target is subsequently detached).
        if (!effect_target->isConnected() ||
            &tree_scope != &effect_target->GetTreeScope()) {
          continue;
        }
      } else if (effect_target && effect_target->IsPseudoElement() &&
                 effect_target->isConnected()) {
        // Connected pseudo-elements (including ones inside a user-agent shadow
        // tree) are scoped to effect_target's TreeScope. Disconnected
        // pseudo-elements are adopted into Document by PseudoElement::Dispose()
        // (and CSS animations on detached UA shadow elements are canceled on
        // detach), so disconnected pseudo-elements fall through to
        // target->GetTreeScope() to preserve author shadow-root scoping.
        if (&tree_scope != &effect_target->GetTreeScope()) {
          continue;
        }
      } else if (&tree_scope != &target->GetTreeScope()) {
        continue;
      }
      animations.push_back(animation);
    }
  }
}

void DocumentAnimations::RemoveReplacedAnimations(
    DocumentAnimations::ReplaceableAnimationsMap* replaceable_animations_map) {
  HeapVector<Member<Animation>> animations_to_remove;
  for (auto& elem_it : *replaceable_animations_map) {
    GCedHeapVector<Member<Animation>>* animations = elem_it.value;

    // Only elements with multiple animations in the replaceable state need to
    // be checked.
    if (animations->size() == 1)
      continue;

    // By processing in decreasing order by priority, we can perform a single
    // pass for discovery of replaced properties.
    std::sort(animations->begin(), animations->end(),
              Animation::CompareAnimations);
    PropertyHandleSet replaced_properties;
    for (auto anim_it = animations->rbegin(); anim_it != animations->rend();
         anim_it++) {
      // Remaining conditions for removal:
      // * has a replace state of active,  and
      // * for which there exists for each target property of every animation
      //   effect associated with animation, an animation effect associated with
      //   a replaceable animation with a higher composite order than animation
      //   that includes the same target property.

      // Only active animations can be removed. We still need to go through
      // the process of iterating over properties if not removable to update
      // the set of properties being replaced.
      bool replace = (*anim_it)->ReplaceStateActive();
      for (const auto& property :
           To<KeyframeEffect>((*anim_it)->effect())->Model()->Properties()) {
        auto inserted = replaced_properties.insert(property);
        if (inserted.is_new_entry) {
          // Top-most compositor order animation affecting this property.
          replace = false;
        }
      }
      if (replace)
        animations_to_remove.push_back(*anim_it);
    }
  }
  scheduler::EventLoop* event_loop = document_->GetAgent().event_loop();

  // The list of animations for removal is constructed in reverse composite
  // ordering for efficiency. Flip the ordering to ensure that events are
  // dispatched in composite order.  Queue as a microtask so that the finished
  // event is dispatched ahead of the remove event.
  for (auto it = animations_to_remove.rbegin();
       it != animations_to_remove.rend(); it++) {
    Animation* animation = *it;
    event_loop->EnqueueMicrotask(BindOnce(&Animation::RemoveReplacedAnimation,
                                          WrapWeakPersistent(animation)));
  }
}

void DocumentAnimations::AddAnimationTrigger(AnimationTrigger& trigger) {
  triggers_.insert(&trigger);
}

void DocumentAnimations::UpdateCompositorAnimationTriggers(
    const PaintArtifactCompositor* paint_artifact_compositor) {
  if (!RuntimeEnabledFeatures::AnimationTriggerEnabled() ||
      !Platform::Current()->IsThreadedAnimationEnabled()) {
    return;
  }

  // Creating a compositor trigger can resolve style-dependent timeline
  // offsets, which can synchronously recalculate slot assignments and update
  // style. Triggers constructed by that style update are added to `triggers_`,
  // so iterate over a copy.
  HeapVector<Member<AnimationTrigger>> triggers(triggers_);
  for (AnimationTrigger* trigger : triggers) {
    trigger->UpdateCompositorTrigger(paint_artifact_compositor);
  }
}

void DocumentAnimations::UpdateAnimationTriggerAttachments() {
  if (!document_->GetLayoutView()) {
    return;
  }

  HeapHashSet<WeakMember<CSSAnimation>>
      css_animations_needing_trigger_attachment;
  css_animations_needing_trigger_attachment.swap(
      css_animations_needing_trigger_attachment_);

  TriggerScopedNameMap* global_trigger_map =
      MakeGarbageCollected<TriggerScopedNameMap>();

  for (const auto& fragment : document_->GetLayoutView()->PhysicalFragments()) {
    if (const TriggerScopedNameMap* named_triggers = fragment.NamedTriggers()) {
      for (const auto& entry : *named_triggers) {
        global_trigger_map->Set(entry.key, entry.value);
      }
    }
  }

  for (CSSAnimation* animation : css_animations_needing_trigger_attachment) {
    const Member<const StyleTriggerAttachmentVector>&
        animation_trigger_attachments = animation->GetTriggerAttachments();
    TriggerAttachmentMap relevant_attachments;
    if (animation_trigger_attachments) {
      AddCSSAnimationNeedingTriggerAttachment(animation);
      FindRelevantTriggerAttachments(*animation, *global_trigger_map,
                                     relevant_attachments);
    }

    // Add new triggers, remove obsolete ones.
    UpdateTriggerAttachments(*animation, relevant_attachments);
  }
}

void DocumentAnimations::AddCSSAnimationNeedingTriggerAttachment(
    CSSAnimation* animation) {
  css_animations_needing_trigger_attachment_.insert(animation);
}

void DocumentAnimations::RetargetAnimationsForPseudoElement(
    PseudoElement* new_effect_target) {
  CHECK(new_effect_target);
  Element& originating_element =
      new_effect_target->UltimateOriginatingElement();
  PseudoId pseudo_id = new_effect_target->GetPseudoId();
  AtomicString pseudo_argument = new_effect_target->GetPseudoArgument();
  for (auto& timeline : timelines_) {
    for (auto& animation : timeline->GetAnimations()) {
      if (animation->ReplaceStateRemoved()) {
        continue;
      }
      if (!animation->effect() || (!animation->effect()->IsCurrent() &&
                                   !animation->effect()->IsInEffect())) {
        continue;
      }
      KeyframeEffect* effect = DynamicTo<KeyframeEffect>(animation->effect());
      if (!effect) {
        continue;
      }
      Element* target = effect->target();
      if (!target || !target->isConnected()) {
        continue;
      }
      if (*target != originating_element) {
        continue;
      }
      Element* effect_target = effect->EffectTarget();
      if (effect_target == new_effect_target) {
        continue;
      }
      if (PseudoElement* candidate = DynamicTo<PseudoElement>(effect_target)) {
        if (candidate->GetPseudoId() == pseudo_id &&
            candidate->GetPseudoArgument() == pseudo_argument) {
          effect->UpdateEffectTarget(new_effect_target);
        }
      }
    }
  }
}

}  // namespace blink
