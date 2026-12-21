// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/navigation_api/navigate_event.h"

#include "base/functional/bind.h"
#include "cc/trees/scroll_source_type.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "third_party/blink/public/mojom/devtools/console_message.mojom-shared.h"
#include "third_party/blink/public/mojom/frame/frame.mojom-blink.h"
#include "third_party/blink/renderer/bindings/core/v8/idl_types.h"
#include "third_party/blink/renderer/bindings/core/v8/promise_all.h"
#include "third_party/blink/renderer/bindings/core/v8/script_function.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_navigate_event_init.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_navigation_defer_page_swap_handler.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_navigation_defer_page_swap_options.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_navigation_defer_page_swap_restore_callback.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_navigation_intercept_handler.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_navigation_intercept_options.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_navigation_intercept_precommit_handler.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_navigation_navigate_options.h"
#include "third_party/blink/renderer/core/accessibility/ax_object_cache.h"
#include "third_party/blink/renderer/core/dom/abort_controller.h"
#include "third_party/blink/renderer/core/dom/abort_signal.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/focus_params.h"
#include "third_party/blink/renderer/core/event_interface_names.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/frame/deprecation/deprecation.h"
#include "third_party/blink/renderer/core/frame/dom_window.h"
#include "third_party/blink/renderer/core/frame/history_util.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_client.h"
#include "third_party/blink/renderer/core/html/forms/form_data.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/loader/document_loader.h"
#include "third_party/blink/renderer/core/loader/progress_tracker.h"
#include "third_party/blink/renderer/core/navigation_api/navigate_event_dispatch_params.h"
#include "third_party/blink/renderer/core/navigation_api/navigation_api_method_tracker.h"
#include "third_party/blink/renderer/core/navigation_api/navigation_defer_page_swap_controller.h"
#include "third_party/blink/renderer/core/navigation_api/navigation_destination.h"
#include "third_party/blink/renderer/core/navigation_api/navigation_precommit_controller.h"
#include "third_party/blink/renderer/core/navigation_api/navigation_type_util.h"
#include "third_party/blink/renderer/core/page/scrolling/fragment_anchor.h"
#include "third_party/blink/renderer/core/scheduler/task_attribution_top_level_override_scope.h"
#include "third_party/blink/renderer/core/scheduler/task_attribution_util.h"
#include "third_party/blink/renderer/core/scroll/scrollable_area.h"
#include "third_party/blink/renderer/core/timing/event_timing/event_timing.h"
#include "third_party/blink/renderer/core/timing/event_timing/interaction_id_tracker.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_throw_exception.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cancellable_task.h"
#include "v8/include/v8-exception.h"
#include "v8/include/v8-function.h"
#include "v8/include/v8-local-handle.h"

