// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/page/page_animator.h"

#include <utility>

#include "base/auto_reset.h"
#include "base/time/time.h"
#include "cc/animation/animation_host.h"
#include "third_party/blink/public/common/performance/time_clamper.h"
#include "third_party/blink/renderer/core/animation/document_animations.h"
#include "third_party/blink/renderer/core/animation/document_timeline.h"
#include "third_party/blink/renderer/core/css/css_value.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/document_lifecycle.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/dom/scripted_animation_controller.h"
#include "third_party/blink/renderer/core/event_interface_names.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/loader/document_loader.h"
#include "third_party/blink/renderer/core/page/chrome_client.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/page/scrolling/sync_scroll_attempt_heuristic.h"
#include "third_party/blink/renderer/core/page/validation_message_client.h"
#include "third_party/blink/renderer/core/paint/paint_layer_scrollable_area.h"
#include "third_party/blink/renderer/core/svg/svg_document_extensions.h"
#include "third_party/blink/renderer/core/view_transition/page_reveal_event.h"
#include "third_party/blink/renderer/core/view_transition/view_transition.h"
#include "third_party/blink/renderer/core/view_transition/view_transition_supplement.h"
#include "third_party/blink/renderer/core/view_transition/view_transition_utils.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/instrumentation/tracing/trace_event.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"

