// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_FULLSCREEN_MODEL_FULLSCREEN_BROWSER_AGENT_H_
#define IOS_CHROME_BROWSER_FULLSCREEN_MODEL_FULLSCREEN_BROWSER_AGENT_H_

#import <UIKit/UIKit.h>

#import <optional>

#import "base/containers/enum_set.h"
#import "base/ios/block_types.h"
#import "base/memory/weak_ptr.h"
#import "base/observer_list.h"
#import "base/time/time.h"
#import "base/types/pass_key.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent_observer.h"
#import "ios/chrome/browser/shared/model/browser/browser_user_data.h"
#import "ios/chrome/browser/shared/public/commands/fullscreen_commands.h"

@class FullscreenProgressAnimator;

class FullscreenBrowserAgentTest;
class FullscreenMediatorPassKeyFactory;
enum class FullscreenModeTransitionTrigger;

// Enum representing the current state of the fullscreen UI.
enum class FullscreenState {
  // The toolbars are fully expanded and visible.
  kUIExpanded,
  // The toolbars are in the process of expanding or collapsing.
  kInProgress,
  // The toolbars are fully collapsed and hidden (fullscreen).
  kUICollapsed,
};

// A class that holds the fullscreen state for a browser.
class FullscreenBrowserAgent : public BrowserUserData<FullscreenBrowserAgent> {
 public:
  // PassKey allows access to methods that mutate the state / progress.
  using PassKey = base::PassKey<FullscreenBrowserAgentTest,
                                FullscreenMediatorPassKeyFactory>;

  ~FullscreenBrowserAgent() override;

  FullscreenBrowserAgent(const FullscreenBrowserAgent&) = delete;
  FullscreenBrowserAgent& operator=(const FullscreenBrowserAgent&) = delete;

  // Adds `observer` to the list of observers.
  void AddObserver(FullscreenBrowserAgentObserver* observer);

  // Removes `observer` from the list of observers.
  void RemoveObserver(FullscreenBrowserAgentObserver* observer);

  // Adds an obscured inset range for the given edge. Observers should call this
  // during WillUpdateObscuredInsetRange().
  void AddObscuredInsetRange(UIRectEdge edge, CGFloat min, CGFloat max);

  // Adds an obscured inset for the given edge. Observers should call this
  // during WillUpdateState().
  void AddObscuredInset(UIRectEdge edge, CGFloat amount);

  // Sets the obscured inset for the keyboard when it is visible.
  void SetKeyboardObscuredInset(CGFloat inset);

  // Accessors for the insets.
  UIEdgeInsets insets() const { return insets_; }
  UIEdgeInsets min_insets() const { return min_insets_; }
  UIEdgeInsets max_insets() const { return max_insets_; }
  CGFloat keyboard_obscured_inset() const { return keyboard_obscured_inset_; }

  // Returns the content insets for the scroll view, which includes the
  // overlapping keyboard height at the bottom.
  UIEdgeInsets content_insets() const;

  // Accessors for the progress in entering or exiting fullscreen.
  // 1.0 indicates browser UI is fully visible, 0.0 indicates browser UI is
  // fully hidden (in fullscreen mode).
  CGFloat top_progress() const { return top_progress_; }
  CGFloat bottom_progress() const { return bottom_progress_; }

  // The progress for the frame currently being composed. While
  // `is_animating()` this sweeps across the range that `top_progress()` skips,
  // since the latter is committed to the transition target up front. Outside
  // an animation the two are identical.
  //
  // Only meaningful from
  // FullscreenBrowserAgentObserver::DidUpdateInterpolatedProgress();
  // everything else should keep reading `top_progress()` and let UIKit
  // interpolate.
  CGFloat interpolated_progress() const {
    return is_animating_ ? interpolated_progress_ : top_progress_;
  }

  // The obscured insets for the frame currently being composed. While
  // `is_animating()` this sweeps from the transition's starting insets to
  // `insets()`, since the latter is committed to the transition target up
  // front. Outside an animation the two are identical.
  UIEdgeInsets interpolated_insets() const {
    return is_animating_ ? interpolated_insets_ : insets_;
  }

