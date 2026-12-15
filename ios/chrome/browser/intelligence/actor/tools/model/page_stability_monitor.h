// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_TOOLS_MODEL_PAGE_STABILITY_MONITOR_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_TOOLS_MODEL_PAGE_STABILITY_MONITOR_H_

#import <vector>

#import "base/functional/callback.h"
#import "base/location.h"
#import "base/memory/weak_ptr.h"
#import "base/scoped_observation.h"
#import "base/timer/timer.h"
#import "base/types/expected.h"
#import "components/page_content_annotations/core/page_stability_state.h"
#import "ios/chrome/browser/intelligence/actor/tools/public/actor_tool_types.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/web_state_observer.h"

namespace web {
class NavigationContext;
class WebFrame;
class WebState;
}  // namespace web

namespace actor {

class IOSPageStabilityMonitorDelegate;

// Monitors page stability signals to determine when a page has settled.
//
// Mostly mirrored from the class used by the Desktop actor:
// https://source.chromium.org/chromium/chromium/src/+/main:components/page_content_annotations/content/renderer/page_stability_monitor.h;l=32;drc=924b5bcf53a392fa97f0d517c0d8df67d2cffb1f
class PageStabilityMonitor : public web::WebStateObserver,
                             public web::WebFramesManager::Observer {
 public:
  using PageStabilityState = ::page_content_annotations::PageStabilityState;
  using State = PageStabilityState;
  using NotifyWhenStableCallback = base::OnceCallback<void()>;

  PageStabilityMonitor(base::WeakPtr<web::WebFrame> target_frame,
                       web::WebState* web_state);
  PageStabilityMonitor(
      base::WeakPtr<web::WebFrame> target_frame,
      std::unique_ptr<IOSPageStabilityMonitorDelegate> delegate,
      web::WebState* web_state);
  ~PageStabilityMonitor() override;

  // Invokes the given callback when the page is deemed stable enough for an
  // observation to take place or when the document is no longer active.
  //
  // `observation_delay` is the amount of time to wait before starting to wait
  // for page stability.
  void NotifyWhenStable(base::TimeDelta observation_delay,
                        NotifyWhenStableCallback callback);

  const std::vector<State>& StateHistoryForTesting() const {
    return state_history_;
  }

 private:
  friend class PageStabilityMonitorTest;

  // web::WebStateObserver:
  void DidFinishNavigation(web::WebState* web_state,
                           web::NavigationContext* navigation_context) override;
  void WebStateDestroyed(web::WebState* web_state) override;

  // web::WebFramesManager::Observer:
  void WebFrameBecameUnavailable(web::WebFramesManager* web_frames_manager,
                                 const std::string& frame_id,
                                 bool removing_all_frames) override;

  // Synchronously moves to the given state.
  void MoveToState(PageStabilityState new_state);

  // Returns a closure that synchronously moves to the given state. This avoids
  // the extra scheduling hop of `PostMoveToStateClosure`, which is useful if
  // the closure is already being scheduled to run in a separate task.
  base::OnceClosure MoveToStateClosure(PageStabilityState new_state);

  // Helper that provides a closure that invokes MoveToState with the given
  // State on the default task queue for the sequence that created this object.
  base::OnceClosure PostMoveToStateClosure(
      PageStabilityState new_state,
      base::TimeDelta delay = base::TimeDelta(),
      const base::Location& location = base::Location::Current());

  void CheckStateTransition(PageStabilityState old_state,
                            PageStabilityState new_state);

  void OnStabilityResult(ToolExecutionResult result);
  void OnWebFrameGoingAway();
  void OnTimeout();
  void StopMonitoring();
  void Teardown();

  base::WeakPtr<web::WebFrame> target_frame_;
  bool web_frame_did_go_away_ = false;
  PageStabilityState state_ = PageStabilityState::kInitial;

  NotifyWhenStableCallback is_stable_callback_;

  // Amount of time to delay before monitoring begins.
  base::TimeDelta monitoring_start_delay_;

  // The time at which monitoring begins.
  base::TimeTicks start_monitoring_time_;

  // Amount of time to delay before invoking the callback.
  base::TimeDelta callback_invoke_delay_;

  // Tracks the result of checking the page for stability to propagate any
  // error codes.
  ToolExecutionResult final_result_ = ToolExecutionResult::Ok();

  bool monitoring_complete_ = false;

  std::vector<State> state_history_ = {State::kInitial};

  std::unique_ptr<IOSPageStabilityMonitorDelegate> delegate_;

  base::ScopedObservation<web::WebState, web::WebStateObserver>
      web_state_observation_{this};
  base::ScopedObservation<web::WebFramesManager,
                          web::WebFramesManager::Observer>
      web_frames_manager_observation_{this};

  base::WeakPtrFactory<PageStabilityMonitor> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_TOOLS_MODEL_PAGE_STABILITY_MONITOR_H_
