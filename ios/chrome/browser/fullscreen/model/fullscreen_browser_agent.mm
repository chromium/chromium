// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent.h"

#import <algorithm>
#import <utility>

#import "base/check_op.h"
#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/metrics/histogram_functions.h"
#import "base/not_fatal_until.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_constants.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_progress_animator.h"
#import "ios/chrome/browser/fullscreen/public/fullscreen_metrics.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/common/material_timing.h"

namespace {

// Updates the fractional `progress` of the fullscreen UI layer by interpreting
// a `scroll` distance. Evaluates the `scroll` as a percentage of the total
// compressible space (`delta`) and clamps the result between 0.0 (fullscreen)
// and 1.0 (not fullscreen) to prevent overscroll distortion.
void UpdateProgress(CGFloat& progress, CGFloat scroll, CGFloat delta) {
  if (delta == 0) {
    return;
  }

  CGFloat incremental_progress = scroll / delta;
  progress = std::clamp<CGFloat>(progress - incremental_progress, 0, 1);
}

// Returns `amount` adjusted for resistance as progress approaches the
// breakover threshold.
CGFloat ApplyResistance(CGFloat amount,
                        CGFloat progress,
                        FullscreenState settled_state) {
  if ((settled_state == FullscreenState::kUIExpanded && amount <= 0) ||
      (settled_state == FullscreenState::kUICollapsed && amount >= 0)) {
    return amount;
  }

  CGFloat remaining_ratio = 1.0;
  if (settled_state == FullscreenState::kUIExpanded) {
    remaining_ratio = (progress - kEnterFullscreenProgressThreshold) /
                      (1.0 - kEnterFullscreenProgressThreshold);
  } else if (settled_state == FullscreenState::kUICollapsed) {
    remaining_ratio = (kExitFullscreenProgressThreshold - progress) /
                      kExitFullscreenProgressThreshold;
  }
  remaining_ratio = std::clamp<CGFloat>(remaining_ratio, 0.0, 1.0);

  CGFloat resistance_factor =
      kEasedTransitionMinResistance +
      (1.0 - kEasedTransitionMinResistance) * remaining_ratio;
  return amount * resistance_factor;
}

// Animation duration and initial spring velocity for an eased transition.
struct SpringAnimationParams {
  base::TimeDelta duration = kEasedTransitionMaxDuration;
  CGFloat initial_spring_velocity = 0.0;
};

// Calculates the animation duration and initial spring velocity for an eased
// transition based on the transition trigger, starting progress, and scroll
// velocity.
SpringAnimationParams CalculateSpringAnimationParams(
    FullscreenTransition transition,
    FullscreenModeTransitionTrigger trigger,
    CGFloat start_progress,
    CGFloat scroll_velocity) {
  if (trigger !=
      FullscreenModeTransitionTrigger::kUserInitiatedFinishedByCode) {
    return {.duration = base::Seconds(kMaterialDuration3),
            .initial_spring_velocity = 0.0};
  }

  CGFloat progress_delta =
      (transition == FullscreenTransition::kEnterFullscreen)
          ? start_progress
          : (1.0 - start_progress);
  CGFloat remaining_distance = progress_delta * kEasedTransitionScrollDistance;

  if (remaining_distance <= 0 || scroll_velocity <= 0) {
    return {.duration = kEasedTransitionMaxDuration,
            .initial_spring_velocity = 0.0};
  }

  CGFloat initial_spring_velocity = scroll_velocity / remaining_distance;
  base::TimeDelta calculated_duration =
      base::Seconds(remaining_distance / scroll_velocity);
  base::TimeDelta duration =
      std::clamp(calculated_duration, kEasedTransitionMinDuration,
                 kEasedTransitionMaxDuration);
  return {.duration = duration,
          .initial_spring_velocity = initial_spring_velocity};
}

// Returns the target progress for a given transition.
constexpr CGFloat TargetProgressForTransition(FullscreenTransition transition) {
  return (transition == FullscreenTransition::kEnterFullscreen) ? 0.0 : 1.0;
}

// Returns the settled FullscreenState corresponding to a completed transition.
constexpr FullscreenState SettledStateForTransition(
    FullscreenTransition transition) {
  return (transition == FullscreenTransition::kEnterFullscreen)
             ? FullscreenState::kUICollapsed
             : FullscreenState::kUIExpanded;
}

// Returns `start` linearly interpolated toward `target` by `eased_progress`,
// with each edge clamped to be non-negative so spring overshoot cannot produce
// negative viewport insets (which throw on iOS 26+ `WKWebView`).
UIEdgeInsets InterpolateInsets(UIEdgeInsets start,
                               UIEdgeInsets target,
                               double eased_progress) {
  auto lerp = [eased_progress](CGFloat from, CGFloat to) {
    return std::max<CGFloat>(0.0, from + eased_progress * (to - from));
  };
  return UIEdgeInsetsMake(
      lerp(start.top, target.top), lerp(start.left, target.left),
      lerp(start.bottom, target.bottom), lerp(start.right, target.right));
}

// Maximum number of observer broadcasts (state updates, interpolated progress
// settles, and transition completions) drained by a single
// `FlushPendingNotifications()` call. One nesting level queues at most three
// broadcasts, so this leaves room for the state to settle before the queue is
// abandoned.
constexpr int kMaxNotificationPasses = 6;

// Maps `feature` to its corresponding forced `FullscreenModeTransitionTrigger`.
FullscreenModeTransitionTrigger TriggerForForcedFeature(
    ForceFullscreenFeature feature) {
  switch (feature) {
    case ForceFullscreenFeature::kHideToolbars:
      return FullscreenModeTransitionTrigger::kForcedByHideToolbars;
    case ForceFullscreenFeature::kFindInPage:
      return FullscreenModeTransitionTrigger::kForcedByFindInPage;
    case ForceFullscreenFeature::kLensOverlay:
      return FullscreenModeTransitionTrigger::kForcedByLensOverlay;
    case ForceFullscreenFeature::kAssistant:
      return FullscreenModeTransitionTrigger::kForcedByAssistant;
    case ForceFullscreenFeature::kKeyboard:
      return FullscreenModeTransitionTrigger::kForcedByKeyboard;
  }
}

}  // namespace