namespace blink {

namespace {

// We walk through all the frames in DOM tree order and get all the documents
DocumentsVector GetAllDocuments(Frame* main_frame) {
  DocumentsVector documents;
  for (Frame* frame = main_frame; frame; frame = frame->Tree().TraverseNext()) {
    if (auto* local_frame = DynamicTo<LocalFrame>(frame)) {
      Document* document = local_frame->GetDocument();
      bool can_throttle =
          document->View() && document->View()->CanThrottleRendering();
      documents.emplace_back(std::make_pair(document, can_throttle));
    }
  }
  return documents;
}

void UpdateAnimationsForDocument(
    Document* document,
    bool can_throttle,
    base::TimeTicks monotonic_animation_start_time) {
  if (!document->View()) {
    document->GetDocumentAnimations().UpdateAnimationTimingForAnimationFrame();
  } else if (!can_throttle) {
    document->View()->ServiceScrollAnimations(monotonic_animation_start_time);
  }
}

// Returns true if scripted animation work for `window` should be skipped
// because `window` is null or frozen/paused while `should_skip_when_paused` is
// enabled.
bool ShouldSkipWindow(const LocalDOMWindow* window,
                      bool should_skip_when_paused) {
  return !window ||
         (should_skip_when_paused && window->IsContextFrozenOrPaused());
}

}  // namespace

PageAnimator::PageAnimator(Page& page) : page_(page) {}

void PageAnimator::Trace(Visitor* visitor) const {
  visitor->Trace(page_);
}

void PageAnimator::ServiceScriptedAnimations(
    base::TimeTicks monotonic_animation_start_time) {
  if (servicing_animations_) {
    has_deferred_service_scripted_animations_ = true;
    return;
  }

  base::AutoReset<bool> servicing(&servicing_animations_, true);

  const bool should_skip_when_paused =
      RuntimeEnabledFeatures::PageAnimatorSkipWhenPausedEnabled();
  if (should_skip_when_paused && page_->Paused()) {
    has_deferred_service_scripted_animations_ = true;
    page_->GetValidationMessageClient().LayoutOverlay();
    return;
  }

  // Once we are inside a frame's lifecycle, the AnimationClock should hold its
  // time value until the end of the frame.
  Clock().SetAllowedToDynamicallyUpdateTime(false);
  Clock().UpdateTime(monotonic_animation_start_time);

  DocumentsVector documents = GetAllDocuments(page_->MainFrame());
  for (const auto& [document, can_throttle] : documents) {
    static TimeClamper time_clamper;
    base::TimeTicks animation_time = document->Timeline().CalculateZeroTime();
    if (monotonic_animation_start_time > animation_time) {
      animation_time += time_clamper.ClampTimeResolution(
          monotonic_animation_start_time - animation_time,
          document->domWindow()->CrossOriginIsolatedCapability());
    }
    document->GetAnimationClock().SetAllowedToDynamicallyUpdateTime(false);
    // TODO(crbug.com/1497922) timestamps outside rendering updates should also
    // be coarsened.
    document->GetAnimationClock().UpdateTime(animation_time);
  }

  TRACE_EVENT0("blink,rail", "PageAnimator::serviceScriptedAnimations");
  if (!RuntimeEnabledFeatures::EventTimingMatchingHTMLEnabled()) {
    for (const auto& [document, can_throttle] : documents) {
      if (ShouldSkipWindow(document->domWindow(), should_skip_when_paused)) {
        continue;
      }
      UpdateAnimationsForDocument(document, can_throttle,
                                  monotonic_animation_start_time);
    }
  }

  ControllersVector controllers{};
  for (const auto& document : documents) {
    controllers.emplace_back(document.first->GetScriptedAnimationController(),
                             document.second);
  }
  // TODO(crbug.com/1499981): This should be removed once synchronized scrolling
  // impact is understood.
  SyncScrollAttemptHeuristic heuristic(page_->MainFrame());
  ServiceScriptedAnimations(monotonic_animation_start_time, controllers);
  if (should_skip_when_paused && page_->Paused()) {
    has_deferred_service_scripted_animations_ = true;
  }
  page_->GetValidationMessageClient().LayoutOverlay();
  MaybeScheduleDeferredAnimations();
}

void PageAnimator::ServiceScriptedAnimations(
    base::TimeTicks monotonic_time_now,
    const ControllersVector& controllers) {
  const bool should_skip_when_paused =
      RuntimeEnabledFeatures::PageAnimatorSkipWhenPausedEnabled();
  Vector<wtf_size_t> active_controllers_ids{};
  HeapVector<Member<ScriptedAnimationController>> active_controllers{};
  for (wtf_size_t i = 0; i < controllers.size(); ++i) {
    auto& [controller, can_throttle] = controllers[i];
    if (!controller->GetExecutionContext() ||
        controller->GetExecutionContext()->IsContextFrozenOrPaused()) {
      continue;
    }

    LocalDOMWindow* window = controller->GetWindow();
    auto* loader = window->document()->Loader();
    if (!loader) {
      continue;
    }

    base::TimeDelta document_timeline_time =
        window->document()->Timeline().CurrentTimeDelta().value();
    controller->SetCurrentFrameTimeMs(document_timeline_time.InMillisecondsF());
    controller->SetCurrentFrameLegacyTimeMs(
        loader->GetTiming()
            .MonotonicTimeToPseudoWallTime(
                window->document()->Timeline().CalculateZeroTime() +
                document_timeline_time)
            .InMillisecondsF());
    if (can_throttle) {
      continue;
    }
    auto* animator = controller->GetPageAnimator();
    if (animator && controller->HasFrameCallback()) {
      animator->SetCurrentFrameHadRaf();
    }
    if (!RuntimeEnabledFeatures::EventTimingMatchingHTMLEnabled() &&
        !controller->HasScheduledFrameTasks()) {
      continue;
    }
    active_controllers_ids.emplace_back(i);
    active_controllers.emplace_back(controller);
  }

  Vector<base::TimeDelta> time_intervals(active_controllers.size());
  // TODO(rendering-dev): calls to Now() are expensive on ARM architectures.
  // We can avoid some of these calls by filtering out calls to controllers
  // where the function() invocation won't do any work (e.g., because there
  // are no events to dispatch).
  const auto run_for_all_active_controllers_with_timing =
      [&](const auto& function) {
        auto start_time = base::TimeTicks::Now();
        for (wtf_size_t i = 0; i < active_controllers.size(); ++i) {
          if (ShouldSkipWindow(active_controllers[i]->GetWindow(),
                               should_skip_when_paused)) {
            continue;
          }
          function(i);
          auto end_time = base::TimeTicks::Now();
          time_intervals[i] += end_time - start_time;
          start_time = end_time;
        }
      };

  // Unlike run_for_all_active_controllers_with_timing, this iterates over all
  // controllers (not just active ones). We explicitly track timing: accumulate
  // elapsed time for active controllers, and report to the frame scheduler for
  // others.
  const auto run_for_all_controllers_with_timing = [&](const auto& function) {
    wtf_size_t active_controller_id = 0;
    auto start_time = base::TimeTicks::Now();
    for (wtf_size_t i = 0; i < controllers.size(); ++i) {
      function(i);
      auto end_time = base::TimeTicks::Now();
      if (active_controller_id < active_controllers_ids.size() &&
          i == active_controllers_ids[active_controller_id]) {
        time_intervals[active_controller_id++] += end_time - start_time;
      } else {
        // For non active controllers (e.g. which can throttle)
        // that's the only timing we need to measure.
        if (const auto* window = controllers[i].first->GetWindow()) {
          if (auto* frame = window->document()->GetFrame()) {
            frame->GetFrameScheduler()->AddTaskTime(end_time - start_time);
          }
        }
      }
      start_time = end_time;
    }
  };

  // https://html.spec.whatwg.org/multipage/webappapis.html#event-loop-processing-model

  // 6. For each doc of docs, reveal doc.
  //
  // The event will be dispatched if the filter returns true. The sequencing
  // here is important:
  // 1. Resolve the view transition based on @view-transition and set it to
  //    the event. This happens in the filter so before the event is fired.
  // 2. Dispatch the pagereveal event
  // 3. Activate the view transition
  auto page_reveal_event_filter = BindRepeating([](const LocalDOMWindow* window,
                                                   Event* event) {
    PageRevealEvent* page_reveal = DynamicTo<PageRevealEvent>(event);
    if (!page_reveal) {
      return false;
    }

    // pagereveal is only fired on Documents.
    CHECK(window);
    CHECK(window->document());
    CHECK(!window->HasBeenRevealed());

    if (auto* supplement = window->document()->GetViewTransitionsIfExists()) {
      DOMViewTransition* view_transition =
          supplement->ResolveCrossDocumentViewTransition();
      page_reveal->SetViewTransition(view_transition);
    }

    return true;
  });

  run_for_all_active_controllers_with_timing([&](wtf_size_t i) {
    LocalDOMWindow* window = active_controllers[i]->GetWindow();
    bool pagereveal_dispatched = active_controllers[i]->DispatchEvents(
        blink::BindRepeating(page_reveal_event_filter, WrapPersistent(window)));

    if (pagereveal_dispatched) {
      window->SetHasBeenRevealed(true);
      if (ViewTransition* transition =
              ViewTransitionUtils::GetTransition(*window->document());
          transition && transition->IsForNavigationOnNewDocument()) {
        transition->ActivateFromSnapshot();
      }
    }
  });

  // 7. For each doc of docs, flush autofocus candidates for doc if its node
  // navigable is a top-level traversable.
  run_for_all_active_controllers_with_timing([&](wtf_size_t i) {
    if (const auto* window = active_controllers[i]->GetWindow()) {
      window->document()->FlushAutofocusCandidates();
    }
  });

  // 8. For each doc of docs, run the resize steps for doc.
  run_for_all_controllers_with_timing([&](wtf_size_t i) {
    if (ShouldSkipWindow(controllers[i].first->GetWindow(),
                         should_skip_when_paused)) {
      return;
    }
    controllers[i].first->DispatchEvents(BindRepeating([](Event* event) {
      return event->type() == event_type_names::kResize;
    }));
  });

  // 9. For each doc of docs, run the scroll steps for doc.
  run_for_all_active_controllers_with_timing([&](wtf_size_t i) {
    auto scope = SyncScrollAttemptHeuristic::GetScrollHandlerScope();
    active_controllers[i]->DispatchEvents(BindRepeating([](Event* event) {
      return event->type() == event_type_names::kScroll ||
             event->type() == event_type_names::kScrollsnapchange ||
             event->type() == event_type_names::kScrollsnapchanging ||
             event->type() == event_type_names::kScrollend;
    }));
  });

  // 10. For each doc of docs, evaluate media queries and report changes for
  // doc.
  // CallMediaQueryListListeners handles legacy mql.addListener() callbacks,
  // while DispatchEvents handles standard mql.addEventListener('change')
  // events. Both must be dispatched in Step 10 per spec.
  run_for_all_active_controllers_with_timing([&](wtf_size_t i) {
    active_controllers[i]->CallMediaQueryListListeners();
    // `CallMediaQueryListListeners()` runs script that may pause, freeze, or
    // detach the window. Skip dispatching `MediaQueryListEvent`s so queued
    // events wait until the window resumes.
    if (ShouldSkipWindow(active_controllers[i]->GetWindow(),
                         should_skip_when_paused)) {
      return;
    }
    if (RuntimeEnabledFeatures::EventTimingMatchingHTMLEnabled()) {
      active_controllers[i]->DispatchEvents(BindRepeating([](Event* event) {
        return event->InterfaceName() ==
               event_interface_names::kMediaQueryListEvent;
      }));
    }
  });

  // 11. For each doc of docs, update animations and send events for doc,
  // passing in relative high resolution time given frameTimestamp and doc's
  // relevant global object as the timestamp.
  if (!RuntimeEnabledFeatures::EventTimingMatchingHTMLEnabled()) {
    run_for_all_active_controllers_with_timing(
        [&](wtf_size_t i) { active_controllers[i]->DispatchEvents(); });
  } else {
    run_for_all_active_controllers_with_timing([&](wtf_size_t i) {
      LocalDOMWindow* window = active_controllers[i]->GetWindow();
      Document* document = window ? window->document() : nullptr;
      if (document) {
        UpdateAnimationsForDocument(document, /*can_throttle=*/false,
                                    monotonic_time_now);
      }
      // `UpdateAnimationsForDocument()` runs a microtask checkpoint that may
      // pause, freeze, or detach the window. Skip dispatching remaining events
      // so they wait until the window resumes.
      if (ShouldSkipWindow(active_controllers[i]->GetWindow(),
                           should_skip_when_paused)) {
        return;
      }
      // While the HTML spec mentions only animation events for this step,
      // we are sending animation events as well as any event types not
      // covered by the HTML steps (e.g., <dialog> 'close' events or text
      // control 'select' and 'change' events).
      active_controllers[i]->DispatchEvents(BindRepeating([](Event* event) {
        return event->type() != event_type_names::kScroll &&
               event->type() != event_type_names::kScrollsnapchange &&
               event->type() != event_type_names::kScrollsnapchanging &&
               event->type() != event_type_names::kScrollend &&
               event->type() != event_type_names::kResize &&
               event->type() != event_type_names::kPagereveal &&
               event->InterfaceName() !=
                   event_interface_names::kMediaQueryListEvent;
      }));
    });
  }

  // Sync the compositor triggers' activations and deactivations, after the
  // finish event listeners and finished promise callbacks ran in the step
  // above.
  run_for_all_controllers_with_timing([&](wtf_size_t i) {
    const auto& [controller, can_throttle] = controllers[i];
    LocalDOMWindow* window = controller->GetWindow();
    if (!can_throttle && window && !window->IsContextFrozenOrPaused() &&
        window->document()->Loader()) {
      window->document()
          ->GetDocumentAnimations()
          .ExecutePendingCompositorTriggerNotifications();
    }
  });

  // 12. For each doc of docs, run the fullscreen steps for doc.
  run_for_all_active_controllers_with_timing(
      [&](wtf_size_t i) { active_controllers[i]->RunTasks(); });

  // Run the fulfilled HTMLVideoELement.requestVideoFrameCallback() callbacks.
  // See https://wicg.github.io/video-rvfc/.
  run_for_all_active_controllers_with_timing([&](wtf_size_t i) {
    active_controllers[i]->ExecuteVideoFrameCallbacks();
  });

  // 14. For each doc of docs, run the animation frame callbacks for doc,
  // passing in the relative high resolution time given frameTimestamp and
  // doc's relevant global object as the timestamp.
  run_for_all_active_controllers_with_timing([&](wtf_size_t i) {
    auto scope = SyncScrollAttemptHeuristic::GetRequestAnimationFrameScope();
    active_controllers[i]->ExecuteFrameCallbacks();
    // `ExecuteFrameCallbacks()` runs script that may pause, freeze, or detach
    // the window. Skip marking a pending rAF and scheduling another frame
    // while paused or frozen; deferred work is rescheduled when resumed.
    if (ShouldSkipWindow(active_controllers[i]->GetWindow(),
                         should_skip_when_paused)) {
      return;
    }
    auto* animator = active_controllers[i]->GetPageAnimator();
    if (animator && active_controllers[i]->HasFrameCallback()) {
      animator->SetNextFrameHasPendingRaf();
    }
    // See LocalFrameView::RunPostLifecycleSteps() for 15 and 16.
    active_controllers[i]->ScheduleAnimationIfNeeded(
        cc::BeginMainFrameReason::kServiceScriptedAnimations);
  });

  // Add task timings.
  for (wtf_size_t i = 0; i < active_controllers.size(); ++i) {
    if (const auto* window = active_controllers[i]->GetWindow()) {
      if (auto* frame = window->document()->GetFrame()) {
        frame->GetFrameScheduler()->AddTaskTime(time_intervals[i]);
      }
    }
  }
}

void PageAnimator::PostAnimate() {
  if (servicing_animations_) {
    return;
  }
  // If we don't have an imminently incoming frame, we need to let the
  // AnimationClock update its own time to properly service out-of-lifecycle
  // events such as setInterval (see https://crbug.com/995806). This isn't a
  // perfect heuristic, but at the very least we know that if there is a pending
  // RAF we will be getting a new frame and thus don't need to unlock the clock.
  // Also unlock the clock when `page_->Paused()` is true (under
  // `PageAnimatorSkipWhenPaused`), since pending rAF callbacks are skipped
  // while paused and will not produce a normal frame unlock.
  if (!next_frame_has_pending_raf_ ||
      (page_->Paused() &&
       RuntimeEnabledFeatures::PageAnimatorSkipWhenPausedEnabled())) {
    Clock().SetAllowedToDynamicallyUpdateTime(true);
    DocumentsVector documents = GetAllDocuments(page_->MainFrame());
    for (const auto& [document, can_throttle] : documents) {
      document->GetAnimationClock().SetAllowedToDynamicallyUpdateTime(true);
    }
  }
  next_frame_has_pending_raf_ = false;
}

void PageAnimator::OnPagePausedChanged() {
  if (!servicing_animations_) {
    MaybeScheduleDeferredAnimations();
  }
}

void PageAnimator::MaybeScheduleDeferredAnimations() {
  if (!has_deferred_service_scripted_animations_ ||
      (page_->Paused() &&
       RuntimeEnabledFeatures::PageAnimatorSkipWhenPausedEnabled())) {
    return;
  }
  has_deferred_service_scripted_animations_ = false;
  for (const auto& [document, can_throttle] :
       GetAllDocuments(page_->MainFrame())) {
    if (can_throttle || document->domWindow()->IsContextFrozenOrPaused()) {
      continue;
    }
    document->View()->ScheduleAnimation(
        cc::BeginMainFrameReason::kServiceScriptedAnimations);
  }
}

void PageAnimator::SetHasCanvasInvalidation() {
  has_canvas_invalidation_ = true;
}

void PageAnimator::ReportFrameAnimations(cc::AnimationHost* animation_host) {
  if (animation_host) {
    animation_host->SetHasCanvasInvalidation(has_canvas_invalidation_);
    animation_host->SetHasInlineStyleMutation(has_inline_style_mutation_);
    animation_host->SetHasSmilAnimation(has_smil_animation_);
    animation_host->SetCurrentFrameHadRaf(current_frame_had_raf_);
    animation_host->SetNextFrameHasPendingRaf(next_frame_has_pending_raf_);
    animation_host->SetHasViewTransition(has_view_transition_);
  }
  has_canvas_invalidation_ = false;
  has_inline_style_mutation_ = false;
  has_smil_animation_ = false;
  current_frame_had_raf_ = false;
  // next_frame_has_pending_raf_ is reset at PostAnimate().
  // has_view_transition_ is reset when the transition ends.
}

void PageAnimator::SetSuppressFrameRequestsWorkaroundFor704763Only(
    bool suppress_frame_requests) {
  // If we are enabling the suppression and it was already enabled then we must
  // have missed disabling it at the end of a previous frame.
  DCHECK(!suppress_frame_requests_workaround_for704763_only_ ||
         !suppress_frame_requests);
  suppress_frame_requests_workaround_for704763_only_ = suppress_frame_requests;
}

void PageAnimator::SetHasInlineStyleMutation() {
  has_inline_style_mutation_ = true;
}

void PageAnimator::SetHasSmilAnimation() {
  has_smil_animation_ = true;
}

void PageAnimator::SetCurrentFrameHadRaf() {
  current_frame_had_raf_ = true;
}

void PageAnimator::SetNextFrameHasPendingRaf() {
  next_frame_has_pending_raf_ = true;
}

void PageAnimator::SetHasViewTransition(bool has_view_transition) {
  has_view_transition_ = has_view_transition;
}

DISABLE_CFI_PERF
void PageAnimator::ScheduleVisualUpdate(LocalFrame* frame,
                                        cc::BeginMainFrameReason reason) {
  if (servicing_animations_ || updating_layout_and_style_for_painting_ ||
      suppress_frame_requests_workaround_for704763_only_) {
    return;
  }
  page_->GetChromeClient().ScheduleAnimation(frame->View(), reason);
}

void PageAnimator::UpdateAllLifecyclePhases(LocalFrame& root_frame,
                                            DocumentUpdateReason reason) {
  LocalFrameView* view = root_frame.View();
  base::AutoReset<bool> servicing(&updating_layout_and_style_for_painting_,
                                  true);
  view->UpdateAllLifecyclePhases(reason);
}

void PageAnimator::UpdateAllLifecyclePhasesExceptPaint(
    LocalFrame& root_frame,
    DocumentUpdateReason reason) {
  LocalFrameView* view = root_frame.View();
  base::AutoReset<bool> servicing(&updating_layout_and_style_for_painting_,
                                  true);
  view->UpdateAllLifecyclePhasesExceptPaint(reason);
}

void PageAnimator::UpdateLifecycleToLayoutClean(LocalFrame& root_frame,
                                                DocumentUpdateReason reason) {
  LocalFrameView* view = root_frame.View();
  base::AutoReset<bool> servicing(&updating_layout_and_style_for_painting_,
                                  true);
  view->UpdateLifecycleToLayoutClean(reason);
}

HeapVector<Member<Animation>> PageAnimator::GetAnimations(
    const TreeScope& tree_scope) {
  HeapVector<Member<Animation>> animations;
  DocumentsVector documents = GetAllDocuments(page_->MainFrame());
  for (auto& [document, can_throttle] : documents) {
    document->GetDocumentAnimations().GetAnimationsTargetingTreeScope(
        animations, tree_scope);
  }
  return animations;
}

}  // namespace blink