  // Returns whether an animated transition is currently in progress.
  bool is_animating() const { return is_animating_; }

  // Returns the fullscreen state the UI has settled on, or is settling on
  // (kUIExpanded or kUICollapsed). This is committed as soon as a transition
  // starts, so it stays consistent with the progress even if the transition
  // animation is interrupted.
  FullscreenState settled_state() const { return settled_state_; }

  // Returns the duration of the current animation, if this is called inside of
  // an animation block while animating in or out of Fullscreen. Otherwise
  // returns zero.
  base::TimeDelta animation_duration() const { return animation_duration_; }

  // Incrementally changes the fullscreen progress based on a drag or scroll.
  // `velocity` is the current velocity of the scroll gesture (in pt/s).
  void IncrementalScroll(CGFloat amount, CGFloat velocity, PassKey);

  // Enters fullscreen mode. No-op if fullscreen is disabled.
  void EnterFullscreen(PassKey,
                       FullscreenModeTransitionTrigger trigger,
                       bool animated);

  // Exits fullscreen mode. If `animate_alongside` is non-nil and a transition
  // occurs, it is invoked synchronously after observers update state (inside
  // the UIKit animation block when `animated` is true).
  void ExitFullscreen(PassKey,
                      FullscreenModeTransitionTrigger trigger,
                      bool animated,
                      ProceduralBlock animate_alongside = nil);

  // Increments the disabled counter and exits fullscreen mode.
  void IncrementDisabledCounter(PassKey,
                                FullscreenModeTransitionTrigger trigger,
                                bool animated);

  // Decrements the disabled counter.
  void DecrementDisabledCounter(PassKey);

  // Returns the disabled counter.
  size_t disabled_count() const { return disabled_count_; }

  // Returns whether fullscreen is enabled.
  bool IsEnabled() const;

  // Enables or disables forced fullscreen mode for `feature`. Releasing the
  // last forcing feature expands toolbars unless they were already collapsed
  // before forcing began (and no explicit exit occurred in the meantime).
  void ForceFullscreen(PassKey, bool enable, ForceFullscreenFeature feature);

  // Clears all forced fullscreen features and exits fullscreen mode immediately
  // with `trigger`.
  void ExitForceFullscreen(PassKey, FullscreenModeTransitionTrigger trigger);

  // Clears forced fullscreen for `feature` without triggering an exit
  // transition on its own, allowing a subsequent `ExitFullscreen()` call to
  // record the caller's lifecycle trigger (e.g., navigation, tab switch, or
  // app backgrounding).
  void ClearForceFullscreen(PassKey, ForceFullscreenFeature feature);

  // Returns whether any feature is forcing fullscreen mode.
  bool IsForceFullscreen() const;

  // Returns the current fullscreen state.
  FullscreenState State() const;

  // Invalidates the current inset ranges and recalculates them by notifying
  // observers.
  void InvalidateInsetRange();

  // True while InvalidateInsetRange() is running.
  bool invalidating_inset_range() const { return invalidating_inset_range_; }

 private:
  friend class BrowserUserData<FullscreenBrowserAgent>;
  friend class FullscreenBrowserAgentTest;

  explicit FullscreenBrowserAgent(Browser* browser);

  // Updates the progress and broadcasts the change to observers.
  void UpdateProgressAndBroadcast(FullscreenTransition transition,
                                  FullscreenModeTransitionTrigger trigger,
                                  bool animated,
                                  ProceduralBlock animate_alongside = nil);

  // Settles a non-animated transition immediately, stopping any in-flight
  // animation and invoking `animate_alongside` after state updates drain.
  // `generation` is the `animation_generation_` token used to ignore superseded
  // transitions.
  void ApplyImmediateTransition(FullscreenTransition transition,
                                int generation,
                                ProceduralBlock animate_alongside);

  // Starts an animated UIKit spring transition alongside per-frame
  // interpolation from `start_progress` / `start_insets`. `generation` is the
  // `animation_generation_` token used to ignore superseded completions.
  void StartAnimatedTransition(FullscreenTransition transition,
                               FullscreenModeTransitionTrigger trigger,
                               CGFloat start_progress,
                               UIEdgeInsets start_insets,
                               int generation,
                               ProceduralBlock animate_alongside);