FullscreenBrowserAgent::FullscreenBrowserAgent(Browser* browser)
    : BrowserUserData(browser) {}

FullscreenBrowserAgent::~FullscreenBrowserAgent() {
  // A scheduled CADisplayLink retains the animator, so it must be stopped
  // explicitly rather than relying on the member going out of scope.
  [progress_animator_ stop];
  for (auto& observer : observers_) {
    observer.WillShutDown(this);
  }
}

void FullscreenBrowserAgent::AddObserver(
    FullscreenBrowserAgentObserver* observer) {
  observers_.AddObserver(observer);
}

void FullscreenBrowserAgent::RemoveObserver(
    FullscreenBrowserAgentObserver* observer) {
  observers_.RemoveObserver(observer);
}

void FullscreenBrowserAgent::IncrementalScroll(CGFloat amount,
                                               CGFloat velocity,
                                               PassKey) {
  if (!IsEnabled() || IsForceFullscreen()) {
    return;
  }

  if (is_animating_) {
    return;
  }

  scroll_velocity_ = velocity;

  CGFloat pre_scroll_top_progress = top_progress_;
  CGFloat pre_scroll_bottom_progress = bottom_progress_;

  if (IsFullscreenEasedTransitionsEnabled()) {
    CGFloat effective_amount =
        ApplyResistance(amount, top_progress_, settled_state_);
    UpdateProgress(top_progress_, effective_amount,
                   kEasedTransitionScrollDistance);
    if (settled_state_ == FullscreenState::kUIExpanded) {
      top_progress_ =
          std::max(top_progress_, kEnterFullscreenProgressThreshold);
    } else if (settled_state_ == FullscreenState::kUICollapsed) {
      top_progress_ = std::min(top_progress_, kExitFullscreenProgressThreshold);
    }
    bottom_progress_ = top_progress_;
  } else {
    CGFloat top_delta = max_insets_.top - min_insets_.top;
    CGFloat bottom_delta = max_insets_.bottom - min_insets_.bottom;
    if (top_delta > 0 && bottom_delta > 0) {
      UpdateProgress(top_progress_, amount, top_delta);
      UpdateProgress(bottom_progress_, amount, bottom_delta);
    } else if (top_delta > 0) {
      UpdateProgress(top_progress_, amount, top_delta);
      bottom_progress_ = top_progress_;
    } else if (bottom_delta > 0) {
      UpdateProgress(bottom_progress_, amount, bottom_delta);
      top_progress_ = bottom_progress_;
    }
  }

  if (pre_scroll_top_progress == top_progress_ &&
      pre_scroll_bottom_progress == bottom_progress_) {
    return;
  }

  RecordIncrementalScrollMetrics(pre_scroll_top_progress,
                                 pre_scroll_bottom_progress);

  NotifyObserversOfUpdatedState();
}