namespace blink {

namespace {
TaskAttributionTopLevelOverrideScope::Type GetTaskAttributionScopeType(
    NavigateEventDispatchParams* params) {
  // The current task state should be used (i.e. not overridden) if the
  // navigation occurs during JS execution. Otherwise ensure the intercept()
  // state is propagated to the handlers.
  return params->involvement == UserNavigationInvolvement::kNone
             ? TaskAttributionTopLevelOverrideScope::Type::kDoNotOverride
             : TaskAttributionTopLevelOverrideScope::Type::kOverride;
}

// Invokes a NavigateEvent callback and catches any pre-call V8 exception
// (e.g., when a callback from a detached frame is no longer runnable) so it
// does not leak as a pending exception on the isolate across a synchronous
// navigation. Rejects with a fresh Error in `script_state`'s realm to avoid
// exposing cross-realm exception objects to navigateerror listeners.
template <typename PromiseType, typename InvokeFn>
ScriptPromise<PromiseType> InvokeHandlerWithTryCatch(ScriptState* script_state,
                                                     InvokeFn invoke_fn) {
  v8::Isolate* isolate = script_state->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::TryCatch try_catch(isolate);
  ScriptPromise<PromiseType> result;
  if (invoke_fn().To(&result)) {
    return result;
  }
  if (try_catch.HasCaught() && try_catch.CanContinue() &&
      script_state->ContextIsValid()) {
    ScriptState::Scope scope(script_state);
    return ScriptPromise<PromiseType>::Reject(
        script_state,
        V8ThrowException::CreateError(
            isolate, "The provided callback is no longer runnable."));
  }
  return ScriptPromise<PromiseType>();
}

}  // namespace

NavigateEvent::NavigateEvent(ExecutionContext* context,
                             const AtomicString& type,
                             NavigateEventInit* init,
                             AbortController* controller)
    : Event(type, init),
      ExecutionContextClient(context),
      navigation_type_(init->navigationType().AsEnum()),
      destination_(init->destination()),
      can_intercept_(init->canIntercept()),
      user_initiated_(init->userInitiated()),
      hash_change_(init->hashChange()),
      controller_(controller),
      signal_(init->signal()),
      form_data_(init->formData()),
      download_request_(init->downloadRequest()),
      info_(init->hasInfo()
                ? init->info()
                : ScriptValue(context->GetIsolate(),
                              v8::Undefined(context->GetIsolate()))),
      has_ua_visual_transition_(init->hasUAVisualTransition()),
      resume_after_deferred_commit_(context) {
  CHECK(IsA<LocalDOMWindow>(context));
  CHECK(!controller_ || controller_->signal() == signal_);
  // Eagerly retarget sourceElement against the document: NavigateEvent is only
  // dispatched on window.navigation, so shadow-internal elements (including
  // user-agent shadow trees like SVG <use>) must never be stored directly or
  // exposed if later detached.
  if (Element* source_element = init->sourceElement()) {
    if (RuntimeEnabledFeatures::RetargetEventSourceGettersEnabled()) {
      source_element_ =
          &source_element->GetDocument().Retarget(*source_element);
    } else {
      source_element_ = source_element;
    }
  }
}

Element* NavigateEvent::sourceElement() const {
  if (RuntimeEnabledFeatures::RetargetEventSourceGettersEnabled()) {
    return source_element_;
  }
  // The source element might be inside a shadow tree (including a user-agent
  // shadow tree, e.g. the instance tree of an SVG <use> element). Retarget it
  // so that shadow-internal nodes are never exposed to script.
  return DynamicTo<Element>(Retarget(source_element_.Get()));
}

bool NavigateEvent::PerformSharedChecks(const String& function_name,
                                        ExceptionState& exception_state) {
  if (!DomWindow()) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kInvalidStateError,
        StrCat({function_name, "() may not be called in a detached window."}));
    return false;
  }
  if (!isTrusted()) {
    exception_state.ThrowSecurityError(
        StrCat({function_name, "() may only be called on a trusted event."}));
    return false;
  }
  if (defaultPrevented()) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kInvalidStateError,
        StrCat({function_name,
                "() may not be called if the event has been canceled."}));
    return false;
  }
  return true;
}

void NavigateEvent::intercept(NavigationInterceptOptions* options,
                              ExceptionState& exception_state) {
  if (!PerformSharedChecks("intercept", exception_state)) {
    return;
  }

  if (!can_intercept_) {
    exception_state.ThrowSecurityError(
        StrCat({"A navigation with URL '", dispatch_params_->url.ElidedString(),
                "' cannot be intercepted by in a window with origin '",
                DomWindow()->GetSecurityOrigin()->ToString(), "' and URL '",
                DomWindow()->Url().ElidedString(), "'."}));
    return;
  }

  if (!IsBeingDispatched()) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kInvalidStateError,
        "intercept() may only be called while the navigate event is being "
        "dispatched.");
    return;
  }

  if (options->hasPrecommitHandler()) {
    if (!cancelable()) {
      exception_state.ThrowDOMException(
          DOMExceptionCode::kInvalidStateError,
          "intercept() may only be called with a precommitHandler when the"
          "navigate event is cancelable.");
      return;
    }
    options->precommitHandler()->SetTaskState(
        CaptureCurrentTaskState(DomWindow()));
    navigation_action_precommit_handlers_list_.push_back(
        options->precommitHandler());
  }

  if (!HasNavigationActions()) {
    DomWindow()->document()->AddFocusedElementChangeObserver(this);
  }

  if (options->hasFocusReset()) {
    if (focus_reset_behavior_ &&
        focus_reset_behavior_->AsEnum() != options->focusReset().AsEnum()) {
      GetExecutionContext()->AddConsoleMessage(
          MakeGarbageCollected<ConsoleMessage>(
              mojom::blink::ConsoleMessageSource::kJavaScript,
              mojom::blink::ConsoleMessageLevel::kWarning,
              StrCat({"The \"", options->focusReset().AsStringView(),
                      "\" value for intercept()'s focusReset option will "
                      "override the previously-passed value of \"",
                      focus_reset_behavior_->AsStringView(), "\"."})));
    }
    focus_reset_behavior_ = options->focusReset();
  }

  if (options->hasScroll()) {
    if (scroll_behavior_ &&
        scroll_behavior_->AsEnum() != options->scroll().AsEnum()) {
      GetExecutionContext()->AddConsoleMessage(
          MakeGarbageCollected<ConsoleMessage>(
              mojom::blink::ConsoleMessageSource::kJavaScript,
              mojom::blink::ConsoleMessageLevel::kWarning,
              StrCat({"The \"", options->scroll().AsStringView(),
                      "\" value for intercept()'s scroll option will override "
                      "the previously-passed value of \"",
                      scroll_behavior_->AsStringView(), "\"."})));
    }
    scroll_behavior_ = options->scroll();
  }

  CHECK(intercept_state_ == InterceptState::kNone ||
        intercept_state_ == InterceptState::kIntercepted);
  intercept_state_ = InterceptState::kIntercepted;
  if (options->hasHandler()) {
    options->handler()->SetTaskState(CaptureCurrentTaskState(DomWindow()));
    navigation_action_handlers_list_.push_back(options->handler());
  }
}

