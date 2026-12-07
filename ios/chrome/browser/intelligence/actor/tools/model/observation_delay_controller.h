// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_TOOLS_MODEL_OBSERVATION_DELAY_CONTROLLER_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_TOOLS_MODEL_OBSERVATION_DELAY_CONTROLLER_H_

#import <memory>
#import <optional>
#import <ostream>
#import <string_view>
#import <vector>

#import "base/functional/callback.h"
#import "base/location.h"
#import "base/memory/weak_ptr.h"
#import "base/scoped_observation.h"
#import "base/time/time.h"
#import "base/timer/timer.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/web/public/web_state_observer.h"

namespace web {
class WebFrame;
class WebState;
class WebStateObserver;
class NavigationContext;
}  // namespace web

namespace actor {

class AggregatedJournal;
class PageStabilityMonitor;
class ObservationDelayMetrics;
struct ToolExecutionResult;

// Observes a page during tool-use and determines when the page has settled
// after an action and is ready for an observation.
//
// Mirrored from the desktop equivalent at:
// https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/actor/tools/observation_delay_controller.h;l=39;drc=5948d13accdd1c0a814b950a7b4b12b84fca004a
class ObservationDelayController : public web::WebStateObserver {
 public:
  enum class Result {
    kOk,
    // This is returned if the primary main frame starts a new navigation
    // while we are waiting.
    kPageNavigated,
  };

  using ReadyCallback = base::OnceCallback<void(Result)>;

  enum class State {
    kInitial,
    kWaitForPageStability,
    kWaitForLoadCompletion,
    kDelayForLcp,
    kWaitForAutofillPredictions,
    kPageNavigated,
    kDidTimeout,
    kDone
  };

  ObservationDelayController(ActorTaskId task_id, AggregatedJournal* journal);
  ~ObservationDelayController() override;

  // Waits for page stability on the given `web_frame`, returning the result via
  // `callback`.
  void Wait(base::WeakPtr<web::WebState> web_state,
            base::WeakPtr<web::WebFrame> web_frame,
            ReadyCallback callback);

  // Returns the history of states this controller has gone through.
  const std::vector<State>& StateHistoryForTesting() const {
    return state_history_;
  }

  // The count of consecutive navigations that have happened and caused the
  // Result::kPageNavigated. Once the number exceeds the maximum, subsequent
  // navigations are ignored and `this` continues observing the page.
  size_t NavigationCount() const;
  void SetNavigationCount(size_t count);

  // For testing only: allows tests to be notified of state changes.
  using StateChangeTestingCallback = base::RepeatingCallback<void(State)>;
  void SetStateChangeCallbackForTesting(StateChangeTestingCallback callback) {
    state_change_testing_callback_ = std::move(callback);
  }

  // Pauses the observation delay timeout while waiting on the user.
  void Pause();

  // Resumes the observation delay timeout with its remaining budget.
  void Resume();

 private:
  friend class ObservationDelayControllerTest;

  // web::WebStateObserver
  void DidStartNavigation(web::WebState* web_state,
                          web::NavigationContext* navigation_context) override;
  void DidStopLoading(web::WebState* web_state) override;
  void WebStateDestroyed(web::WebState* web_state) override;

  // Transitions the state machine from `state_` to `state`.
  //
  // Callers should only use this from an async context (e.g. in a callback).
  void MoveToState(State state);

  // Updates `web_frame_` to the current main web frame of `web_state_` if
  // `web_frame_` is not currently set or valid.
  void UpdateTargetFrameIfNeeded();

  // A helper to post a task that calls `MoveToState`.
  //
  // Callers should use this from synchronous contexts so that all state
  // transitions happen asynchronously on a sequence.
  base::OnceClosure PostMoveToStateClosure(
      State new_state,
      base::TimeDelta delay = base::TimeDelta(),
      const base::Location& location = base::Location::Current());

  // Uses the PageStabilityMonitor to wait for the page to be stable.
  void WaitForPageStability();

  // Invoked when `PageStabilityMonitor` finishes waiting for stability.
  void OnPageStable();

  // Triggers JavaScript-based Largest Contentful Paint (LCP) observation on
  // `web_frame_` and waits up to the configured timeout for LCP completion.
  void DelayForLcp();

  // Invoked when `WaitForLcp()` finishes waiting or times out.
  void OnLcpDelayFinished(ToolExecutionResult result);

  // Returns whether the controller should delay for LCP after page stability.
  bool ShouldDelayForLcp() const;

  // Waits for Autofill to finish parsing and predicting form fields on the
  // page.
  void WaitForAutofillPredictions();

  // Callback triggered when Autofill predictions arrive or the timeout expires.
  void OnAutofillPredictionsFinished();

  // CHECKs that the transition from `old_state` to `new_state` is valid.
  void CheckStateTransition(State old_state, State new_state);
  // These are needed to support CheckStateTransition.
  friend std::ostream& operator<<(
      std::ostream& o,
      const ObservationDelayController::State& state);
  static std::string_view StateToString(State state);

  base::WeakPtr<web::WebState> web_state_;
  base::WeakPtr<web::WebFrame> web_frame_;
  ActorTaskId task_id_;
  base::WeakPtr<AggregatedJournal> journal_;
  ReadyCallback ready_callback_;
  State state_ = State::kInitial;
  std::vector<State> state_history_ = {state_};
  Result result_ = Result::kOk;
  size_t navigation_count_ = 0;

  // Timer that enforces the overall observation delay timeout.
  base::OneShotTimer timeout_timer_;
  // Remaining timeout duration saved when `Pause()` stops `timeout_timer_`.
  std::optional<base::TimeDelta> paused_timeout_remaining_;

  std::unique_ptr<PageStabilityMonitor> page_stability_monitor_;

  std::unique_ptr<ObservationDelayMetrics> metrics_;

  StateChangeTestingCallback state_change_testing_callback_;

  base::ScopedObservation<web::WebState, web::WebStateObserver>
      web_state_observation_{this};

  base::WeakPtrFactory<ObservationDelayController> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_TOOLS_MODEL_OBSERVATION_DELAY_CONTROLLER_H_