void FullscreenBrowserAgent::EnterFullscreen(
    PassKey pass_key,
    FullscreenModeTransitionTrigger trigger,
    bool animated) {
  if (!IsEnabled()) {
    return;
  }
  // Only record the transition trigger and timing if toolbars are not already
  // fully collapsed.
  if (top_progress_ > 0.0 || bottom_progress_ > 0.0) {
    base::UmaHistogramEnumeration(
        kEnterFullscreenModeTransitionTriggerHistogram, trigger);
    RecordEnterFullscreenTiming();
  }
  UpdateProgressAndBroadcast(FullscreenTransition::kEnterFullscreen, trigger,
                             animated);
}

void FullscreenBrowserAgent::ExitFullscreen(
    PassKey pass_key,
    FullscreenModeTransitionTrigger trigger,
    bool animated,
    ProceduralBlock animate_alongside) {
  // An explicit exit request (e.g. cross-document navigation, tab switch, or
  // app backgrounding) invalidates any saved collapsed state so toolbars expand
  // once forced fullscreen ends.
  was_collapsed_before_force_ = false;
  // While forced fullscreen is active, non-disabler callers cannot exit
  // fullscreen; callers must clear forcing features (`ExitForceFullscreen()`,
  // `ForceFullscreen()`, or `ClearForceFullscreen()`).
  if (IsForceFullscreen()) {
    return;
  }
  ExitFullscreenInternal(trigger, animated, animate_alongside);
}

void FullscreenBrowserAgent::ExitFullscreenInternal(
    FullscreenModeTransitionTrigger trigger,
    bool animated,
    ProceduralBlock animate_alongside) {
  // Only record the transition trigger if toolbars were at least partially
  // collapsed; `ExitFullscreen()` is also called on routine lifecycle events
  // (e.g. navigation, tab switch, or app backgrounding) when toolbars are
  // already expanded.
  const bool was_collapsed = top_progress_ < 1.0 || bottom_progress_ < 1.0;
  if (was_collapsed) {
    base::UmaHistogramEnumeration(kExitFullscreenModeTransitionTriggerHistogram,
                                  trigger);
  }
  if (IsForcedByCodeTransitionTrigger(trigger)) {
    time_entered_fullscreen_ = std::nullopt;
    time_exited_fullscreen_ = base::TimeTicks::Now();
  } else if (was_collapsed) {
    RecordExitFullscreenTiming();
  }
  UpdateProgressAndBroadcast(FullscreenTransition::kExitFullscreen, trigger,
                             animated, animate_alongside);
}