void NavigateEvent::deferPageSwap(NavigationDeferPageSwapOptions* options,
                                  ExceptionState& exception_state) {
  if (!PerformSharedChecks("defer", exception_state)) {
    return;
  }

  if (!can_intercept_) {
    exception_state.ThrowSecurityError(
        StrCat({"A navigation with URL '", dispatch_params_->url.ElidedString(),
                "' cannot be deferred in a window with origin '",
                DomWindow()->GetSecurityOrigin()->ToString(), "' and URL '",
                DomWindow()->Url().ElidedString(), "'."}));
    return;
  }

  if (!IsBeingDispatched()) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kInvalidStateError,
        "deferPageSwap() may only be called while the navigate event is being "
        "dispatched.");
    return;
  }
  if (destination_->sameDocument()) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kInvalidStateError,
        "deferPageSwap() may only be called for cross-document navigations.");
    return;
  }

  deferred_commit_handler_list_.push_back(options->handler());
}

void NavigateEvent::MaybeDeferCrossDocumentCommit(
    ScriptState* script_state,
    NavigateEventDispatchParams* params) {
  if (deferred_commit_handler_list_.empty()) {
    return;
  }

  CHECK(RuntimeEnabledFeatures::NavigateEventDeferCrossDocumentCommitEnabled());
  params->resume_deferred_commit_listener =
      resume_after_deferred_commit_.BindNewPipeAndPassReceiver(
          DomWindow()->GetTaskRunner(TaskType::kDOMManipulation));

  HeapVector<Member<V8NavigationDeferPageSwapHandler>> handler_list;
  handler_list.swap(deferred_commit_handler_list_);

  HeapVector<MemberScriptPromise<IDLAny>> defer_promise_list;
  auto* controller =
      MakeGarbageCollected<NavigationDeferPageSwapController>(this);
  for (auto& handler : handler_list) {
    if (auto promise = InvokeHandlerWithTryCatch<IDLAny>(
            script_state, [&]() { return handler->Invoke(this, controller); });
        !promise.IsEmpty()) {
      defer_promise_list.push_back(promise);
    }
  }

  PromiseAll<IDLAny>::WaitForAll(
      script_state, defer_promise_list,
      bindings::HeapBind(
          [](NavigateEvent* navigate_event, HeapVector<ScriptValue>) {
            navigate_event->ResumeDeferredCommit();
          },
          this),
      bindings::HeapBind(
          [](NavigateEvent* navigate_event, ScriptValue) {
            navigate_event->ResumeDeferredCommit();
          },
          this));
}

