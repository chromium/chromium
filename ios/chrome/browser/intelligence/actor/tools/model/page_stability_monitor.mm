// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/tools/model/page_stability_monitor.h"

#import <iostream>
#import <memory>
#import <string_view>
#import <utility>

#import "base/check.h"
#import "base/check_op.h"
#import "base/functional/callback.h"
#import "base/memory/scoped_refptr.h"
#import "base/no_destructor.h"
#import "base/notreached.h"
#import "base/state_transitions.h"
#import "base/task/sequenced_task_runner.h"
#import "base/time/time.h"
#import "components/actor/core/journal_details_builder.h"
#import "components/actor/core/page_stability_monitor_delegate.h"
#import "components/page_content_annotations/core/page_stability_event.h"
#import "components/page_content_annotations/core/page_stability_state.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/ios_page_stability_monitor_delegate.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/page_stability_java_script_feature.h"
#import "ios/chrome/browser/intelligence/actor/tools/utils/actor_tool_utils.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/web_state.h"

namespace actor {

using State = ::page_content_annotations::PageStabilityState;

PageStabilityMonitor::PageStabilityMonitor(
    base::WeakPtr<web::WebFrame> target_frame,
    web::WebState* web_state)
    : PageStabilityMonitor(target_frame,
                           std::make_unique<IOSPageStabilityMonitorDelegate>(),
                           web_state) {}

PageStabilityMonitor::PageStabilityMonitor(
    base::WeakPtr<web::WebFrame> target_frame,
    std::unique_ptr<IOSPageStabilityMonitorDelegate> delegate,
    web::WebState* web_state)
    : target_frame_(target_frame), delegate_(std::move(delegate)) {
  CHECK(delegate_);
  if (web_state) {
    web_state_observation_.Observe(web_state);
    if (web::WebFramesManager* frames_manager =
            FindFramesManagerForFrame(web_state, target_frame_.get())) {
      web_frames_manager_observation_.Observe(frames_manager);
    }
  }
}

PageStabilityMonitor::~PageStabilityMonitor() {
  if (state_ == State::kInitial || state_ == State::kDone) {
    return;
  }

  if (target_frame_) {
    // Requester went away while the frame is alive (Desktop:
    // `kMojoDisconnected`).
    MoveToState(State::kMojoDisconnected);
  } else {
    OnWebFrameGoingAway();
  }
  CHECK_EQ(state_, State::kDone);
}

void PageStabilityMonitor::NotifyWhenStable(base::TimeDelta observation_delay,
                                            NotifyWhenStableCallback callback) {
  CHECK_EQ(state_, State::kInitial);
  CHECK(!is_stable_callback_);
  is_stable_callback_ = std::move(callback);

  delegate_->OnEvent(
      page_content_annotations::PageStabilityMonitorStartEvent{});

  if (!target_frame_ || web_frame_did_go_away_) {
    MoveToState(State::kRenderFrameGoingAway);
    return;
  }

  monitoring_start_delay_ = observation_delay;

  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&PageStabilityMonitor::OnTimeout,
                     weak_ptr_factory_.GetWeakPtr()),
      delegate_->GetTimeoutDelay());

  MoveToState(State::kMonitorStartDelay);
}