  // Internal helper that records exit metrics/timing and broadcasts an exit
  // transition regardless of whether forced fullscreen is active (used by
  // disablers, which take precedence over forced fullscreen).
  void ExitFullscreenInternal(FullscreenModeTransitionTrigger trigger,
                              bool animated,
                              ProceduralBlock animate_alongside = nil);

  // Queues a state update for all observers and drains the queue. Requests
  // made by observers while a broadcast is in flight are replayed once it
  // finishes, so the observer list is never iterated reentrantly.
  void NotifyObserversOfUpdatedState(
      base::TimeDelta duration = base::TimeDelta());

  // Queues a transition completion for all observers and drains the queue,
  // with the same deferral guarantee as NotifyObserversOfUpdatedState().
  void NotifyFullscreenDidTransition(FullscreenTransition transition);

  // Broadcasts the queued notifications until none is left. Does nothing when
  // called while a broadcast is in flight: the outermost call drains whatever
  // the observers queued.
  void FlushPendingNotifications();

  // Runs a single WillUpdateState()/DidUpdateState() broadcast. Only called by
  // FlushPendingNotifications().
  void BroadcastUpdatedState(base::TimeDelta duration);

  // Runs a single FullscreenDidTransition() broadcast. Only called by
  // FlushPendingNotifications().
  void BroadcastDidTransition(FullscreenTransition transition);

  // Handles the completion of the transition animation started by the
  // `generation`-th transition. Completions belonging to a superseded
  // transition are ignored.
  void AnimationDidComplete(FullscreenTransition transition,
                            int generation,
                            bool finished);

  // Records metrics and timing when an incremental scroll reaches a boundary.
  void RecordIncrementalScrollMetrics(CGFloat pre_scroll_top_progress,
                                      CGFloat pre_scroll_bottom_progress);

  // Records timing histograms and updates timestamps when entering/exiting
  // fullscreen.
  void RecordEnterFullscreenTiming();
  void RecordExitFullscreenTiming();

  // Starts per-frame interpolation alongside the UIKit animation, so that
  // observers whose UI is a non-linear function of progress or relies on
  // non-animatable properties can see intermediate values. `initial_velocity`
  // is normalized (fraction of remaining distance per second at t = 0).
  void StartInterpolatedProgressAnimation(base::TimeDelta duration,
                                          CGFloat initial_velocity);

  // Queues an interpolated progress update for `eased_progress` (a normalized
  // spring fraction in `[0, 1]` that may overshoot `1.0`, with exact `1.0`
  // settling to target values) and drains the notification queue so reentrant
  // observer calls cannot nest iteration.
  void NotifyObserversOfInterpolatedProgress(double eased_progress);

  // Updates `interpolated_progress_` and `interpolated_insets_` for
  // `eased_progress` (normalized spring fraction; exact `1.0` settles to target
  // values) and publishes them to observers. Only called by
  // `FlushPendingNotifications()`.
  void BroadcastInterpolatedProgress(double eased_progress);

  // Returns whether `insets_` should remain unchanged during state updates.
  // True when `ForceFullscreenFeature::kKeyboard` is the sole forcing feature
  // and fullscreen is neither disabled nor invalidating its inset range, so
  // collapsing the bottom toolbar above the keyboard does not resize the web
  // view's layout viewport.
  bool ShouldPreserveInsets() const;

  base::ObserverList<FullscreenBrowserAgentObserver, true> observers_;

  // The number of features currently disabling fullscreen.
  size_t disabled_count_ = 0;

  using ForceFullscreenFeatureSet =
      base::EnumSet<ForceFullscreenFeature,
                    ForceFullscreenFeature::kMinValue,
                    ForceFullscreenFeature::kMaxValue>;
  // The set of features currently forcing fullscreen mode.
  ForceFullscreenFeatureSet forced_features_;

  // True if toolbars were already collapsed when forced fullscreen started, so
  // releasing the last forcing feature keeps them collapsed unless an explicit
  // exit occurred in the meantime.
  bool was_collapsed_before_force_ = false;