void NavigateEvent::Redirect(const String& url_string,
                             NavigationNavigateOptions* options,
                             ExceptionState& exception_state) {
  CHECK_NE(intercept_state_, InterceptState::kNone);
  if (!PerformSharedChecks("redirect", exception_state)) {
    return;
  }

  if (intercept_state_ > InterceptState::kIntercepted) {
    exception_state.ThrowDOMException(DOMExceptionCode::kInvalidStateError,
                                      "navigation has already committed.");
    return;
  }

  if (navigation_type_ != V8NavigationType::Enum::kPush &&
      navigation_type_ != V8NavigationType::Enum::kReplace) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kInvalidStateError,
        "redirect() may only be used on push and replace navigations.");
    return;
  }

  KURL url = KURL(DomWindow()->BaseURL(), url_string);
  if (!url.IsValid()) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kSyntaxError,
        StrCat({"Invalid URL '", url.GetString(), "'."}));
    return;
  }
  if (!CanChangeToUrlForHistoryApi(url, DomWindow()->GetSecurityOrigin(),
                                   DomWindow()->Url())) {
    exception_state.ThrowSecurityError(
        StrCat({"Cannot redirect to '", url.ElidedString(),
                "' in a document with origin '",
                DomWindow()->GetSecurityOrigin()->ToString(), "' and URL '",
                DomWindow()->Url().ElidedString(), "'."}));
    return;
  }

  if (options->history() == V8NavigationHistoryBehavior::Enum::kPush &&
      DomWindow()->GetFrame()->ShouldMaintainTrivialSessionHistory()) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kNotSupportedError,
        "redirect() may not override the history behavior when navigating in a "
        "trivial session history context");
    return;
  }

  if (options->hasState()) {
    scoped_refptr<SerializedScriptValue> serialized_state =
        SerializedScriptValue::Serialize(
            DomWindow()->GetIsolate(), options->state().V8Value(),
            SerializedScriptValue::SerializeOptions(
                SerializedScriptValue::kForStorage),
            exception_state);
    if (exception_state.HadException()) {
      return;
    }
    destination_->SetSerializedState(serialized_state);
    if (auto* api_method_tracker =
            DomWindow()->navigation()->ongoing_api_method_tracker_.Get()) {
      api_method_tracker->SetSerializedState(serialized_state);
    }
  }

  dispatch_params_->url = url;

  if (options->history() == V8NavigationHistoryBehavior::Enum::kPush) {
    navigation_type_ = V8NavigationType::Enum::kPush;
  } else if (options->history() ==
             V8NavigationHistoryBehavior::Enum::kReplace) {
    navigation_type_ = V8NavigationType::Enum::kReplace;
  }

  if (options->hasInfo()) {
    info_ = options->info();
  }
}

void NavigateEvent::AddHandlerDuringPrecommit(
    V8NavigationInterceptHandler* handler,
    ExceptionState& exception_state) {
  if (!PerformSharedChecks("addHandler", exception_state)) {
    return;
  }

  if (intercept_state_ > InterceptState::kIntercepted) {
    exception_state.ThrowDOMException(DOMExceptionCode::kInvalidStateError,
                                      "navigation has already committed.");
    return;
  }

  navigation_action_handlers_list_.push_back(handler);
}

void NavigateEvent::AddDeferPageSwapRestoreCallback(
    V8NavigationDeferPageSwapRestoreCallback* callback,
    ExceptionState& exception_state) {
  if (!PerformSharedChecks("addRestoreCallback", exception_state)) {
    return;
  }

  if (intercept_state_ >= InterceptState::kIntercepted) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kInvalidStateError,
        "navigation has already committed or intercepted.");
    return;
  }

  NavigationApi* navigation = DomWindow()->navigation();
  navigation->restore_callback_list_.push_back(callback);
}

void NavigateEvent::MaybeCommitImmediately(ScriptState* script_state) {
  delayed_load_start_task_handle_ = PostDelayedCancellableTask(
      *DomWindow()->GetTaskRunner(TaskType::kInternalLoading), FROM_HERE,
      BindOnce(&NavigateEvent::DelayedLoadStartTimerFired,
               WrapWeakPersistent(this)),
      kDelayLoadStart);

  if (navigation_action_precommit_handlers_list_.empty()) {
    CommitNow();
    return;
  }

  DomWindow()->GetFrame()->Loader().Progress().ProgressStarted();

  HeapVector<Member<V8NavigationInterceptPrecommitHandler>> handlers_list;
  handlers_list.swap(navigation_action_precommit_handlers_list_);

  auto* controller = MakeGarbageCollected<NavigationPrecommitController>(this);

  HeapVector<MemberScriptPromise<IDLUndefined>> precommit_promises_list;
  for (auto& function : handlers_list) {
    TaskAttributionTopLevelOverrideScope override_scope(
        DomWindow(), GetTaskAttributionScopeType(dispatch_params_),
        TaskAttributionTopLevelOverrideScope::PassKeyType{});
    if (auto promise = InvokeHandlerWithTryCatch<IDLUndefined>(
            script_state, [&]() { return function->Invoke(this, controller); });
        !promise.IsEmpty()) {
      precommit_promises_list.push_back(promise);
    }
  }

  PromiseAll<IDLUndefined>::WaitForAll(
      script_state, precommit_promises_list,
      bindings::HeapBind(&NavigateEvent::CommitNow, this),
      bindings::HeapBind(&NavigateEvent::ReactDone, this,
                         WrapPersistent(script_state), /*did_fulfill=*/false));
}