void FullscreenBrowserAgent::RecordIncrementalScrollMetrics(
    CGFloat pre_scroll_top_progress,
    CGFloat pre_scroll_bottom_progress) {
  if (top_progress_ == 0.0 && bottom_progress_ == 0.0) {
    if (pre_scroll_top_progress > 0.0 || pre_scroll_bottom_progress > 0.0) {
      base::UmaHistogramEnumeration(
          kEnterFullscreenModeTransitionTriggerHistogram,
          FullscreenModeTransitionTrigger::kUserControlled);
      RecordEnterFullscreenTiming();
    }
  } else if (top_progress_ == 1.0 && bottom_progress_ == 1.0) {
    if (pre_scroll_top_progress < 1.0 || pre_scroll_bottom_progress < 1.0) {
      base::UmaHistogramEnumeration(
          kExitFullscreenModeTransitionTriggerHistogram,
          FullscreenModeTransitionTrigger::kUserControlled);
      RecordExitFullscreenTiming();
    }
  }
}

void FullscreenBrowserAgent::RecordEnterFullscreenTiming() {
  if (time_exited_fullscreen_.has_value()) {
    base::UmaHistogramLongTimes(
        kTimeNotInFullscreenHistogram,
        base::TimeTicks::Now() - time_exited_fullscreen_.value());
  }
  time_entered_fullscreen_ = base::TimeTicks::Now();
  time_exited_fullscreen_ = std::nullopt;
}

void FullscreenBrowserAgent::RecordExitFullscreenTiming() {
  if (time_entered_fullscreen_.has_value()) {
    base::UmaHistogramLongTimes(
        kTimeInFullscreenHistogram,
        base::TimeTicks::Now() - time_entered_fullscreen_.value());
  }
  time_exited_fullscreen_ = base::TimeTicks::Now();
  time_entered_fullscreen_ = std::nullopt;
}

void FullscreenBrowserAgent::UpdateProgressAndBroadcast(
    FullscreenTransition transition,
    FullscreenModeTransitionTrigger trigger,
    bool animated,
    ProceduralBlock animate_alongside) {
  CGFloat target_progress = TargetProgressForTransition(transition);
  // The target is already reached, so there is nothing to broadcast. A
  // non-animated request is the exception: it must still run to interrupt an
  // in-flight animation towards that same target and settle immediately.
  if (top_progress_ == target_progress && bottom_progress_ == target_progress &&
      (animated || !is_animating_)) {
    return;
  }

  const CGFloat start_progress = interpolated_progress();
  const UIEdgeInsets start_insets = interpolated_insets();
  top_progress_ = target_progress;
  bottom_progress_ = target_progress;

  // Commit the settled state together with the progress: both describe the
  // same target. Deferring it to the animation completion would let an
  // interrupted animation leave the two permanently contradicting each other,
  // which in turn makes the eased-transition clamps in IncrementalScroll() snap
  // the progress back to a threshold value.
  settled_state_ = SettledStateForTransition(transition);

  // Take ownership of the animation state: the completion callback of any
  // in-flight animation now belongs to a superseded generation and will be
  // discarded.
  const int generation = ++animation_generation_;
  DCHECK(!notifying_observers_ || !animate_alongside);

  if (!animated) {
    ApplyImmediateTransition(transition, generation, animate_alongside);
    return;
  }

  StartAnimatedTransition(transition, trigger, start_progress, start_insets,
                          generation, animate_alongside);
}

void FullscreenBrowserAgent::ApplyImmediateTransition(
    FullscreenTransition transition,
    int generation,
    ProceduralBlock animate_alongside) {
  const bool was_animating = is_animating_;
  [progress_animator_ stop];
  is_animating_ = false;
  pending_notifications_.state_update_duration = base::TimeDelta();
  if (was_animating) {
    // Ensure per-frame observers snap to the target after state updates drain,
    // even if `DidUpdateState` is skipped because `insets_` was already
    // committed at the target.
    pending_notifications_.interpolated_progress = 1.0;
  }
  if (!animate_alongside) {
    pending_notifications_.completed_transition = transition;
    FlushPendingNotifications();
    return;
  }
  base::WeakPtr<FullscreenBrowserAgent> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  FlushPendingNotifications();
  if (!weak_this) {
    return;
  }
  if (animation_generation_ == generation && !notifying_observers_) {
    animate_alongside();
  }
  if (weak_this && animation_generation_ == generation) {
    NotifyFullscreenDidTransition(transition);
  }
}

