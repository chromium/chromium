// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/view_transition/view_transition.h"

#include <algorithm>
#include <vector>

#include "base/auto_reset.h"
#include "base/metrics/histogram_macros.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "cc/trees/layer_tree_host.h"
#include "cc/trees/paint_holding_reason.h"
#include "components/viz/common/view_transition_element_resource_id.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/devtools/console_message.mojom-shared.h"
#include "third_party/blink/public/platform/web_content_settings_client.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_microtasks_scope.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_sync_iterator_view_transition_type_set.h"
#include "third_party/blink/renderer/core/css/css_rule.h"
#include "third_party/blink/renderer/core/css/style_change_reason.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/dom_node_ids.h"
#include "third_party/blink/renderer/core/dom/pseudo_element.h"
#include "third_party/blink/renderer/core/frame/browser_controls.h"
#include "third_party/blink/renderer/core/frame/frame_console.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/html/html_capability_element_base.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/layout/adjust_for_absolute_zoom.h"
#include "third_party/blink/renderer/core/layout/layout_box.h"
#include "third_party/blink/renderer/core/layout/layout_box_model_object.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/layout/layout_view_transition_root.h"
#include "third_party/blink/renderer/core/page/chrome_client.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/paint/paint_layer.h"
#include "third_party/blink/renderer/core/resize_observer/resize_observer_utilities.h"
#include "third_party/blink/renderer/core/route_matching/navigation_state.h"
#include "third_party/blink/renderer/core/view_transition/dom_view_transition.h"
#include "third_party/blink/renderer/core/view_transition/view_transition_pseudo_element_base.h"
#include "third_party/blink/renderer/platform/graphics/compositing/paint_artifact_compositor.h"
#include "third_party/blink/renderer/platform/graphics/compositor_element_id.h"
#include "third_party/blink/renderer/platform/graphics/paint/clip_paint_property_node.h"
#include "third_party/blink/renderer/platform/heap/cross_thread_handle.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/blink/renderer/platform/wtf/hash_map.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/wtf_size_t.h"
#include "third_party/perfetto/include/perfetto/tracing/track.h"
#include "v8-microtask-queue.h"