void PageStabilityMonitor::MoveToState(State new_state) {
  if (state_ == State::kDone) {
    return;
  }

  CheckStateTransition(state_, new_state);
  delegate_->WillMoveToState(new_state);

  state_ = new_state;
  state_history_.push_back(state_);
  switch (state_) {
    case State::kInitial: {
      NOTREACHED();
    }
    case State::kMonitorStartDelay: {
      delegate_->OnEvent(
          page_content_annotations::PageStabilityMonitorStartDelayEvent{
              .delay = monitoring_start_delay_});
      PostMoveToStateClosure(State::kStartMonitoring, monitoring_start_delay_)
          .Run();
      break;
    }
    case State::kStartMonitoring: {
      start_monitoring_time_ = base::TimeTicks::Now();

      if (!target_frame_) {
        OnWebFrameGoingAway();
        break;
      }

      if (target_frame_->GetBrowserState()) {
        PageStabilityJavaScriptFeature::GetInstance()->WaitForStability(
            target_frame_,
            base::BindOnce(&PageStabilityMonitor::OnStabilityResult,
                           weak_ptr_factory_.GetWeakPtr()));
      }
      break;
    }
    case State::kTimeout: {
      if (final_result_.IsOk()) {
        final_result_ =
            ToolExecutionResult(mojom::ActionResultCode::kToolTimeout);
      }
      StopMonitoring();
      MoveToState(State::kInvokeCallback);
      break;
    }
    case State::kMonitorCompleted: {
      base::TimeDelta min_wait_time = delegate_->GetMinWait();

      base::TimeDelta callback_invoke_delay;
      if (min_wait_time.is_positive()) {
        base::TimeDelta elapsed_time =
            base::TimeTicks::Now() - start_monitoring_time_;
        callback_invoke_delay = min_wait_time - elapsed_time;
      }

      if (callback_invoke_delay.is_positive()) {
        callback_invoke_delay_ = callback_invoke_delay;
        MoveToState(State::kDelayCallback);
      } else {
        MoveToState(State::kInvokeCallback);
      }
      break;
    }
    case State::kDelayCallback: {
      CHECK(callback_invoke_delay_.is_positive());
      PostMoveToStateClosure(State::kInvokeCallback, callback_invoke_delay_)
          .Run();
      break;
    }
    case State::kInvokeCallback: {
      CHECK(is_stable_callback_);

      // Transition to `kDone` before running the callback in case the callback
      // destroys this object.
      NotifyWhenStableCallback callback = std::move(is_stable_callback_);
      MoveToState(State::kDone);

      std::move(callback).Run();
      break;
    }
    case State::kRenderFrameGoingAway: {
      final_result_ =
          ToolExecutionResult(mojom::ActionResultCode::kFrameWentAway);
      StopMonitoring();
      MoveToState(State::kInvokeCallback);
      break;
    }
    case State::kMojoDisconnected: {
      StopMonitoring();
      MoveToState(State::kDone);
      break;
    }
    case State::kDone: {
      Teardown();
      break;
    }
    // This state is not used for `PageStabilityMonitor` on iOS.
    case State::kWaitForNavigation:
      NOTREACHED();
  }
}

void PageStabilityMonitor::StopMonitoring() {
  delegate_->OnEvent(page_content_annotations::PageStabilityMonitorStopEvent{});
  if (target_frame_ && target_frame_->GetBrowserState()) {
    PageStabilityJavaScriptFeature::GetInstance()->CancelWaitForStability(
        target_frame_.get());
  }
}

void PageStabilityMonitor::Teardown() {
  web_frames_manager_observation_.Reset();
  web_state_observation_.Reset();
  delegate_->OnEvent(
      page_content_annotations::PageStabilityMonitorTearDownEvent{});
  weak_ptr_factory_.InvalidateWeakPtrsAndDoom();
}

base::OnceClosure PageStabilityMonitor::MoveToStateClosure(State new_state) {
  return base::BindOnce(&PageStabilityMonitor::MoveToState,
                        weak_ptr_factory_.GetWeakPtr(), new_state);
}

base::OnceClosure PageStabilityMonitor::PostMoveToStateClosure(
    State new_state,
    base::TimeDelta delay) {
  return base::BindOnce(
      [](scoped_refptr<base::SequencedTaskRunner> task_runner,
         base::OnceClosure task, base::TimeDelta delay) {
        task_runner->PostDelayedTask(FROM_HERE, std::move(task), delay);
      },
      base::SequencedTaskRunner::GetCurrentDefault(),
      MoveToStateClosure(new_state), delay);
}

