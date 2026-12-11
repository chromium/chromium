// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/animation/deferred_compositing_data.h"

#include "base/check.h"
#include "base/check_op.h"
#include "third_party/blink/renderer/core/animation/animation.h"
#include "third_party/blink/renderer/core/animation/compositor_animations.h"
#include "third_party/blink/renderer/core/animation/element_animations.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/execution_context/agent.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"

namespace blink {

namespace {

DeferredCompositingData::CompositedPaintStatus
CalculateStatusFromDeferredCompositingReasons(
    Animation::DeferredCompositingReasons animation_type,
    Animation::DeferredCompositingReasons aggregated_reasons,
    Animation::DeferredCompositingReasons overlapping_reasons) {
  if (animation_type & aggregated_reasons) {
    return animation_type & overlapping_reasons
               ? DeferredCompositingData::CompositedPaintStatus::kNotComposited
               : DeferredCompositingData::CompositedPaintStatus::kNeedsRepaint;
  }
  return DeferredCompositingData::CompositedPaintStatus::kNoAnimation;
}

}  // namespace

bool DeferredCompositingData::SetStatus(CompositedPaintStatus status) {
  bool changed = composited_paint_status_ != status;
  composited_paint_status_ = status;
  if (status == CompositedPaintStatus::kNotComposited ||
      status == CompositedPaintStatus::kNoAnimation) {
    if (animation_ && animation_->HasActiveAnimationsOnCompositor()) {
      animation_->SetCompositorPending(
          Animation::CompositorPendingReason::kPendingDowngrade);
    }
    animation_ = nullptr;
    SetAnimationCurve(nullptr);
  }
  return changed;
}

void DeferredCompositingData::TriggerPaintInvalidation() {
  if (element_ && element_->GetLayoutObject()) {
    element_->GetLayoutObject()->SetShouldDoFullPaintInvalidation();
    if (update_triggers_paint_property_update_) {
      element_->GetLayoutObject()->SetNeedsPaintPropertyUpdate();
    }
  }
}

void DeferredCompositingData::DeferCompositingDecision() {
  if (composited_paint_status_ == CompositedPaintStatus::kNoAnimation) {
    return;
  }
  bool had_animation = animation_ != nullptr;
  SetStatus(CompositedPaintStatus::kNotComposited);
  if (!had_animation || !element_ || defer_compositing_decision_scheduled_) {
    return;
  }
  defer_compositing_decision_scheduled_ = true;
  element_->GetDocument().GetAgent().event_loop()->EnqueueMicrotask(
      BindOnce(&DeferredCompositingData::ResetDeferredCompositingDecision,
               WrapWeakPersistent(this)));
}

void DeferredCompositingData::ResetDeferredCompositingDecision() {
  defer_compositing_decision_scheduled_ = false;
  if (!element_ || !element_->isConnected()) {
    return;
  }
  ElementAnimations* element_animations = element_->GetElementAnimations();
  if (!element_animations) {
    return;
  }
  element_animations->RecalcCompositedStatus(
      element_, Animation::CompositorPendingReason::kPendingUpdate);
}

bool DeferredCompositingData::UpdateCompositedPaintStatus(
    Animation::DeferredCompositingReasons aggregated_reasons,
    Animation::DeferredCompositingReasons overlapping_reasons) {
  CompositedPaintStatus status = CalculateStatusFromDeferredCompositingReasons(
      deferred_compositing_property_, aggregated_reasons, overlapping_reasons);
  bool changed = SetStatus(status);
  if (changed) {
    TriggerPaintInvalidation();
  }

  return changed;
}

void DeferredCompositingData::NotifyNotComposited(Animation* animation) {
  if (GetAnimation() != animation) {
    return;
  }

  if (composited_paint_status_ == CompositedPaintStatus::kNeedsRepaint &&
      animation->GetCompositingDecisionState().disposition ==
          CompositorAnimations::kAnimationHasNoVisibleChange) {
    // Once painted, we'll get a fresh compositing decision. Leave in
    // kNeedsRepaint state.
    return;
  }

  bool changed = SetStatus(CompositedPaintStatus::kNotComposited);
  if (changed) {
    TriggerPaintInvalidation();
  }
}

void DeferredCompositingData::MaybeSetNeedsKeyframeSnapshot(
    const Element& element,
    const ComputedStyle& new_style,
    bool forced_update) {
  if (forced_update || needs_keyframes_snapshot_update_) {
    SetNeedsKeyframeSnapshot();
    return;
  }

  if (animation_curve_ && animation_curve_->NeedsKeyframeSnapshotUpdate(
                              element.GetDocument(), new_style)) {
    SetNeedsKeyframeSnapshot();
  }
}

void DeferredCompositingData::SetNeedsKeyframeSnapshot() {
  if (animation_curve_ && !animation_curve_->HasStyleDependency()) {
    return;
  }
  if (composited_paint_status_ == CompositedPaintStatus::kComposited) {
    bool changed = SetStatus(CompositedPaintStatus::kNeedsRepaint);
    if (changed) {
      TriggerPaintInvalidation();
    }
  }
  needs_keyframes_snapshot_update_ = true;
}

void DeferredCompositingData::SetAnimation(Animation* animation) {
  if (animation_ != animation) {
    animation_ = animation;
    SetAnimationCurve(nullptr);
  }
}

scoped_refptr<CompositorAnimationCurve>
DeferredCompositingData::GetAnimationCurve() {
  if (!animation_curve_ || !animation_ || !element_ ||
      !element_->GetComputedStyle()) {
    return nullptr;
  }

  if (element_->GetDocument().NeedsLayoutTreeUpdate()) {
    DeferCompositingDecision();
    return nullptr;
  }

#if EXPENSIVE_DCHECKS_ARE_ON()
  bool update_expected = needs_keyframes_snapshot_update_;
  needs_keyframes_snapshot_update_ = false;
#else
  if (!needs_keyframes_snapshot_update_) {
    return animation_curve_;
  }

  needs_keyframes_snapshot_update_ = false;

  if (!animation_curve_->HasStyleDependency()) {
    return animation_curve_;
  }
#endif

  scoped_refptr<CompositorAnimationCurve> prior_curve = animation_curve_;
  scoped_refptr<CompositorAnimationCurve> updated =
      prior_curve->UpdateKeyframeSnapshot(GetAnimation());

  DCHECK(animation_);
  DCHECK(element_);
  DCHECK(element_->GetComputedStyle());
  DCHECK_EQ(animation_curve_, prior_curve);
  if (!updated) {
    SetAnimationCurve(nullptr);
    return nullptr;
  }

#if EXPENSIVE_DCHECKS_ARE_ON()
  DCHECK(update_expected || prior_curve.get() == updated.get())
      << "Unexpected change to a "
      << (prior_curve->HasStyleDependency() ? "" : "non-")
      << "style-dependent keyframe curve.";
#endif

  if (updated.get() != animation_curve_.get()) {
    animation_curve_ = updated;
  }

  return updated;
}

void DeferredCompositingData::Trace(Visitor* visitor) const {
  visitor->Trace(element_);
  visitor->Trace(animation_);
}

}  // namespace blink