namespace blink {

// static
int ViewTransition::next_id_ = 0;

ViewTransition::ScopedPauseRendering::ScopedPauseRendering(
    const Document& document,
    bool has_document_scope) {
  if (!document.GetFrame() || !document.GetFrame()->IsLocalRoot()) {
    return;
  }

  if (!has_document_scope) {
    return;
  }

  auto& client = document.GetPage()->GetChromeClient();
  cc_paused_ = client.PauseRendering(*document.GetFrame());
  DCHECK(cc_paused_);
}

ViewTransition::ScopedPauseRendering::~ScopedPauseRendering() = default;

void ViewTransition::ScopedPauseRendering::SetDelayUntilVisibilityChange() {
  if (cc_paused_) {
    cc_paused_->SetDelayUntilVisibilityChange();
  }
}

bool ViewTransition::ScopedPauseRendering::ShouldThrottleRendering() const {
  return !cc_paused_;
}

void ViewTransition::UpdateSnapshotContainingBlockStyle() {
  LayoutViewTransitionRoot* transition_root =
      document_->GetLayoutView()->GetViewTransitionRoot();
  CHECK(transition_root);
  transition_root->UpdateSnapshotStyle(*style_tracker_);
}

// static
const char* ViewTransition::StateToString(State state) {
  switch (state) {
    case State::kInitial:
      return "Initial";
    case State::kCaptureTagDiscovery:
      return "CaptureTagDiscovery";
    case State::kCaptureRequestPending:
      return "CaptureRequestPending";
    case State::kCapturing:
      return "Capturing";
    case State::kCaptureCommitted:
      return "CaptureCommitted";
    case State::kCaptured:
      return "Captured";
    case State::kWaitForRenderBlock:
      return "WaitForRenderBlock";
    case State::kDOMCallbackRunning:
      return "DOMCallbackRunning";
    case State::kDOMCallbackFinished:
      return "DOMCallbackFinished";
    case State::kWaitingForCaptureRects:
      return "WaitingForCaptureRects";
    case State::kAnimateTagDiscovery:
      return "AnimateTagDiscovery";
    case State::kPreview:
      return "Preview";
    case State::kAnimateRequestPending:
      return "AnimateRequestPending";
    case State::kAnimating:
      return "Animating";
    case State::kPendingDone:
      return "PendingDone";
    case State::kFinished:
      return "Finished";
    case State::kAborted:
      return "Aborted";
    case State::kTimedOut:
      return "TimedOut";
    case State::kTransitionStateCallbackDispatched:
      return "TransitionStateCallbackDispatched";
  };
  NOTREACHED();
}

// static
ViewTransition* ViewTransition::CreateFromScript(
    Element* element,
    V8ViewTransitionCallback* callback,
    const std::optional<Vector<String>>& types,
    const HeapVector<Member<ShadowRoot>>* shadow_roots,
    Delegate* delegate,
    ViewTransition* previously_active) {
  CHECK(element->GetExecutionContext());
  return MakeGarbageCollected<ViewTransition>(PassKey(), element, callback,
                                              types, shadow_roots, delegate,
                                              previously_active);
}

ViewTransition* ViewTransition::CreateSkipped(
    Element* element,
    V8ViewTransitionCallback* callback,
    PromiseResponse response,
    ViewTransitionSkipReason reason,
    const std::optional<Vector<String>>& types) {
  auto* transition =
      MakeGarbageCollected<ViewTransition>(PassKey(), element, callback, types);
  transition->SkipTransition(response, reason);
  return transition;
}

ViewTransition::ViewTransition(
    PassKey,
    Element* element,
    V8ViewTransitionCallback* update_dom_callback,
    const std::optional<Vector<String>>& types,
    const HeapVector<Member<ShadowRoot>>* shadow_roots,
    Delegate* delegate,
    ViewTransition* previously_active)
    : ExecutionContextLifecycleObserver(element->GetExecutionContext()),
      creation_type_(CreationType::kScript),
      document_(element->GetDocument()),
      scope_(element->IsDocumentElement() ? nullptr : element),
      has_document_scope_(element->IsDocumentElement()),
      delegate_(delegate),
      style_tracker_(
          MakeGarbageCollected<ViewTransitionStyleTracker>(*element,
                                                           transition_token_,
                                                           shadow_roots)),
      script_delegate_(MakeGarbageCollected<DOMViewTransition>(
          element->GetExecutionContext(),
          *this,
          update_dom_callback)) {
  InitTypes(types.value_or(Vector<String>()));
  if (previously_active && previously_active->PendingDomCallback()) {
    previously_active->blocking_ = this;
    blocked_on_ = previously_active;
  } else {
    ProcessCurrentState();
  }
}

ViewTransition::ViewTransition(PassKey,
                               Element* element,
                               V8ViewTransitionCallback* update_dom_callback,
                               const std::optional<Vector<String>>& types)
    : ExecutionContextLifecycleObserver(element->GetExecutionContext()),
      creation_type_(CreationType::kScript),
      document_(&element->GetDocument()),
      scope_(element),
      has_document_scope_(element->IsDocumentElement()),
      script_delegate_(MakeGarbageCollected<DOMViewTransition>(
          element->GetExecutionContext(),
          *this,
          update_dom_callback)) {
  InitTypes(types.value_or(Vector<String>()));
}

// static
ViewTransition* ViewTransition::CreateForSnapshotForNavigation(
    Document* document,
    const ViewTransitionToken& transition_token,
    ViewTransitionStateCallback callback,
    const Vector<String>& types,
    Delegate* delegate) {
  return MakeGarbageCollected<ViewTransition>(
      PassKey(), document, transition_token, std::move(callback), types,
      delegate);
}

// static
ViewTransition* ViewTransition::CreatePreview(Document* document,
                                              const Vector<String>& types,
                                              Delegate* delegate) {
  return MakeGarbageCollected<ViewTransition>(PassKey(), document, types,
                                              delegate);
}

ViewTransition::ViewTransition(PassKey,
                               Document* document,
                               const ViewTransitionToken& transition_token,
                               ViewTransitionStateCallback callback,
                               const Vector<String>& types,
                               Delegate* delegate)
    : ExecutionContextLifecycleObserver(document->GetExecutionContext()),
      creation_type_(CreationType::kForSnapshot),
      document_(document),
      has_document_scope_(true),
      delegate_(delegate),
      transition_token_(transition_token),
      style_tracker_(MakeGarbageCollected<ViewTransitionStyleTracker>(
          *document_,
          transition_token_,
          /*generates_pseudo_element_tree=*/
          !RuntimeEnabledFeatures::
              ViewTransitionSkipPseudoTreeForNavigationCaptureEnabled())),
      transition_state_callback_(std::move(callback)),
      script_delegate_(MakeGarbageCollected<DOMViewTransition>(
          document_->GetExecutionContext(),
          *this)) {
  TRACE_EVENT0("blink", "ViewTransition::ViewTransition - CreatedForSnapshot");
  DCHECK(transition_state_callback_);
  InitTypes(types);
  ProcessCurrentState();
}

// static
ViewTransition* ViewTransition::CreateFromSnapshotForNavigation(
    Document* document,
    ViewTransitionState transition_state,
    Delegate* delegate) {
  return MakeGarbageCollected<ViewTransition>(
      PassKey(), document, std::move(transition_state), delegate);
}

ViewTransition::ViewTransition(PassKey,
                               Document* document,
                               ViewTransitionState transition_state,
                               Delegate* delegate)
    : ExecutionContextLifecycleObserver(document->GetExecutionContext()),
      creation_type_(CreationType::kFromSnapshot),
      document_(document),
      has_document_scope_(true),
      delegate_(delegate),
      transition_token_(transition_state.transition_token),
      style_tracker_(MakeGarbageCollected<ViewTransitionStyleTracker>(
          *document_,
          std::move(transition_state))),
      script_delegate_(MakeGarbageCollected<DOMViewTransition>(
          document_->GetExecutionContext(),
          *this)) {
  InitTypes(Vector<String>());
  TRACE_EVENT0("blink",
               "ViewTransition::ViewTransition - CreatingFromSnapshot");
  bool process_next_state = AdvanceTo(State::kWaitForRenderBlock);
  DCHECK(process_next_state);
  ProcessCurrentState();
}

ViewTransition::ViewTransition(PassKey,
                               Document* document,
                               const Vector<String>& types,
                               Delegate* delegate)
    : ExecutionContextLifecycleObserver(document->GetExecutionContext()),
      creation_type_(CreationType::kPreview),
      document_(document),
      has_document_scope_(true),
      delegate_(delegate),
      style_tracker_(MakeGarbageCollected<ViewTransitionStyleTracker>(
          *document_,
          transition_token_,
          /*generates_pseudo_element_tree=*/true)),
      script_delegate_(MakeGarbageCollected<DOMViewTransition>(
          document_->GetExecutionContext(),
          *this)) {
  InitTypes(types);
  ProcessCurrentState();
}

void ViewTransition::SkipTransition(PromiseResponse response,
                                    ViewTransitionSkipReason reason) {
  DCHECK_NE(response, PromiseResponse::kResolve);
  pending_skip_view_transitions_ = false;
  pending_skip_reason_ = ViewTransitionSkipReason::kExpected;
  if (IsTerminalState(state_)) {
    return;
  }

  TRACE_EVENT1("blink", "ViewTransition::SkipTransition", "reason",
               SkipReasonToString(reason));

  UMA_HISTOGRAM_ENUMERATION("Blink.ViewTransitions.SkipReason", reason);

  // If we already started processing the transition (i.e. we're beyond capture
  // tag discovery), then send a release directive. We don't do this, if we're
  // capturing this for a snapshot. The only way that transition is skipped is
  // if we finished capturing.
  if (static_cast<int>(state_) >
          static_cast<int>(State::kCaptureTagDiscovery) &&
      creation_type_ != CreationType::kForSnapshot) {
    delegate_->AddPendingRequest(ViewTransitionRequest::CreateRelease(
        transition_token_, MaybeCrossFrameSink(),
        base::FeatureList::IsEnabled(
            features::kDelayLayerTreeViewDeletionOnLocalSwap)));
  }

  // We always need to call the transition state callback (mojo seems to require
  // this contract), so do so if we have one and we haven't called it yet.
  if (transition_state_callback_) {
    CHECK_EQ(creation_type_, CreationType::kForSnapshot);
    ViewTransitionState view_transition_state;
    view_transition_state.transition_token = transition_token_;
    std::move(transition_state_callback_).Run(std::move(view_transition_state));
  }

  // Resume rendering, and finalize the rest of the state.
  if (creation_type_ == CreationType::kForSnapshot && document_->hidden()) {
    if (rendering_paused_scope_) {
      rendering_paused_scope_->SetDelayUntilVisibilityChange();
    }
  }
  ResumeRendering();
  if (style_tracker_) {
    style_tracker_->Abort();
  }

  if (delegate_) {
    delegate_->OnTransitionFinished(this);
  }

  // TODO(nrosenthal): skip preview state when skipping transition?

  // Cleanup logic which is tied to ViewTransition objects created using the
  // script API. script_delegate_ is cleared when the Document is being torn
  // down and script specific callbacks don't need to be dispatched in that
  // case.
  if (script_delegate_) {
    script_delegate_->DidSkipTransition(response, reason);
  }

  // This should be the last call in this function to avoid erroneously checking
  // the `state_` against the wrong state.
  AdvanceTo(State::kAborted);
}

void ViewTransition::SkipTransitionSoon(PromiseResponse response,
                                        ViewTransitionSkipReason reason) {
  pending_skip_view_transitions_ = true;
  pending_skip_response_ = response;
  pending_skip_reason_ = reason;
}

void ViewTransition::DidMoveTreeToNewDocument() {
  if (!style_tracker_) {
    return;
  }
  const bool cleared_any = style_tracker_->ClearElementsMovedToNewDocument();
  // If the old snapshot is frozen, the capture frame was already committed to
  // the compositor, so we don't need to skip.
  if (cleared_any && !style_tracker_->IsOldSnapshotFrozen()) {
    SkipTransitionSoon(PromiseResponse::kRejectInvalidState,
                       ViewTransitionSkipReason::kPostPrePaintFailed);
  }
}

bool ViewTransition::AdvanceTo(State state) {
  CHECK(!blocked_on_ || state == State::kAborted)
      << "Blocked on DOM callback for skipped transition. Attempted to advance "
      << "from " << StateToString(state_) << " to " << StateToString(state);
  DCHECK(CanAdvanceTo(state)) << "Current state " << StateToString(state_)
                              << " new state " << StateToString(state);

  State old_state = state_;
  if (state == State::kCapturing || state_ == State::kCapturing) {
    DCHECK(style_tracker_);
    style_tracker_->InvalidateBackdropFilterCompositingProperties();
  }

  bool was_initial = state_ == State::kInitial;
  state_ = state;

  SaveRememberedSizeIfNeeded(old_state, state_);
  if (!was_initial && IsTerminalState(state_)) {
    if (auto* originating_element = document_->documentElement()) {
      originating_element->ActiveViewTransitionStateChanged();
      if (types_ && !types_->IsEmpty()) {
        originating_element->ActiveViewTransitionTypeStateChanged();
      }
    }
  }

  // If we need to run in a lifecycle, but we're not in one, then make sure to
  // schedule an animation in case we wouldn't get one naturally.
  if (StateRunsInViewTransitionStepsDuringMainFrame(state_) !=
      in_main_lifecycle_update_) {
    if (!in_main_lifecycle_update_) {
      DCHECK(!IsTerminalState(state_));
      document_->View()->ScheduleAnimation();
    } else {
      DCHECK(IsTerminalState(state_) || WaitsForNotification(state_));
    }
    return false;
  }
  // In all other cases, we should be able to process the state immediately. We
  // don't do it in this function so that it's clear what's happening outside of
  // this call.
  return true;
}

bool ViewTransition::CanAdvanceTo(State state) const {
  // This documents valid state transitions. Note that this does not make a
  // judgement call about whether the state runs synchronously or not,
  // so we allow some transitions that would not be possible in a synchronous
  // run, like kCaptured -> kAborted. This isn't possible in a synchronous call,
  // because kCaptured will always go to kDOMCallbackRunning.

  switch (state_) {
    case State::kInitial:
      return state == State::kCaptureTagDiscovery ||
             state == State::kWaitForRenderBlock || state == State::kAborted;
    case State::kCaptureTagDiscovery:
      return state == State::kCaptureRequestPending || state == State::kAborted;
    case State::kCaptureRequestPending:
      return state == State::kCapturing || state == State::kAborted;
    case State::kCapturing:
      return state == State::kCaptured || state == State::kCaptureCommitted ||
             state == State::kAborted;
    case State::kCaptureCommitted:
      return state == State::kDOMCallbackRunning || state == State::kAborted;
    case State::kCaptured:
      return state == State::kDOMCallbackRunning ||
             state == State::kDOMCallbackFinished || state == State::kPreview ||
             state == State::kAborted ||
             state == State::kTransitionStateCallbackDispatched;
    case State::kTransitionStateCallbackDispatched:
      // This transition must finish on a ViewTransition bound to the new
      // Document.
      return state == State::kAborted;
    case State::kWaitForRenderBlock:
      return state == State::kAnimateTagDiscovery || state == State::kAborted;
    case State::kDOMCallbackRunning:
      return state == State::kDOMCallbackFinished || state == State::kAborted;
    case State::kDOMCallbackFinished:
      return state == State::kAnimateTagDiscovery ||
             state == State::kWaitingForCaptureRects ||
             state == State::kAborted;
    case State::kWaitingForCaptureRects:
      return state == State::kAnimateTagDiscovery || state == State::kAborted;
    case State::kPreview:
      return state == State::kAnimateTagDiscovery || state == State::kAborted;
    case State::kAnimateTagDiscovery:
      return state == State::kAnimateRequestPending || state == State::kAborted;
    case State::kAnimateRequestPending:
      return state == State::kAnimating || state == State::kAborted;
    case State::kAnimating:
      return state == State::kPendingDone || state == State::kAborted;
    case State::kPendingDone:
      return state == State::kFinished || state == State::kAborted;
    case State::kAborted:
      // We allow aborted to move to timed out state, so that time out can call
      // skipTransition and then change the state to timed out.
      return state == State::kTimedOut;
    case State::kFinished:
    case State::kTimedOut:
      return false;
  }
  NOTREACHED();
}

// static
bool ViewTransition::StateRunsInViewTransitionStepsDuringMainFrame(
    State state) {
  switch (state) {
    case State::kInitial:
      return false;
    case State::kCaptureTagDiscovery:
    case State::kCaptureRequestPending:
      return true;
    case State::kCapturing:
    case State::kCaptureCommitted:
    case State::kCaptured:
    case State::kWaitForRenderBlock:
    case State::kDOMCallbackRunning:
    case State::kDOMCallbackFinished:
    case State::kWaitingForCaptureRects:
    case State::kPreview:
    case State::kAnimateTagDiscovery:
    case State::kAnimateRequestPending:
    case State::kPendingDone:
    case State::kFinished:
    case State::kAborted:
    case State::kTimedOut:
    case State::kTransitionStateCallbackDispatched:
      return false;
    case State::kAnimating:
      return true;
  }
  NOTREACHED();
}

// static
bool ViewTransition::WaitsForNotification(State state) {
  return state == State::kCapturing || state == State::kDOMCallbackRunning ||
         state == State::kCaptureCommitted ||
         state == State::kWaitForRenderBlock ||
         state == State::kWaitingForCaptureRects ||
         state == State::kTransitionStateCallbackDispatched ||
         state == State::kPendingDone;
}

// static
bool ViewTransition::IsTerminalState(State state) {
  return state == State::kFinished || state == State::kAborted ||
         state == State::kTimedOut;
}

void ViewTransition::ProcessCurrentState() {
  CHECK(!blocked_on_ || state_ == State::kAborted)
      << "ProcessingCurrentState blocked on DOM callback for skipped "
      << "transition while state is " << StateToString(state_);
  bool process_next_state = true;
  while (process_next_state) {
    DCHECK_EQ(in_main_lifecycle_update_,
              StateRunsInViewTransitionStepsDuringMainFrame(state_));
    TRACE_EVENT1("blink", "ViewTransition::ProcessCurrentState", "state",
                 StateToString(state_));
    process_next_state = false;
    switch (state_) {
      // Initial state: nothing to do, just advance the state
      case State::kInitial:
        initial_state_processing_time_ = base::TimeTicks::Now();

        // We require a new effect node to be generated for the LayoutView when
        // a transition is not in terminal state. Dirty paint to ensure
        // generation of this effect node.
        if (auto* layout_view = document_->GetLayoutView()) {
          layout_view->SetNeedsPaintPropertyUpdate();
        }

        // If this is a document view transition, we want to request the next
        // BeginMainFrame to trigger as soon as possible.
        if (IsForNavigationSnapshot() && document_->GetPage() &&
            document_->GetFrame() &&
            RuntimeEnabledFeatures::SendEarlyLastBeginMainFrameEnabled()) {
          document_->GetPage()
              ->GetChromeClient()
              .RequestFrameWithoutVSyncFromRoot(*document_->GetFrame());
        }

        process_next_state = AdvanceTo(State::kCaptureTagDiscovery);
        DCHECK(!process_next_state);
        break;

      // Update the lifecycle if needed and discover the elements (deferred to
      // AddTransitionElementsFromCSS).
      case State::kCaptureTagDiscovery:
        DCHECK(in_main_lifecycle_update_);
        DCHECK_GE(document_->Lifecycle().GetState(),
                  DocumentLifecycle::kCompositingInputsClean);

        if (creation_type_ == CreationType::kScript) {
          capture_tag_discovery_start_time_ = base::TimeTicks::Now();
        }
        if (creation_type_ == CreationType::kForSnapshot) {
          UMA_HISTOGRAM_CUSTOM_MICROSECONDS_TIMES(
              "Blink.ViewTransitions.InitialFrameDelay",
              base::TimeTicks::Now() - initial_state_processing_time_,
              base::Microseconds(1), base::Milliseconds(20), 100);
        }

        if (UnsupportedCapture()) {
          SkipTransition(PromiseResponse::kRejectInvalidState,
                         ViewTransitionSkipReason::kUnsupportedCapture);
          break;
        }

        style_tracker_->AddTransitionElementsFromCSS();
        process_next_state = AdvanceTo(State::kCaptureRequestPending);
        DCHECK(process_next_state);
        break;

      // Capture request pending -- create the request
      case State::kCaptureRequestPending: {
        if (creation_type_ == CreationType::kScript) {
          capture_request_start_time_ = base::TimeTicks::Now();
          UMA_HISTOGRAM_CUSTOM_MICROSECONDS_TIMES(
              "Blink.ViewTransitions.CaptureTagDiscoveryDuration",
              capture_request_start_time_ - capture_tag_discovery_start_time_,
              base::Microseconds(1), base::Seconds(1), 100);
        }
        // If we're capturing during a navigation, browser controls will be
        // forced to show via animation. Ensure they're fully showing when
        // performing the capture.
        //
        // Skip this if there are no browser controls (e.g. on desktop):
        // snapping zero-height controls has no effect on layout, but changing
        // the shown ratio changes the frame's browser controls metadata, which
        // forces the capture frame into a new LocalSurfaceId. Viz can then
        // only draw the capture frame (and fulfill its copy requests) after
        // the browser has embedded the new surface, which puts the browser
        // main thread on the critical path of the navigation.
        const BrowserControls& browser_controls =
            document_->GetPage()->GetBrowserControls();
        bool snap_browser_controls =
            document_->GetFrame()->IsOutermostMainFrame() &&
            browser_controls.PermittedState() !=
                cc::BrowserControlsState::kHidden &&
            (browser_controls.TotalHeight() > 0 ||
             !RuntimeEnabledFeatures::
                 ViewTransitionSkipZeroHeightControlsSnapEnabled()) &&
            creation_type_ == CreationType::kForSnapshot;
        if (!style_tracker_->Capture(snap_browser_controls)) {
          SkipTransition(PromiseResponse::kRejectInvalidState,
                         ViewTransitionSkipReason::kCaptureFailed);
          break;
        }

        delegate_->AddPendingRequest(ViewTransitionRequest::CreateCapture(
            transition_token_, MaybeCrossFrameSink(),
            style_tracker_->TakeCaptureResourceIds(),
            ConvertToBaseOnceCallback(
                CrossThreadBindOnce(&ViewTransition::NotifyCaptureFinished,
                                    MakeUnwrappingCrossThreadWeakHandle(this))),
            base::FeatureList::IsEnabled(
                features::kDelayLayerTreeViewDeletionOnLocalSwap)));

        if (document_->GetFrame()->IsLocalRoot()) {
          // We need to ensure commits aren't deferred since we rely on commits
          // to send directives to the compositor and initiate pause of
          // rendering after one frame.
          document_->GetPage()->GetChromeClient().StopDeferringCommits(
              *document_->GetFrame());
        }
        // Only the commit of the widget that renders this frame carries the
        // capture request.
        if (auto* widget = document_->GetFrame()->GetWidgetForLocalRoot()) {
          widget->RegisterForCommitObservation(this);
        }

        process_next_state = AdvanceTo(State::kCapturing);
        DCHECK(!process_next_state);
        break;
      }
      case State::kCapturing:
        DCHECK(WaitsForNotification(state_));
        break;

      case State::kCaptureCommitted:
      case State::kCaptured: {
        bool can_run_callbacks_after_commit =
            delegate_ && delegate_->IsEarlyCallbackEnabled();
        bool should_run_for_commit = state_ == State::kCaptureCommitted &&
                                     can_run_callbacks_after_commit &&
                                     creation_type_ == CreationType::kScript;
        bool should_run_for_captured =
            state_ == State::kCaptured &&
            (!can_run_callbacks_after_commit ||
             creation_type_ != CreationType::kScript);

        if (!should_run_for_commit && !should_run_for_captured) {
          DCHECK(WaitsForNotification(state_));
          break;
        }

        if (style_tracker_->IsOldSnapshotFrozen()) {
          style_tracker_->CaptureResolved();
        }

        switch (creation_type_) {
          case CreationType::kScript: {
            CHECK(script_delegate_);
            dom_callback_start_time_ = base::TimeTicks::Now();
            UMA_HISTOGRAM_CUSTOM_MICROSECONDS_TIMES(
                "Blink.ViewTransitions.CaptureRequestToDOMCallbackRunningDelay",
                dom_callback_start_time_ - capture_request_start_time_,
                base::Microseconds(1), base::Seconds(1), 100);
            script_delegate_->InvokeDOMChangeCallback();

            // Since invoking the callback could yield (at least when devtools
            // breakpoint is hit, but maybe in other situations), we could have
            // timed out already. Make sure we don't advance the state out of a
            // terminal state.
            if (IsTerminalState(state_)) {
              break;
            }

            process_next_state = AdvanceTo(State::kDOMCallbackRunning);
            DCHECK(process_next_state);
            break;
          }
          case CreationType::kForSnapshot: {
            DCHECK(transition_state_callback_);
            CHECK(capture_rects_received_)
                << "Capture rects must arrive before snapshot serialization!";

            ViewTransitionState view_transition_state =
                style_tracker_->GetViewTransitionState();
            CHECK_EQ(view_transition_state.transition_token, transition_token_);

            process_next_state =
                AdvanceTo(State::kTransitionStateCallbackDispatched);
            DCHECK(process_next_state);

            std::move(transition_state_callback_)
                .Run(std::move(view_transition_state));
            break;
          }
          case CreationType::kPreview: {
            process_next_state = AdvanceTo(State::kPreview);
            DCHECK(process_next_state);
            break;
          }
          default:
            NOTREACHED();
        }
        break;
      }

      case State::kWaitForRenderBlock:
        DCHECK(WaitsForNotification(state_));
        break;

      case State::kPreview:
        CHECK(RuntimeEnabledFeatures::TwoPhaseViewTransitionEnabled());
        if (auto* state = NavigationState::Get(document_)) {
          state->OnPreviewStart();
        }
        ResumeRendering();
        process_next_state = AdvanceTo(State::kAnimateTagDiscovery);
        DCHECK(process_next_state);
        break;

      case State::kDOMCallbackRunning:
        DCHECK(WaitsForNotification(state_));
        break;

      case State::kDOMCallbackFinished:
        if (creation_type_ == CreationType::kScript) {
          dom_callback_finished_time_ = base::TimeTicks::Now();
          UMA_HISTOGRAM_CUSTOM_MICROSECONDS_TIMES(
              "Blink.ViewTransitions.DOMCallbackRunDuration",
              dom_callback_finished_time_ - dom_callback_start_time_,
              base::Microseconds(1), base::Seconds(4), 100);
        }
        process_next_state = AdvanceTo(State::kWaitingForCaptureRects);
        DCHECK(process_next_state);
        break;

      case State::kWaitingForCaptureRects:
        if (!capture_rects_received_) {
          break;
        }

        if (script_delegate_) {
          script_delegate_->ResolveUpdateCallbackDone();
        }

        // For testing check: if the flag is enabled, re-create the style
        // tracker with the serialized state that the current style tracker
        // produces. This allows us to use SPA tests for MPA serialization.
        if (RuntimeEnabledFeatures::
                SerializeViewTransitionStateInSPAEnabled()) {
          style_tracker_ = MakeGarbageCollected<ViewTransitionStyleTracker>(
              *document_, style_tracker_->GetViewTransitionState());
        }

        // Animation and subsequent steps require us to have a view. If after
        // running the callbacks, we don't have a view, skip the transition.
        if (!document_->View()) {
          SkipTransition(PromiseResponse::kRejectAbort,
                         ViewTransitionSkipReason::kNoView);
          break;
        }

        process_next_state = AdvanceTo(State::kAnimateTagDiscovery);
        DCHECK(process_next_state);
        break;

      case State::kAnimateTagDiscovery:
        DCHECK(!in_main_lifecycle_update_);
        document_->View()->UpdateAllLifecyclePhasesExceptPaint(
            DocumentUpdateReason::kViewTransition);
        DCHECK_GE(document_->Lifecycle().GetState(),
                  DocumentLifecycle::kPrePaintClean);

        // Lifecycle update can cause the transition to abort (e.g. if the
        // snapshot root changed size during layout).
        if (IsTerminalState(state_) || UnsupportedCapture()) {
          SkipTransition(PromiseResponse::kRejectInvalidState,
                         ViewTransitionSkipReason::kUnsupportedCapture);
          break;
        }

        // Note: this happens after updating the lifecycle since the snapshot
        // root can depend on layout when using a mobile viewport (i.e.
        // horizontally overflowing element expanding the size of the frame
        // view). See also: https://crbug.com/1454207.
        if (style_tracker_->SnapshotRootDidChangeSize()) {
          SkipTransition(PromiseResponse::kRejectInvalidState,
                         ViewTransitionSkipReason::kSnapshotRootChangedSize);
          break;
        }

        style_tracker_->AddTransitionElementsFromCSS();
        process_next_state = AdvanceTo(State::kAnimateRequestPending);
        DCHECK(process_next_state);
        break;

      case State::kAnimateRequestPending:
        if (UnsupportedCapture() || !style_tracker_->Start()) {
          SkipTransition(PromiseResponse::kRejectInvalidState,
                         ViewTransitionSkipReason::kStartFailed);
          break;
        }

        if (creation_type_ == CreationType::kScript) {
          animate_request_time_ = base::TimeTicks::Now();
          UMA_HISTOGRAM_CUSTOM_MICROSECONDS_TIMES(
              "Blink.ViewTransitions."
              "DOMCallbackFinishedToAnimationRequestedDuration",
              animate_request_time_ - dom_callback_finished_time_,
              base::Microseconds(1), base::Seconds(1), 100);
        }

        document_->View()->UpdateAllLifecyclePhasesExceptPaint(
            DocumentUpdateReason::kViewTransition);
        // Lifecycle update can cause the transition to abort (e.g. if the
        // snapshot root changed size during layout).
        if (IsTerminalState(state_)) {
          break;
        }
        if (style_tracker_->RunPostPrePaintSteps() ==
            ViewTransitionStyleTracker::PostPrePaintResult::kFailed) {
          SkipTransition(PromiseResponse::kRejectInvalidState,
                         ViewTransitionSkipReason::kPostPrePaintFailed);
          break;
        }

        ResumeRendering();

        delegate_->AddPendingRequest(
            ViewTransitionRequest::CreateAnimateRenderer(
                transition_token_, MaybeCrossFrameSink(),
                base::FeatureList::IsEnabled(
                    features::kDelayLayerTreeViewDeletionOnLocalSwap)));
        process_next_state = AdvanceTo(State::kAnimating);
        DCHECK(!process_next_state);

        DCHECK(!in_main_lifecycle_update_);
        CHECK_NE(creation_type_, CreationType::kForSnapshot);
        CHECK(script_delegate_);
        script_delegate_->DidStartAnimating();
        break;

      case State::kAnimating: {
        if (first_animating_frame_) {
          first_animating_frame_ = false;
          if (creation_type_ == CreationType::kScript) {
            UMA_HISTOGRAM_CUSTOM_MICROSECONDS_TIMES(
                "Blink.ViewTransitions.AnimateRequestToAnimatingDelay",
                base::TimeTicks::Now() - animate_request_time_,
                base::Microseconds(1), base::Seconds(1), 100);
          }
          // We need to schedule an animation frame, in case this is the only
          // kAnimating frame we will get, so that we can clean up in the next
          // frame.
          document_->View()->ScheduleAnimation();
          break;
        }

        if (style_tracker_->HasActiveAnimations() ||
            wait_until_pending_promise_count_ > 0) {
          break;
        }

        // Post a task to run the next state (cleanup) outside of the current
        // lifecycle update.
        document_->GetTaskRunner(TaskType::kMiscPlatformAPI)
            ->PostTask(FROM_HERE, BindOnce(&ViewTransition::ProcessCurrentState,
                                           WrapWeakPersistent(this)));

        // Advance to the pending state. This will stop processing for the
        // current lifecycle update since WaitsForNotification(kPendingDone)
        // is true.
        process_next_state = AdvanceTo(State::kPendingDone);
        DCHECK(!process_next_state);
        break;
      }
      case State::kPendingDone:
        DCHECK(!in_main_lifecycle_update_);
        style_tracker_->StartFinished();

        delegate_->AddPendingRequest(ViewTransitionRequest::CreateRelease(
            transition_token_, MaybeCrossFrameSink(),
            base::FeatureList::IsEnabled(
                features::kDelayLayerTreeViewDeletionOnLocalSwap)));
        delegate_->OnTransitionFinished(this);

        style_tracker_ = nullptr;

        CHECK_NE(creation_type_, CreationType::kForSnapshot);
        CHECK(script_delegate_);
        script_delegate_->DidFinishAnimating();

        process_next_state = AdvanceTo(State::kFinished);
        DCHECK(IsTerminalState(state_));
        break;
      case State::kFinished:
      case State::kAborted:
      case State::kTimedOut:
      case State::kTransitionStateCallbackDispatched:
        break;
    }
  }
}

ViewTransitionTypeSet* ViewTransition::Types() {
  CHECK(types_);
  return types_;
}

void ViewTransition::InitTypes(const Vector<String>& types) {
  types_ = MakeGarbageCollected<ViewTransitionTypeSet>(this, types);
  // Although ViewTransitionTypeSet can invalidate its own style, there are
  // checks that it is in a current view transition. Because InitTypes is
  // called during ctor, the supplement does not yet know that this will become
  // a current view transition, so we need to invalidate explicitly.
  if (auto* originating_element = Scope()) {
    originating_element->ActiveViewTransitionStateChanged();
    if (!types_->IsEmpty()) {
      originating_element->ActiveViewTransitionTypeStateChanged();
    }
  }
}

void ViewTransition::Trace(Visitor* visitor) const {
  visitor->Trace(document_);
  visitor->Trace(scope_);
  visitor->Trace(style_tracker_);
  visitor->Trace(script_delegate_);
  visitor->Trace(types_);
  visitor->Trace(blocked_on_);
  visitor->Trace(blocking_);
  visitor->Trace(delegate_);

  ExecutionContextLifecycleObserver::Trace(visitor);
}

bool ViewTransition::MatchForOnlyChild(
    PseudoId pseudo_id,
    const AtomicString& view_transition_name) const {
  if (!style_tracker_) {
    return false;
  }
  return style_tracker_->MatchForOnlyChild(pseudo_id, view_transition_name);
}

bool ViewTransition::MatchForActiveViewTransition() {
  return !IsTerminalState(state_);
}

bool ViewTransition::MatchForActiveViewTransitionType(
    const Vector<AtomicString>& pseudo_types) {
  if (IsTerminalState(state_)) {
    return false;
  }

  CHECK(!pseudo_types.empty());

  // If types are not specified, then there is no match.
  if (!types_ || types_->IsEmpty()) {
    return false;
  }

  // At least one pseudo type has to match at least one of the transition types.
  return std::ranges::any_of(pseudo_types, [&](const String& pseudo_type) {
    return ViewTransitionTypeSet::IsValidType(pseudo_type) &&
           types_->Contains(pseudo_type);
  });
}

void ViewTransition::ContextDestroyed() {
  TRACE_EVENT0("blink", "ViewTransition::ContextDestroyed");

  // Don't try to interact with script after the Document starts shutdown.
  script_delegate_.Clear();

  // TODO(khushalsagar): This needs to be called for pages entering BFCache.
  SkipTransition(PromiseResponse::kRejectAbort,
                 ViewTransitionSkipReason::kContextDestroyed);
}

void ViewTransition::NotifyCaptureFinished(
    const std::unordered_map<viz::ViewTransitionElementResourceId, gfx::RectF>&
        capture_rects) {
  if (state_ == State::kCapturing || state_ == State::kCaptureCommitted ||
      state_ == State::kDOMCallbackRunning ||
      state_ == State::kDOMCallbackFinished ||
      state_ == State::kWaitingForCaptureRects) {
    style_tracker_->SetCaptureRectsFromCompositor(capture_rects);
    capture_rects_received_ = true;
    if (style_tracker_ && style_tracker_->IsOldSnapshotFrozen()) {
      style_tracker_->CaptureResolved();
    }
  } else {
    DCHECK(IsTerminalState(state_)) << StateToString(state_);
  }

  // Inform the delegate that the transition has been captured. Once all
  // flight transitions have been captured, processing the next step will resume
  // in creation order ensure deterministic behavior with DOM callbacks. The
  // onus is on the developer in the case of asynchronous callbacks.
  delegate_->OnTransitionCaptured(this);
}

void ViewTransition::OnCaptureCommitted() {
  CHECK(delegate_ && delegate_->IsEarlyCallbackEnabled());
  if (state_ != State::kCapturing) {
    DCHECK(IsTerminalState(state_)) << StateToString(state_);
    return;
  }
  AdvanceTo(State::kCaptureCommitted);
  ProcessCurrentState();
}

bool ViewTransition::NeedsContainmentForDurationOfCapture() const {
  return NeedsContainmentForDurationOfCapture(state_);
}

bool ViewTransition::NeedsContainmentForDurationOfCapture(State state) const {
  if (!RuntimeEnabledFeatures::ScopedViewTransitionSizeContainmentEnabled()) {
    return false;
  }
  switch (state) {
    case State::kCaptureCommitted:
    case State::kCaptured:
    case State::kDOMCallbackRunning:
      return true;
    default:
      return false;
  }
}

void ViewTransition::SaveRememberedSizeIfNeeded(State old_state,
                                                State new_state) {
  if (!RuntimeEnabledFeatures::ScopedViewTransitionSizeContainmentEnabled() ||
      !scope_ || scope_->IsDocumentElement()) {
    return;
  }

  bool old_needs_containment = NeedsContainmentForDurationOfCapture(old_state);
  bool new_needs_containment = NeedsContainmentForDurationOfCapture(new_state);

  if (old_needs_containment == new_needs_containment) {
    return;
  }

  if (!old_needs_containment && new_needs_containment) {
    if (auto* box = scope_->GetLayoutBox()) {
      const auto* style = scope_->GetComputedStyle();
      if (style) {
        PhysicalRect content_box = box->PhysicalContentBoxRect();
        LayoutUnit inline_size = AdjustForAbsoluteZoom::AdjustLayoutUnit(
            style->IsHorizontalWritingMode() ? content_box.Width()
                                             : content_box.Height(),
            *style);
        LayoutUnit block_size = AdjustForAbsoluteZoom::AdjustLayoutUnit(
            style->IsHorizontalWritingMode() ? content_box.Height()
                                             : content_box.Width(),
            *style);
        scope_->SetLastRememberedInlineSize(inline_size);
        scope_->SetLastRememberedBlockSize(block_size);
      }
    }
  } else if (old_needs_containment && !new_needs_containment) {
    // If the author style itself has `contain-intrinsic-size: auto` in an axis,
    // then the last remembered size in that axis is also maintained by the
    // intrinsic size resize observer, so we must not clear it: the observer
    // only reports size changes, so it would not record it again if the size
    // stays the same. Note that the size we saved is the size the element had
    // when we started the containment, which is also what the observer would
    // have recorded.
    const auto* style = scope_->GetComputedStyle();
    if (style && !style->ContainIntrinsicInlineSize().HasAuto()) {
      scope_->SetLastRememberedInlineSize(std::nullopt);
    }
    if (style && !style->ContainIntrinsicBlockSize().HasAuto()) {
      scope_->SetLastRememberedBlockSize(std::nullopt);
    }
  }

  scope_->SetNeedsStyleRecalc(kLocalStyleChange,
                              StyleChangeReasonForTracing::Create(
                                  style_change_reason::kViewTransition));
}

void ViewTransition::OnCaptureRectsReceived() {
  if (state_ == State::kDOMCallbackFinished ||
      state_ == State::kWaitingForCaptureRects) {
    ProcessCurrentState();
  }
}

void ViewTransition::OnCapturePhaseComplete() {
  CHECK(!delegate_ || !delegate_->IsEarlyCallbackEnabled());
  if (state_ != State::kCapturing) {
    CHECK(IsTerminalState(state_) || state_ == State::kCaptureCommitted ||
          state_ == State::kDOMCallbackRunning ||
          state_ == State::kDOMCallbackFinished)
        << StateToString(state_);
    return;
  }
  bool process_next_state = AdvanceTo(State::kCaptured);
  DCHECK(process_next_state);
  ProcessCurrentState();
}

void ViewTransition::NotifyDOMCallbackFinished(bool success) {
  if (IsTerminalState(state_)) {
    return;
  }

  CHECK_EQ(state_, State::kDOMCallbackRunning);

  bool process_next_state = AdvanceTo(State::kDOMCallbackFinished);
  DCHECK(process_next_state);
  if (!success) {
    SkipTransition(PromiseResponse::kRejectAbort,
                   ViewTransitionSkipReason::kUserSkipped);
  }
  ProcessCurrentState();

  // Succeed or fail, rendering must be resumed after this.
  CHECK(!rendering_paused_scope_ || !capture_rects_received_);
}

bool ViewTransition::NeedsViewTransitionEffectNode(
    const LayoutObject& object) const {
  // The scope always needs an effect node, even if the scope element is not a
  // participant in the transition. The reason for this is so that we can place
  // the effect node for the ::view-transition pseudo-element as a sibling of
  // the scope's effect. For a document transition, the scope's effect node is
  // associated with the LayoutView rather than the document element.
  if (IsA<LayoutView>(object)) {
    return has_document_scope_ && !IsTerminalState(state_);
  }
  CHECK(has_document_scope_ || scope_);
  if (!has_document_scope_ && object == scope_->GetLayoutObject()) {
    return !IsTerminalState(state_);
  }

  // Otherwise check if the layout object has a transition element.
  auto* element = DynamicTo<Element>(object.GetNode());
  return element && IsTransitionElementExcludingRoot(*element);
}

bool ViewTransition::NeedsViewTransitionClipNode(
    const LayoutObject& object) const {
  // The root element's painting is already clipped to the snapshot root using
  // LayoutView::ViewRect.
  if (IsA<LayoutView>(object)) {
    return false;
  }

  auto* element = DynamicTo<Element>(object.GetNode());
  return element && style_tracker_ &&
         style_tracker_->NeedsCaptureClipNode(*element);
}

bool ViewTransition::IsRepresentedViaPseudoElements(
    const LayoutObject& object) const {
  if (IsTerminalState(state_)) {
    return false;
  }

  if (IsA<LayoutView>(object)) {
    return document_->documentElement() &&
           style_tracker_->IsTransitionElement(*document_->documentElement());
  }

  auto* element = DynamicTo<Element>(object.GetNode());
  return element && IsTransitionElementExcludingRoot(*element);
}

bool ViewTransition::IsTransitionElementExcludingRoot(
    const Element& node) const {
  if (IsTerminalState(state_)) {
    return false;
  }

  return !node.IsDocumentElement() && style_tracker_->IsTransitionElement(node);
}

viz::ViewTransitionElementResourceId ViewTransition::GetSnapshotId(
    const LayoutObject& object) const {
  DCHECK(NeedsViewTransitionEffectNode(object));

  auto* element = DynamicTo<Element>(object.GetNode());
  if (!element) {
    // The only non-element participant is the layout view.
    DCHECK(object.IsLayoutView());
    element = document_->documentElement();
  }

  return style_tracker_->GetSnapshotId(*element);
}

const scoped_refptr<cc::ViewTransitionContentLayer>&
ViewTransition::GetScopeSnapshotLayer() const {
  return style_tracker_->GetScopeSnapshotLayer();
}

PaintPropertyChangeType ViewTransition::UpdateCaptureClip(
    const LayoutObject& object,
    const ClipPaintPropertyNodeOrAlias* current_clip,
    const TransformPaintPropertyNodeOrAlias* current_transform) {
  DCHECK(NeedsViewTransitionClipNode(object));
  DCHECK(current_transform);

  auto* element = DynamicTo<Element>(object.GetNode());
  DCHECK(element);
  return style_tracker_->UpdateCaptureClip(*element, current_clip,
                                           current_transform);
}

const ClipPaintPropertyNode* ViewTransition::GetCaptureClip(
    const LayoutObject& object) const {
  DCHECK(NeedsViewTransitionClipNode(object));

  return style_tracker_->GetCaptureClip(*To<Element>(object.GetNode()));
}

bool ViewTransition::RunViewTransitionStepsOutsideMainFrame() {
  DCHECK(document_->Lifecycle().GetState() >=
         DocumentLifecycle::kPrePaintClean);
  DCHECK(!in_main_lifecycle_update_);

  if (blocked_on_) {
    // Waiting on a skipped transition to start running its DOM callback.
    return false;
  }

  if (pending_skip_view_transitions_) {
    bool needs_to_repeat_lifecycle = !IsTerminalState(state_);
    SkipTransition(pending_skip_response_, pending_skip_reason_);
    return needs_to_repeat_lifecycle;
  }
  if (state_ == State::kAnimating && style_tracker_) {
    switch (style_tracker_->RunPostPrePaintSteps()) {
      case ViewTransitionStyleTracker::PostPrePaintResult::kClean:
        return false;
      case ViewTransitionStyleTracker::PostPrePaintResult::
          kNeedsLifecycleRepeat:
        return true;
      case ViewTransitionStyleTracker::PostPrePaintResult::kFailed:
        SkipTransition(PromiseResponse::kRejectInvalidState,
                       ViewTransitionSkipReason::kPostPrePaintFailed);
        return true;
    }
  }
  return false;
}

bool ViewTransition::RunViewTransitionStepsDuringMainFrame() {
  DCHECK_NE(state_, State::kWaitForRenderBlock);

  DCHECK_GE(document_->Lifecycle().GetState(),
            DocumentLifecycle::kPrePaintClean);
  DCHECK(!in_main_lifecycle_update_);

  if (blocked_on_) {
    // Waiting on a skipped transition to start running its DOM callback.
    return false;
  }

  bool needs_to_repeat_lifecycle = false;
  base::AutoReset<bool> scope(&in_main_lifecycle_update_, true);
  if (StateRunsInViewTransitionStepsDuringMainFrame(state_)) {
    State state_before = state_;
    ProcessCurrentState();
    // Any state transition (via AdvanceTo(), Capture(), or SkipTransition())
    // may invalidate style or compositing, so repeat the lifecycle before
    // running RunPostPrePaintSteps() on the next pass.
    needs_to_repeat_lifecycle = state_ != state_before;
  }

  if (pending_skip_view_transitions_) {
    needs_to_repeat_lifecycle |= !IsTerminalState(state_);
    SkipTransition(pending_skip_response_, pending_skip_reason_);
  } else if (!needs_to_repeat_lifecycle && !IsTerminalState(state_) &&
             style_tracker_) {
    switch (style_tracker_->RunPostPrePaintSteps()) {
      case ViewTransitionStyleTracker::PostPrePaintResult::kClean:
        break;
      case ViewTransitionStyleTracker::PostPrePaintResult::
          kNeedsLifecycleRepeat:
        needs_to_repeat_lifecycle = true;
        break;
      case ViewTransitionStyleTracker::PostPrePaintResult::kFailed:
        SkipTransition(PromiseResponse::kRejectInvalidState,
                       ViewTransitionSkipReason::kPostPrePaintFailed);
        needs_to_repeat_lifecycle = true;
        break;
    }
  }
  return needs_to_repeat_lifecycle;
}

bool ViewTransition::NeedsUpToDateTags() const {
  return state_ == State::kCaptureTagDiscovery ||
         state_ == State::kAnimateTagDiscovery;
}

PseudoElement* ViewTransition::CreatePseudoElement(
    Element* parent,
    PseudoId pseudo_id,
    const AtomicString& view_transition_name) {
  DCHECK(style_tracker_);

  return style_tracker_->CreatePseudoElement(parent, pseudo_id,
                                             view_transition_name);
}

CSSStyleSheet* ViewTransition::UAStyleSheet() const {
  // TODO(vmpstr): We can still request getComputedStyle(html,
  // "::view-transition-pseudo") outside of a page transition. What should we
  // return in that case?
  if (!style_tracker_) {
    return nullptr;
  }
  return &style_tracker_->UAStyleSheet();
}

void ViewTransition::WillSnapshotCommitState() {
  // There should only be 1 commit when we're in the capturing phase and
  // rendering is paused immediately after it finishes.
  if (state_ == State::kCapturing) {
    PauseRendering();
    if (delegate_ && delegate_->IsEarlyCallbackEnabled()) {
      document_->GetTaskRunner(TaskType::kDOMManipulation)
          ->PostTask(
              FROM_HERE,
              BindOnce(
                  [](ViewTransition* transition) {
                    if (!transition || !transition->delegate_ ||
                        !transition->delegate_->IsEarlyCallbackEnabled()) {
                      return;
                    }
                    transition->delegate_->OnCaptureCommitted(transition);
                  },
                  WrapWeakPersistent(this)));
    }
  }
}

gfx::Size ViewTransition::GetSnapshotRootSize() const {
  if (!style_tracker_) {
    return gfx::Size();
  }

  return style_tracker_->GetSnapshotRootSize();
}

gfx::Vector2d ViewTransition::GetFrameToSnapshotRootOffset() const {
  if (!style_tracker_) {
    return gfx::Vector2d();
  }

  return style_tracker_->GetFrameToSnapshotRootOffset();
}

bool ViewTransition::HasActiveAnimations() const {
  return (state_ == State::kAnimating) && style_tracker_ &&
         style_tracker_->HasActiveAnimations();
}

bool ViewTransition::HasIncompatibleStyle() const {
  const Element* source = Scope();
  if (!source) {
    return false;
  }

  if (IsA<HTMLCapabilityElementBase>(source)) {
    return true;
  }

  const ComputedStyle* style = source->GetComputedStyle();
  if (!style) {
    return false;
  }

  if (style->Display() == EDisplay::kContents) {
    return true;
  }

  bool is_element_scoped = scope_ && scope_ != document_->documentElement();
  if (is_element_scoped) {
    if (style->Display() == EDisplay::kNone) {
      return true;
    }

    if (const LayoutObject* layout_object = source->GetLayoutObject()) {
      if (!layout_object->ShouldApplyLayoutContainment(*style)) {
        return true;
      }
    }
  }

  return false;
}

void ViewTransition::PauseRendering() {
  DCHECK(!rendering_paused_scope_);

  if (!document_->GetFrame() || !document_->View()) {
    return;
  }

  rendering_paused_scope_.emplace(*document_, has_document_scope_);
  if (auto* widget = document_->GetFrame()->GetWidgetForLocalRoot()) {
    widget->UnregisterFromCommitObservation(this);
  }

  if (has_document_scope_ &&
      rendering_paused_scope_->ShouldThrottleRendering() && document_->View()) {
    document_->View()->SetThrottledForViewTransition(true);
  }
  style_tracker_->PauseRendering();

  TRACE_EVENT_BEGIN(
      "blink", "ViewTransition::PauseRendering",
      perfetto::NamedTrack::FromPointer("blink::ViewTransition", this));
  static const base::TimeDelta timeout_delay =
      RuntimeEnabledFeatures::
              ViewTransitionLongCallbackTimeoutForTestingEnabled()
          ? base::Seconds(15)
          : base::Seconds(4);
  document_->GetTaskRunner(TaskType::kInternalFrameLifecycleControl)
      ->PostDelayedTask(FROM_HERE,
                        BindOnce(&ViewTransition::OnRenderingPausedTimeout,
                                 WrapWeakPersistent(this)),
                        timeout_delay);
}

void ViewTransition::OnRenderingPausedTimeout() {
  if (!rendering_paused_scope_) {
    return;
  }

  ResumeRendering();
  SkipTransition(PromiseResponse::kRejectTimeout,
                 ViewTransitionSkipReason::kTimeout);
  AdvanceTo(State::kTimedOut);
}

bool ViewTransition::UnsupportedCapture() {
  if (IsA<HTMLCapabilityElementBase>(Scope())) {
    return true;
  }

  if (scope_) {
    // Skip if the scope was disconnected, moved documents, or became the
    // document element.
    if (!scope_->isConnected() || &scope_->GetDocument() != document_ ||
        scope_->IsDocumentElement()) {
      return true;
    }

    const LayoutObject* layout_object = scope_->GetLayoutObject();
    if (!layout_object || !layout_object->ShouldApplyLayoutContainment()) {
      LogMessageToConsole(
          "Scoped view-transitions require layout containment.");
      return true;
    }
  }

  return false;
}

void ViewTransition::LogMessageToConsole(const String& message) {
  auto* scope = Scope();
  if (!scope) {
    return;
  }

  LocalFrame* frame = scope->GetDocument().GetFrame();
  if (!frame) {
    return;
  }

  frame->Console().AddMessage(MakeGarbageCollected<ConsoleMessage>(
      ConsoleMessage::Source::kRendering, ConsoleMessage::Level::kWarning,
      message));
}

void ViewTransition::ResumeRendering() {
  if (!rendering_paused_scope_) {
    return;
  }

  TRACE_EVENT_END("blink", perfetto::NamedTrack::FromPointer(
                               "blink::ViewTransition", this));
  if (rendering_paused_scope_->ShouldThrottleRendering() && document_->View()) {
    document_->View()->SetThrottledForViewTransition(false);
  }
  rendering_paused_scope_.reset();
}

void ViewTransition::ActivateFromSnapshot() {
  CHECK(IsForNavigationOnNewDocument());
  TRACE_EVENT0("blink", "ViewTransition::ActivateFromSnapshot");

  if (state_ != State::kWaitForRenderBlock) {
    return;
  }

  LocalDOMWindow* window = document_->domWindow();
  CHECK(window);

  // This ensures the ViewTransition promises are resolved before the next
  // rendering steps (rAF, style/layout etc) as in the cross-document case
  // activating the view-transition is not called from inside a script. See
  // https://github.com/whatwg/html/pull/10284
  V8RunMicrotasksScope microtasks_scope(window);

  // This function implies that rendering has started. If we were waiting
  // for render-blocking resources to be loaded, they must have been fetched (or
  // timed out) before rendering is started.
  DCHECK(document_->RenderingHasBegun());
  bool process_next_state = AdvanceTo(State::kAnimateTagDiscovery);
  DCHECK(process_next_state);
  ProcessCurrentState();
}

bool ViewTransition::MaybeCrossFrameSink() const {
  // Same-document transitions always stay within the Document's widget which
  // also means the same FrameSink.
  if (IsCreatedViaScriptAPI()) {
    return false;
  }

  // We don't support LocalFrame<->RemoteFrame transitions. So if the current
  // Document is a subframe and a LocalFrame, the new Document must also be a
  // LocalFrame. This means this transition must be within the same FrameSink.
  //
  // Note: The limitation above is enforced in
  // content::ViewTransitionCommitDeferringCondition, the browser process
  // doesn't issue a snapshot request for such navigations.
  return document_->GetFrame()->IsLocalRoot();
}

bool ViewTransition::IsGeneratingPseudo(
    const ViewTransitionPseudoElementBase& pseudo_element) const {
  return pseudo_element.IsBoundTo(style_tracker_.Get());
}

bool ViewTransition::GeneratesPseudoElementTree() const {
  return style_tracker_ && style_tracker_->GeneratesPseudoElementTree();
}

Element* ViewTransition::Scope() const {
  return scope_ ? scope_.Get() : document_->documentElement();
}

void ViewTransition::NotifySkippedTransitionDOMCallbackScheduled() {
  pending_dom_callback_ = true;
  if (delegate_) {
    delegate_->OnSkipTransitionWithPendingCallback(this);
  }
}

void ViewTransition::NotifyInvokeDOMChangeCallback() {
  pending_dom_callback_ = false;
  if (delegate_) {
    delegate_->OnSkippedTransitionDOMCallback(this);
  }
  if (blocking_) {
    blocking_->blocked_on_ = nullptr;
    blocking_->ProcessCurrentState();
    blocking_ = nullptr;
  }
}

bool ViewTransition::PendingDomCallback() {
  return pending_dom_callback_;
}

void ViewTransition::WillEnterGetComputedStyleScope() {
  if (style_tracker_) {
    style_tracker_->WillEnterGetComputedStyleScope();
  }
}
void ViewTransition::WillExitGetComputedStyleScope() {
  if (style_tracker_) {
    style_tracker_->WillExitGetComputedStyleScope();
  }
}

void ViewTransition::InvalidateInternalPseudoStyle() {
  if (style_tracker_) {
    style_tracker_->InvalidateInternalPseudoStyle();
  }
}

void ViewTransition::IncrementWaitUntilPromises() {
  ++wait_until_pending_promise_count_;
}

void ViewTransition::DecrementWaitUntilPromises() {
  CHECK_GT(wait_until_pending_promise_count_, 0);
  // If we reach 0, then schedule an animation so that we process the animation.
  if (--wait_until_pending_promise_count_ == 0) {
    // Since this call happens via some promise resolution, it could be the case
    // that we're in a tear-down or some other state where we don't have a View
    // anymore.
    if (document_ && document_->View()) {
      document_->View()->ScheduleAnimation();
    }
  }
}

}  // namespace blink