void NavigateEvent::CommitNow() {
  CHECK_EQ(intercept_state_, InterceptState::kIntercepted);
  CHECK(!dispatch_params_->destination_item || !dispatch_params_->state_object);
  if (signal_->aborted() || !DomWindow()) {
    return;
  }

  EventTiming::From(*DomWindow())
      .GetInteractionIdTracker()
      .WillNavigateEventCommitNow(dispatch_params_->interaction_id);

  intercept_state_ = InterceptState::kCommitted;

  auto* state_object = dispatch_params_->destination_item
                           ? dispatch_params_->destination_item->StateObject()
                           : dispatch_params_->state_object.get();
  auto fire_popstate =
      dispatch_params_->event_type == NavigateEventType::kFragment &&
              (!DomWindow()->navigation()->ongoing_api_method_tracker_ ||
               navigation_type_ == V8NavigationType::Enum::kTraverse)
          ? FirePopstate::kYes
          : FirePopstate::kNo;

  // In the spec, the URL and history update steps are not called for reloads.
  // In our implementation, we call the corresponding function anyway, but
  // |type| being a reload type makes it do none of the spec-relevant
  // steps. Instead it does stuff like the loading spinner and use counters.

  // Pass the original initiator origin and transient user activation state to
  // ensure that security checks and user-gesture attribution for the committed
  // navigation (e.g., Scroll-to-Text Fragment restrictions and
  // NavigationHandle::HasUserGesture()) reflect the actual initiator at
  // navigation start rather than this target document's live state at commit
  // time.
  DomWindow()->document()->Loader()->RunURLAndHistoryUpdateSteps(
      dispatch_params_->url, dispatch_params_->destination_item,
      mojom::blink::SameDocumentNavigationType::kNavigationApiIntercept,
      state_object, ToWebFrameLoadType(navigation_type_), fire_popstate,
      dispatch_params_->should_skip_screenshot, dispatch_params_->involvement,
      dispatch_params_->has_transient_user_activation,
      dispatch_params_->interaction_id, dispatch_params_->is_browser_initiated,
      dispatch_params_->is_synchronously_committed_same_document,
      dispatch_params_->initiator_origin.get());
  if (LocalDOMWindow* window = DomWindow()) {
    window->GetFrame()->Loader().Progress().DidNavigationApiIntercept();
  }
}

void NavigateEvent::React(ScriptState* script_state) {
  CHECK(navigation_action_handlers_list_.empty());
  has_reacted_ = true;
  PromiseAll<IDLUndefined>::WaitForAll(
      script_state, navigation_action_promises_list_,
      bindings::HeapBind(
          [](NavigateEvent* navigate_event, ScriptState* script_state) {
            navigate_event->ReactDone(script_state, /*did_fulfill=*/true,
                                      ScriptValue());
          },
          this, script_state),
      bindings::HeapBind(&NavigateEvent::ReactDone, this, script_state,
                         /*did_fulfill=*/false));

  if (HasNavigationActions() && DomWindow()) {
    if (AXObjectCache* cache =
            DomWindow()->document()->ExistingAXObjectCache()) {
      cache->HandleLoadStart(DomWindow()->document());
    }
  }
}

void NavigateEvent::ResumeDeferredCommit() {
  if (!resume_after_deferred_commit_.is_bound()) {
    return;
  }

  CHECK(RuntimeEnabledFeatures::NavigateEventDeferCrossDocumentCommitEnabled());
  resume_after_deferred_commit_->ResumeDeferredCommit();
}