void FullscreenBrowserAgent::StartAnimatedTransition(
    FullscreenTransition transition,
    FullscreenModeTransitionTrigger trigger,
    CGFloat start_progress,
    UIEdgeInsets start_insets,
    int generation,
    ProceduralBlock animate_alongside) {
  pending_notifications_.interpolated_progress = std::nullopt;
  pending_notifications_.completed_transition = std::nullopt;
  is_animating_ = true;
  start_progress_ = start_progress;
  start_insets_ = start_insets;
  interpolated_progress_ = start_progress;
  interpolated_insets_ = start_insets;

  base::TimeDelta duration = base::Seconds(kMaterialDuration1);
  CGFloat initial_velocity = 0.0;

  if (IsFullscreenEasedTransitionsEnabled()) {
    auto params = CalculateSpringAnimationParams(
        transition, trigger, start_progress, scroll_velocity_);
    duration = params.duration;
    initial_velocity = params.initial_spring_velocity;
  }
  scroll_velocity_ = 0.0;

  base::WeakPtr<FullscreenBrowserAgent> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  ProceduralBlock update_state = ^{
    if (!weak_this) {
      return;
    }
    weak_this->NotifyObserversOfUpdatedState(duration);
    if (weak_this && animate_alongside &&
        weak_this->animation_generation_ == generation &&
        !weak_this->notifying_observers_) {
      animate_alongside();
    }
  };
  auto completion_block = base::CallbackToBlock(
      base::BindOnce(&FullscreenBrowserAgent::AnimationDidComplete,
                     weak_ptr_factory_.GetWeakPtr(), transition, generation));

  [UIView animateWithDuration:duration.InSecondsF()
                        delay:0.0
       usingSpringWithDamping:1.0
        initialSpringVelocity:initial_velocity
                      options:UIViewAnimationOptionAllowUserInteraction
                   animations:update_state
                   completion:completion_block];

  // Started after the UIKit animation block has collected target `insets_`,
  // unless UIKit completed the animation synchronously or an observer
  // superseded it.
  if (weak_this && is_animating_ && animation_generation_ == generation) {
    StartInterpolatedProgressAnimation(duration, initial_velocity);
  }
}

void FullscreenBrowserAgent::NotifyObserversOfUpdatedState(
    base::TimeDelta duration) {
  pending_notifications_.state_update_duration = duration;
  FlushPendingNotifications();
}

void FullscreenBrowserAgent::NotifyFullscreenDidTransition(
    FullscreenTransition transition) {
  pending_notifications_.completed_transition = transition;
  FlushPendingNotifications();
}

void FullscreenBrowserAgent::FlushPendingNotifications() {
  if (notifying_observers_) {
    return;
  }

  base::WeakPtr<FullscreenBrowserAgent> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  notifying_observers_ = true;

  // Draining normally converges after the queued broadcasts run, because the
  // insets stop changing and observers stop requesting updates. The cap only
  // exists so observers that keep invalidating each other cannot spin forever.
  for (int pass = 0; weak_this && pending_notifications_.HasAny() &&
                     pass < kMaxNotificationPasses;
       ++pass) {
    // Always broadcast state updates before settling per-frame observers and
    // reporting transition completion so observers see final insets/progress
    // before `FullscreenDidTransition()`.
    if (auto duration = std::exchange(
            pending_notifications_.state_update_duration, std::nullopt)) {
      BroadcastUpdatedState(*duration);
    } else if (auto eased_progress =
                   std::exchange(pending_notifications_.interpolated_progress,
                                 std::nullopt)) {
      // Drop stale mid-flight ticks once `is_animating_` is false, while still
      // delivering the exact `1.0` settle after completion or interruption.
      if (is_animating_ || *eased_progress == 1.0) {
        BroadcastInterpolatedProgress(*eased_progress);
      }
    } else if (auto transition = std::exchange(
                   pending_notifications_.completed_transition, std::nullopt)) {
      BroadcastDidTransition(*transition);
    }
  }

  if (!weak_this) {
    return;
  }

  // Discard any unsettled leftovers rather than replaying them from an
  // unrelated notification later on.
  pending_notifications_ = {};
  notifying_observers_ = false;
}