void PageStabilityMonitor::OnStabilityResult(ToolExecutionResult result) {
  // Guard against intermediate terminal states as well as `kDone` because
  // `CheckStateTransition()` uses a release `CHECK` if a callback ever fires
  // re-entrantly during `StopMonitoring()`.
  if (state_ == State::kDone || state_ == State::kInvokeCallback ||
      state_ == State::kTimeout || state_ == State::kRenderFrameGoingAway ||
      state_ == State::kMojoDisconnected) {
    return;
  }
  if (result.code() == mojom::ActionResultCode::kFrameWentAway ||
      !target_frame_) {
    OnWebFrameGoingAway();
    return;
  }
  final_result_ = result;
  if (!result.IsOk()) {
    if (result.code() != mojom::ActionResultCode::kToolTimeout) {
      delegate_->OnMonitoringError();
    }
    OnTimeout();
    return;
  }
  if (!monitoring_complete_) {
    monitoring_complete_ = true;
    MoveToState(State::kMonitorCompleted);
  }
}

void PageStabilityMonitor::DidFinishNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  if (!navigation_context || navigation_context->IsSameDocument() ||
      !navigation_context->HasCommitted()) {
    return;
  }
  OnWebFrameGoingAway();
}

void PageStabilityMonitor::WebStateDestroyed(web::WebState* web_state) {
  web_frames_manager_observation_.Reset();
  web_state_observation_.Reset();
  OnWebFrameGoingAway();
}

void PageStabilityMonitor::WebFrameBecameUnavailable(
    web::WebFramesManager* web_frames_manager,
    const std::string& frame_id) {
  if (target_frame_ && target_frame_->GetFrameId() != frame_id) {
    return;
  }
  web_frames_manager_observation_.Reset();
  OnWebFrameGoingAway();
}

void PageStabilityMonitor::OnWebFrameGoingAway() {
  // Record that the target frame was lost so `NotifyWhenStable()` can bail out
  // immediately if monitoring has not started yet.
  web_frame_did_go_away_ = true;
  // Only active monitoring states can transition to `kRenderFrameGoingAway`.
  switch (state_) {
    case State::kMonitorStartDelay:
    case State::kStartMonitoring:
    case State::kDelayCallback:
      MoveToState(State::kRenderFrameGoingAway);
      break;
    case State::kInitial:
    case State::kWaitForNavigation:
    case State::kMonitorCompleted:
    case State::kTimeout:
    case State::kInvokeCallback:
    case State::kRenderFrameGoingAway:
    case State::kMojoDisconnected:
    case State::kDone:
      break;
  }
}

void PageStabilityMonitor::OnTimeout() {
  MoveToState(State::kTimeout);
}

void PageStabilityMonitor::CheckStateTransition(State old_state,
                                                State new_state) {
  static const base::NoDestructor<base::StateTransitions<State>> transitions(
      base::StateTransitions<State>({
          // clang-format off
          {State::kInitial, {
              State::kMonitorStartDelay,
              State::kRenderFrameGoingAway}},
          {State::kMonitorStartDelay, {
              State::kStartMonitoring,
              State::kTimeout,
              State::kRenderFrameGoingAway,
              State::kMojoDisconnected}},
          {State::kStartMonitoring, {
              State::kMonitorCompleted,
              State::kTimeout,
              State::kRenderFrameGoingAway,
              State::kMojoDisconnected}},
          {State::kTimeout, {
              State::kInvokeCallback}},
          {State::kMonitorCompleted, {
              State::kDelayCallback,
              State::kInvokeCallback}},
          {State::kDelayCallback, {
              State::kInvokeCallback,
              State::kTimeout,
              State::kRenderFrameGoingAway,
              State::kMojoDisconnected}},
          {State::kRenderFrameGoingAway, {
              State::kInvokeCallback}},
          {State::kMojoDisconnected, {
              State::kDone}},
          {State::kInvokeCallback, {
              State::kDone}},
          {State::kDone, {}}
          // clang-format on
      }));
  CHECK((transitions)->IsTransitionValid((old_state), (new_state)))
      << "Invalid transition: " << old_state << " -> " << new_state;
}

}  // namespace actor