void NavigateEvent::ReactDone(ScriptState* script_state,
                              bool did_fulfill,
                              ScriptValue value) {
  CHECK_NE(intercept_state_, InterceptState::kFinished);

  LocalDOMWindow* window = DomWindow();
  if (!window) {
    return;
  }

  delayed_load_start_task_handle_.Cancel();

  if (signal_->aborted()) {
    return;
  }

  CHECK_EQ(this, window->navigation()->ongoing_navigate_event_);
  window->navigation()->ongoing_navigate_event_ = nullptr;

  if (intercept_state_ == InterceptState::kIntercepted) {
    CHECK(!did_fulfill);
    if (!dispatch_params_->is_synchronously_committed_same_document) {
      window->GetFrame()->Client()->DidFailAsyncSameDocumentCommit();
    }
  }

  if (intercept_state_ >= InterceptState::kCommitted) {
    PotentiallyResetTheFocus();
    if (did_fulfill) {
      PotentiallyProcessScrollBehavior();
    }
    intercept_state_ = InterceptState::kFinished;
  }

  if (did_fulfill) {
    window->navigation()->DidFinishOngoingNavigation();
  } else {
    Abort(script_state, value);
  }

  if (HasNavigationActions()) {
    if (LocalFrame* frame = window->GetFrame()) {
      frame->Loader().DidFinishNavigation(
          did_fulfill ? FrameLoader::NavigationFinishState::kSuccess
                      : FrameLoader::NavigationFinishState::kFailure);
    }
    if (AXObjectCache* cache = window->document()->ExistingAXObjectCache()) {
      cache->HandleLoadComplete(window->document());
    }
  }
}

void NavigateEvent::Abort(ScriptState* script_state, ScriptValue error) {
  if (IsBeingDispatched()) {
    preventDefault();
  }

  NavigationApi* navigation = DomWindow()->navigation();
  CHECK(controller_);
  auto* previous = navigation->ongoing_navigate_event_.Get();
  controller_->abort(script_state, error);
  if (navigation->ongoing_navigate_event_ == previous) {
    navigation->ongoing_navigate_event_ = nullptr;
  }
  delayed_load_start_task_handle_.Cancel();
  if (!defaultPrevented()) {
    switch (intercept_state_) {
      case InterceptState::kIntercepted: {
        LocalFrame* frame = DomWindow()->GetFrame();
        if (frame->IsLoading()) {
          frame->Loader().Progress().ProgressCompleted();
        }
        if (!dispatch_params_->is_synchronously_committed_same_document) {
          frame->Client()->DidFailAsyncSameDocumentCommit();
        }
        break;
      }
      case InterceptState::kCommitted:
        DomWindow()->GetFrame()->Loader().Progress().ProgressCompleted();
        break;
      default:
        break;
    }
  }
  navigation->DidAbort(error);
}

void NavigateEvent::DelayedLoadStartTimerFired() {
  if (!DomWindow()) {
    return;
  }

  auto& frame_host = DomWindow()->GetFrame()->GetLocalFrameHostRemote();
  frame_host.StartLoadingForAsyncNavigationApiCommit();
}

void NavigateEvent::FinalizeNavigationActionPromisesList() {
  HeapVector<Member<V8NavigationInterceptHandler>> handlers_list;
  handlers_list.swap(navigation_action_handlers_list_);

  if (handlers_list.empty() || !DomWindow()) {
    return;
  }

  ScriptState* script_state =
      ToScriptStateForMainWorld(DomWindow()->GetFrame());
  if (!script_state || !script_state->ContextIsValid()) {
    return;
  }

  for (auto& function : handlers_list) {
    TaskAttributionTopLevelOverrideScope override_scope(
        DomWindow(), GetTaskAttributionScopeType(dispatch_params_),
        TaskAttributionTopLevelOverrideScope::PassKeyType{});
    if (auto promise = InvokeHandlerWithTryCatch<IDLUndefined>(
            script_state, [&]() { return function->Invoke(this); });
        !promise.IsEmpty()) {
      navigation_action_promises_list_.push_back(promise);
    }
  }
}