  // The insets.
  UIEdgeInsets insets_ = UIEdgeInsetsZero;
  UIEdgeInsets min_insets_ = UIEdgeInsetsZero;
  UIEdgeInsets max_insets_ = UIEdgeInsetsZero;

  // True while InvalidateInsetRange() is running.
  bool invalidating_inset_range_ = false;

  // The progress in entering or exiting fullscreen. 1.0 indicates browser UI is
  // fully visible, 0.0 indicates browser UI is fully hidden (in fullscreen
  // mode).
  CGFloat top_progress_ = 1.0;
  CGFloat bottom_progress_ = 1.0;

  // True if the agent is currently broadcasting WillUpdateObscuredInsetRange.
  // Used to ensure AddObscuredInsetRange() is only called at the correct time.
  bool updating_obscured_insets_ = false;

  // True if the agent is currently broadcasting WillUpdateState. Used to
  // ensure AddObscuredInset() is only called a the correct time.
  bool updating_insets_ = false;

  // Tracks broadcasts requested reentrantly while `notifying_observers_` is
  // true so they can be replayed once the active broadcast unwinds.
  struct PendingNotifications {
    // Set when a WillUpdateState()/DidUpdateState() broadcast is pending.
    std::optional<base::TimeDelta> state_update_duration;
    // Set when a `DidUpdateInterpolatedProgress()` tick or final `1.0` settle
    // (after completion or interruption) is pending.
    std::optional<double> interpolated_progress;
    // Set when a FullscreenDidTransition() broadcast is pending.
    std::optional<FullscreenTransition> completed_transition;

    bool HasAny() const {
      return state_update_duration.has_value() ||
             interpolated_progress.has_value() ||
             completed_transition.has_value();
    }
  };

  // True while `FlushPendingNotifications()` is actively draining broadcasts.
  bool notifying_observers_ = false;

  // Queued broadcasts to drain.
  PendingNotifications pending_notifications_;

  // True if an animated fullscreen transition is currently in progress.
  bool is_animating_ = false;

  // Incremented every time a transition starts. Bound into the animation
  // completion callback so that a completion fired by an animation that has
  // since been superseded can be identified and discarded.
  int animation_generation_ = 0;

  // The fullscreen state the UI has settled on, or is settling on. Committed
  // when the transition starts, alongside the progress.
  FullscreenState settled_state_ = FullscreenState::kUIExpanded;

  // The time at which the user entered fullscreen.
  std::optional<base::TimeTicks> time_entered_fullscreen_ = std::nullopt;

  // The time at which the user exited fullscreen.
  std::optional<base::TimeTicks> time_exited_fullscreen_ =
      base::TimeTicks::Now();

  // The animation duration for the current transition.
  base::TimeDelta animation_duration_ = base::TimeDelta();

  // The current velocity of the scroll gesture.
  CGFloat scroll_velocity_ = 0.0;

  // Starting progress and obscured insets captured when an animated transition
  // begins.
  CGFloat start_progress_ = 1.0;
  UIEdgeInsets start_insets_ = UIEdgeInsetsZero;

  // The progress and obscured insets for the frame currently being composed.
  // Only meaningful while `is_animating_`; see `interpolated_progress()` and
  // `interpolated_insets()`.
  CGFloat interpolated_progress_ = 1.0;
  UIEdgeInsets interpolated_insets_ = UIEdgeInsetsZero;

  // Drives `interpolated_progress_` and `interpolated_insets_`. Created lazily
  // on the first animated transition and reused thereafter.
  FullscreenProgressAnimator* progress_animator_ = nil;

  // The obscured inset for the keyboard when visible.
  CGFloat keyboard_obscured_inset_ = 0.0;

  // The most recently broadcast content insets and fullscreen progress.
  UIEdgeInsets last_broadcast_content_insets_ = UIEdgeInsetsZero;
  CGFloat last_broadcast_top_progress_ = 1.0;
  CGFloat last_broadcast_bottom_progress_ = 1.0;

  base::WeakPtrFactory<FullscreenBrowserAgent> weak_ptr_factory_{this};
};

#endif  // IOS_CHROME_BROWSER_FULLSCREEN_MODEL_FULLSCREEN_BROWSER_AGENT_H_