UIEdgeInsets FullscreenBrowserAgent::content_insets() const {
  UIEdgeInsets content_insets = insets_;
  if (keyboard_obscured_inset_ > 0) {
    content_insets.bottom =
        std::max(content_insets.bottom, keyboard_obscured_inset_);
  }
  return content_insets;
}

void FullscreenBrowserAgent::BroadcastUpdatedState(base::TimeDelta duration) {
  animation_duration_ = duration;
  updating_insets_ = true;
  UIEdgeInsets old_insets = insets_;
  insets_ = UIEdgeInsetsZero;
  for (auto& observer : observers_) {
    observer.WillUpdateState(this);
  }
  updating_insets_ = false;

  // Collapsing the bottom toolbar above the keyboard must not resize the web
  // view's layout viewport (`obscuredContentInsets` / `WKWebView.frame`), so
  // keep `insets_` unchanged while `kKeyboard` is the sole forcing feature.
  if (ShouldPreserveInsets()) {
    insets_ = old_insets;
  }

  // When the inset range changes mid-animation (e.g. rotation or omnibox
  // position switch), snap the inset interpolation baseline to the new insets
  // so subsequent display-link ticks do not interpolate from stale
  // pre-invalidation insets.
  bool snapped_interpolated_insets = false;
  if (invalidating_inset_range_ && is_animating_) {
    snapped_interpolated_insets =
        !UIEdgeInsetsEqualToEdgeInsets(interpolated_insets_, insets_);
    start_insets_ = insets_;
    interpolated_insets_ = insets_;
  }

  UIEdgeInsets new_content_insets = content_insets();
  const bool progress_changed =
      last_broadcast_top_progress_ != top_progress_ ||
      last_broadcast_bottom_progress_ != bottom_progress_;
  if (!UIEdgeInsetsEqualToEdgeInsets(old_insets, insets_) ||
      !UIEdgeInsetsEqualToEdgeInsets(last_broadcast_content_insets_,
                                     new_content_insets) ||
      progress_changed || snapped_interpolated_insets) {
    last_broadcast_content_insets_ = new_content_insets;
    last_broadcast_top_progress_ = top_progress_;
    last_broadcast_bottom_progress_ = bottom_progress_;
    for (auto& observer : observers_) {
      observer.DidUpdateState(this);
    }
  }
  animation_duration_ = base::TimeDelta();
}

void FullscreenBrowserAgent::AnimationDidComplete(
    FullscreenTransition transition,
    int generation,
    bool finished) {
  // A newer transition has already taken over the animation state; this
  // completion belongs to the animation it superseded.
  if (generation != animation_generation_) {
    return;
  }

  is_animating_ = false;
  [progress_animator_ stop];

  // The UIKit animation and the display link terminate independently, so
  // queue a settle before transition completion to guarantee opted-in
  // observers land on the final target even if the display link is truncated
  // or UIKit completed synchronously during an active broadcast. `finished` is
  // deliberately ignored: progress and settled state were committed when the
  // transition started, and external layout interruptions snap observer views
  // to that committed progress, so skipping completion would strand observers
  // that only react to completed transitions.
  pending_notifications_.interpolated_progress = 1.0;
  pending_notifications_.completed_transition = transition;
  FlushPendingNotifications();
}

void FullscreenBrowserAgent::BroadcastDidTransition(
    FullscreenTransition transition) {
  for (auto& observer : observers_) {
    observer.FullscreenDidTransition(this, transition);
  }
}

void FullscreenBrowserAgent::StartInterpolatedProgressAnimation(
    base::TimeDelta duration,
    CGFloat initial_velocity) {
  if (!progress_animator_) {
    auto update_handler = base::CallbackToBlock(base::BindRepeating(
        &FullscreenBrowserAgent::NotifyObserversOfInterpolatedProgress,
        weak_ptr_factory_.GetWeakPtr()));
    progress_animator_ = [[FullscreenProgressAnimator alloc]
        initWithUpdateHandler:update_handler];
  }

  [progress_animator_ animateWithDuration:duration
                          initialVelocity:initial_velocity];
}