void NavigateEvent::PotentiallyResetTheFocus() {
  CHECK(intercept_state_ == InterceptState::kCommitted ||
        intercept_state_ == InterceptState::kScrolled);
  auto* document = DomWindow()->document();
  document->RemoveFocusedElementChangeObserver(this);

  // If focus has changed since intercept() was invoked, don't reset
  // focus.
  if (did_change_focus_during_intercept_) {
    return;
  }

  // If we're in "navigation API mode" per the above, then either leaving focus
  // reset behavior as the default, or setting it to "after-transition"
  // explicitly, should reset the focus.
  if (focus_reset_behavior_ &&
      focus_reset_behavior_->AsEnum() !=
          V8NavigationFocusReset::Enum::kAfterTransition) {
    return;
  }

  if (Element* focus_delegate = document->GetAutofocusDelegate()) {
    focus_delegate->Focus(FocusParams(
        dispatch_params_->involvement == UserNavigationInvolvement::kActivation
            ? FocusTrigger::kUserGesture
            : FocusTrigger::kScript));
  } else {
    document->ClearFocusedElement();
    document->SetSequentialFocusNavigationStartingPoint(nullptr);
  }
}

void NavigateEvent::DidChangeFocus() {
  CHECK(HasNavigationActions());
  did_change_focus_during_intercept_ = true;
}

void NavigateEvent::scroll(ExceptionState& exception_state) {
  if (!PerformSharedChecks("scroll", exception_state)) {
    return;
  }

  if (intercept_state_ == InterceptState::kFinished) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kInvalidStateError,
        "scroll() may not be called after transition completes");
    return;
  }
  if (intercept_state_ == InterceptState::kScrolled) {
    exception_state.ThrowDOMException(DOMExceptionCode::kInvalidStateError,
                                      "scroll() already called");
    return;
  }
  if (intercept_state_ == InterceptState::kNone) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kInvalidStateError,
        "intercept() must be called before scroll()");
    return;
  }
  if (intercept_state_ == InterceptState::kIntercepted) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kInvalidStateError,
        "scroll() may not be called before commit.");
    return;
  }

  ProcessScrollBehavior();
}

void NavigateEvent::PotentiallyProcessScrollBehavior() {
  CHECK(intercept_state_ == InterceptState::kCommitted ||
        intercept_state_ == InterceptState::kScrolled);
  if (intercept_state_ == InterceptState::kScrolled) {
    return;
  }
  if (scroll_behavior_ &&
      scroll_behavior_->AsEnum() == V8NavigationScrollBehavior::Enum::kManual) {
    return;
  }
  ProcessScrollBehavior();
}

void NavigateEvent::ProcessScrollBehavior() {
  CHECK_EQ(intercept_state_, InterceptState::kCommitted);
  intercept_state_ = InterceptState::kScrolled;

  std::optional<HistoryItem::ViewState> view_state =
      dispatch_params_->destination_item
          ? dispatch_params_->destination_item->GetViewState()
          : std::nullopt;
  auto scroll_behavior = has_ua_visual_transition_
                             ? mojom::blink::ScrollBehavior::kInstant
                             : mojom::blink::ScrollBehavior::kAuto;

  if (!FragmentAnchor::TryCreate(dispatch_params_->url,
                                 *DomWindow()->GetFrame(), false)) {
    DomWindow()->GetFrame()->View()->GetScrollableArea()->SetScrollOffset(
        ScrollOffset(0, 0), mojom::blink::ScrollType::kProgrammatic,
        cc::ScrollSourceType::kNone, mojom::blink::ScrollBehavior::kAuto);
  }

  // Use mojom::blink::ScrollRestorationType::kAuto unconditionally here
  // because we are certain that we want to actually scroll if we reach this
  // point. Using mojom::blink::ScrollRestorationType::kManual would block the
  // scroll.
  DomWindow()->GetFrame()->Loader().ProcessScrollForSameDocumentNavigation(
      dispatch_params_->url, ToWebFrameLoadType(navigation_type_), view_state,
      mojom::blink::ScrollRestorationType::kAuto, scroll_behavior);
}

const AtomicString& NavigateEvent::InterfaceName() const {
  return event_interface_names::kNavigateEvent;
}

void NavigateEvent::Trace(Visitor* visitor) const {
  Event::Trace(visitor);
  ExecutionContextClient::Trace(visitor);
  visitor->Trace(dispatch_params_);
  visitor->Trace(destination_);
  visitor->Trace(controller_);
  visitor->Trace(signal_);
  visitor->Trace(form_data_);
  visitor->Trace(info_);
  visitor->Trace(source_element_);
  visitor->Trace(navigation_action_precommit_handlers_list_);
  visitor->Trace(navigation_action_promises_list_);
  visitor->Trace(navigation_action_handlers_list_);
  visitor->Trace(deferred_commit_handler_list_);
  visitor->Trace(resume_after_deferred_commit_);
}

}  // namespace blink