void FullscreenBrowserAgent::NotifyObserversOfInterpolatedProgress(
    double eased_progress) {
  pending_notifications_.interpolated_progress = eased_progress;
  FlushPendingNotifications();
}

void FullscreenBrowserAgent::BroadcastInterpolatedProgress(
    double eased_progress) {
  if (eased_progress == 1.0) {
    interpolated_progress_ = top_progress_;
    interpolated_insets_ = insets_;
  } else {
    // A fast flick can drive the spring past its target; progress is
    // contractually bound to [0, 1], so absorb the overshoot here rather than
    // in every observer.
    interpolated_progress_ = std::clamp<CGFloat>(
        start_progress_ + eased_progress * (top_progress_ - start_progress_),
        0.0, 1.0);
    interpolated_insets_ =
        InterpolateInsets(start_insets_, insets_, eased_progress);
  }
  // Broadcast unconditionally: the default implementation is empty, so
  // filtering would cost an extra virtual call per observer per frame to avoid
  // a virtual call that does nothing.
  for (auto& observer : observers_) {
    observer.DidUpdateInterpolatedProgress(this);
  }
}

bool FullscreenBrowserAgent::IsEnabled() const {
  return disabled_count_ == 0;
}

FullscreenState FullscreenBrowserAgent::State() const {
  if (top_progress_ == 0.0 && bottom_progress_ == 0.0) {
    return FullscreenState::kUICollapsed;
  }
  if (top_progress_ == 1.0 && bottom_progress_ == 1.0) {
    return FullscreenState::kUIExpanded;
  }
  return FullscreenState::kInProgress;
}

void FullscreenBrowserAgent::IncrementDisabledCounter(
    PassKey pass_key,
    FullscreenModeTransitionTrigger trigger,
    bool animated) {
  disabled_count_++;
  if (State() != FullscreenState::kUIExpanded || (!animated && is_animating_)) {
    // Disablers take precedence over forced fullscreen, matching
    // `ForceFullscreen()` and `DecrementDisabledCounter()`.
    ExitFullscreenInternal(trigger, animated);
  }
}

void FullscreenBrowserAgent::DecrementDisabledCounter(PassKey pass_key) {
  if (disabled_count_ > 0) {
    disabled_count_--;
    if (disabled_count_ == 0 && IsForceFullscreen()) {
      // Re-enter forced fullscreen using the active forced feature's trigger.
      EnterFullscreen(pass_key,
                      TriggerForForcedFeature(*forced_features_.begin()),
                      /*animated=*/true);
    }
  }
}

bool FullscreenBrowserAgent::IsForceFullscreen() const {
  return !forced_features_.empty();
}

bool FullscreenBrowserAgent::ShouldPreserveInsets() const {
  return IsEnabled() && !invalidating_inset_range_ &&
         forced_features_ ==
             ForceFullscreenFeatureSet{ForceFullscreenFeature::kKeyboard};
}

void FullscreenBrowserAgent::ForceFullscreen(PassKey pass_key,
                                             bool enable,
                                             ForceFullscreenFeature feature) {
  const bool was_forced = IsForceFullscreen();
  const bool was_preserving_insets = ShouldPreserveInsets();
  if (enable) {
    forced_features_.Put(feature);
  } else {
    forced_features_.Remove(feature);
  }
  // Skip transitioning (and recording the metric) if forced state did not
  // change, but resync insets if another forcing feature ended inset
  // preservation.
  if (was_forced == IsForceFullscreen()) {
    if (was_preserving_insets && !ShouldPreserveInsets()) {
      NotifyObserversOfUpdatedState();
    }
    return;
  }
  FullscreenModeTransitionTrigger trigger = TriggerForForcedFeature(feature);
  if (IsForceFullscreen()) {
    was_collapsed_before_force_ = State() == FullscreenState::kUICollapsed;
    if (!IsEnabled()) {
      return;
    }
    EnterFullscreen(pass_key, trigger, /*animated=*/true);
  } else {
    const bool was_collapsed =
        std::exchange(was_collapsed_before_force_, false);
    if (!IsEnabled()) {
      return;
    }
    if (was_collapsed) {
      if (was_preserving_insets) {
        NotifyObserversOfUpdatedState();
      }
      return;
    }
    FullscreenModeTransitionTrigger exit_trigger =
        feature == ForceFullscreenFeature::kHideToolbars
            ? FullscreenModeTransitionTrigger::kForcedByCode
            : trigger;
    ExitFullscreen(pass_key, exit_trigger, /*animated=*/true);
  }
}

void FullscreenBrowserAgent::ExitForceFullscreen(
    PassKey pass_key,
    FullscreenModeTransitionTrigger trigger) {
  forced_features_.Clear();
  was_collapsed_before_force_ = false;
  if (IsEnabled()) {
    ExitFullscreen(pass_key, trigger, /*animated=*/true);
  }
}

void FullscreenBrowserAgent::ClearForceFullscreen(
    PassKey pass_key,
    ForceFullscreenFeature feature) {
  const bool was_preserving_insets = ShouldPreserveInsets();
  forced_features_.Remove(feature);
  if (!IsForceFullscreen()) {
    was_collapsed_before_force_ = false;
  }
  if (was_preserving_insets && !ShouldPreserveInsets()) {
    NotifyObserversOfUpdatedState();
  }
}

void FullscreenBrowserAgent::InvalidateInsetRange() {
  invalidating_inset_range_ = true;
  UIEdgeInsets old_min_insets = min_insets_;
  UIEdgeInsets old_max_insets = max_insets_;
  min_insets_ = UIEdgeInsetsZero;
  max_insets_ = UIEdgeInsetsZero;

  updating_obscured_insets_ = true;
  for (auto& observer : observers_) {
    observer.WillUpdateObscuredInsetRange(this);
  }
  updating_obscured_insets_ = false;

  if (!UIEdgeInsetsEqualToEdgeInsets(old_min_insets, min_insets_) ||
      !UIEdgeInsetsEqualToEdgeInsets(old_max_insets, max_insets_)) {
    for (auto& observer : observers_) {
      observer.DidUpdateObscuredInsetRange(this);
    }
  }

  NotifyObserversOfUpdatedState();
  invalidating_inset_range_ = false;
}

void FullscreenBrowserAgent::AddObscuredInsetRange(UIRectEdge edge,
                                                   CGFloat min,
                                                   CGFloat max) {
  CHECK(updating_obscured_insets_);
  CHECK_LE(min, max, base::NotFatalUntil::M161);
  if (edge == UIRectEdgeTop) {
    min_insets_.top += min;
    max_insets_.top += max;
  } else if (edge == UIRectEdgeBottom) {
    min_insets_.bottom += min;
    max_insets_.bottom += max;
  } else if (edge == UIRectEdgeLeft) {
    min_insets_.left += min;
    max_insets_.left += max;
  } else if (edge == UIRectEdgeRight) {
    min_insets_.right += min;
    max_insets_.right += max;
  }
}

void FullscreenBrowserAgent::AddObscuredInset(UIRectEdge edge, CGFloat amount) {
  CHECK(updating_insets_);
  if (edge == UIRectEdgeTop) {
    insets_.top += amount;
  } else if (edge == UIRectEdgeBottom) {
    insets_.bottom += amount;
  } else if (edge == UIRectEdgeLeft) {
    insets_.left += amount;
  } else if (edge == UIRectEdgeRight) {
    insets_.right += amount;
  }
}

void FullscreenBrowserAgent::SetKeyboardObscuredInset(CGFloat inset) {
  if (keyboard_obscured_inset_ == inset) {
    return;
  }
  keyboard_obscured_inset_ = inset;
  NotifyObserversOfUpdatedState();
}
