// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"

#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_microtasks_scope.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_throw_dom_exception.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/probe/core_probes.h"
#include "third_party/blink/renderer/platform/bindings/lazy_source_location.h"
#include "third_party/blink/renderer/platform/bindings/source_location.h"
#include "third_party/blink/renderer/platform/bindings/v8_throw_exception.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"

#if DCHECK_IS_ON()
#include "base/debug/alias.h"
#include "components/crash/core/common/crash_key.h"
#endif

namespace blink {

ScriptPromiseResolverBase::ScriptPromiseResolverBase(
    ScriptState* script_state,
    const ExceptionContext& exception_context)
    : state_(kPending),
      script_state_(script_state),
      exception_context_(exception_context) {
  // A call pro Promise::Resolver::New() would reset a pending
  // excepiton, so make sure we don't get here with one.
  v8::Isolate* isolate = script_state->GetIsolate();
  ExceptionState::AssertNoPendingException(isolate);
  resolver_.Reset(
      isolate,
      v8::Promise::Resolver::New(script_state->GetContext()).ToLocalChecked());
  lazy_source_location_ = LazySourceLocation::FromCurrentStack(isolate);
}

ScriptPromiseResolverBase::~ScriptPromiseResolverBase() = default;

#if DCHECK_IS_ON()
void ScriptPromiseResolverBase::Dispose() {
  // This assertion fails if:
  //  - promise() is called at least once and
  //  - this resolver is destructed before it is resolved, rejected,
  //    detached, the V8 isolate is terminated or the associated
  //    ExecutionContext is stopped.
  const bool is_properly_detached = state_ == kDone || !is_promise_called_ ||
                                    !GetScriptState()->ContextIsValid() ||
                                    !GetExecutionContext() ||
                                    GetExecutionContext()->IsContextDestroyed();
  if (!is_properly_detached && !suppress_detach_check_) {
    // This is here to make it easier to track down which promise resolvers are
    // being abandoned. See https://crbug.com/873980.
    static crash_reporter::CrashKeyString<1024> trace_key(
        "scriptpromiseresolver-trace");
    crash_reporter::SetCrashKeyStringToStackTrace(&trace_key,
                                                  create_stack_trace_);
    DCHECK(false)
        << "ScriptPromiseResolverBase was not properly detached; created at\n"
        << create_stack_trace_.ToString();
  }
}
#endif

void ScriptPromiseResolverBase::Reject(DOMException* value) {
  Reject<DOMException>(value);
}

void ScriptPromiseResolverBase::Reject(v8::Local<v8::Value> value) {
  Reject<IDLAny>(value);
}

void ScriptPromiseResolverBase::Reject(const ScriptValue& value) {
  Reject<IDLAny>(value);
}

void ScriptPromiseResolverBase::Reject(const char* value) {
  Reject<IDLString>(value);
}

void ScriptPromiseResolverBase::Reject(bool value) {
  Reject<IDLBoolean>(value);
}

void ScriptPromiseResolverBase::RejectWithDOMException(
    DOMExceptionCode exception_code,
    const String& message) {
  if (!PrepareToResolveOrReject<kRejecting>()) {
    return;
  }
  ScriptState::Scope scope(script_state_.Get());
  v8::Isolate* isolate = script_state_->GetIsolate();
  auto exception =
      V8ThrowDOMException::CreateOrEmpty(isolate, exception_code, message);
  CHECK(!exception.IsEmpty());
  ApplyContextToException(
      script_state_, exception, exception_context_.GetType(),
      exception_context_.GetClassName(), exception_context_.GetPropertyName());
  value_.Reset(isolate, exception);
  NotifyResolveOrReject();
}

void ScriptPromiseResolverBase::RejectWithSecurityError(
    const String& sanitized_message,
    const String& unsanitized_message) {
  if (!PrepareToResolveOrReject<kRejecting>()) {
    return;
  }
  ScriptState::Scope scope(script_state_.Get());
  v8::Isolate* isolate = script_state_->GetIsolate();
  auto exception = V8ThrowDOMException::CreateOrEmpty(
      isolate, DOMExceptionCode::kSecurityError, sanitized_message,
      unsanitized_message);
  CHECK(!exception.IsEmpty());
  ApplyContextToException(
      script_state_, exception, exception_context_.GetType(),
      exception_context_.GetClassName(), exception_context_.GetPropertyName());
  value_.Reset(isolate, exception);
  NotifyResolveOrReject();
}

String AddContext(const ExceptionContext& context, const String& message) {
  return ExceptionMessages::AddContextToMessage(
      context.GetType(), context.GetClassName(), context.GetPropertyName(),
      message);
}

void ScriptPromiseResolverBase::RejectWithTypeError(const String& message) {
  if (!PrepareToResolveOrReject<kRejecting>()) {
    return;
  }
  ScriptState::Scope scope(script_state_.Get());
  v8::Isolate* isolate = script_state_->GetIsolate();
  value_.Reset(isolate, V8ThrowException::CreateTypeError(
                            isolate, AddContext(exception_context_, message)));
  NotifyResolveOrReject();
}

void ScriptPromiseResolverBase::RejectWithRangeError(const String& message) {
  if (!PrepareToResolveOrReject<kRejecting>()) {
    return;
  }
  ScriptState::Scope scope(script_state_.Get());
  v8::Isolate* isolate = script_state_->GetIsolate();
  value_.Reset(isolate, V8ThrowException::CreateRangeError(
                            isolate, AddContext(exception_context_, message)));
  NotifyResolveOrReject();
}

void ScriptPromiseResolverBase::Detach() {
  // Reset state even if we're already kDone. The resolver_ will not have been
  // reset yet if this was marked kDone due to resolve/reject, and an explicit
  // Detach() should really clear everything.
  state_ = kDone;
  resolver_.Reset();
  value_.Reset();
}

void ScriptPromiseResolverBase::NotifyResolveOrReject() {
  ExecutionContext* execution_context = GetExecutionContext();
  if (!execution_context ||
      script_state_->GetIsolate()->IsExecutionTerminating()) {
    // Cross-world serialization when setting `value_` in `ResolveOrReject`
    // may invoke getters that synchronously detach the context or trigger
    // termination. Keep `resolver_` intact so `Promise()` still works.
    state_ = kDone;
    value_.Reset();
    return;
  }
  if (execution_context->IsContextPaused()) {
    ScheduleResolveOrReject();
    return;
  }
  // TODO(esprehn): This is a hack, instead we should CHECK that
  // script is allowed, and v8 should be running the entry hooks below and
  // crashing if script is forbidden. We should then audit all users of
  // ScriptPromiseResolverBase and the related specs and switch to an async
  // resolve.
  // See: http://crbug.com/663476
  if (ScriptForbiddenScope::IsScriptForbidden()) {
    ScheduleResolveOrReject();
    return;
  }
  ResolveOrRejectImmediately();
}

void ScriptPromiseResolverBase::ResolveOrRejectImmediately() {
  DCHECK(!GetExecutionContext()->IsContextDestroyed());
  DCHECK(!GetExecutionContext()->IsContextPaused());

  probe::WillHandlePromise(
      GetExecutionContext(), script_state_, state_ == kResolving,
      exception_context_.GetClassName(), exception_context_.GetPropertyName(),
      lazy_source_location_.Get());

  V8DoNotRunMicrotasksScope microtasks_scope(script_state_);
  auto resolver = resolver_.Get(script_state_->GetIsolate());
  if (state_ == kResolving) {
    // TODO(462010740): clean up call sites with pending exceptions.
    ExceptionState::AssertNoPendingException(script_state_->GetIsolate());
    std::ignore = resolver->Resolve(script_state_->GetContext(),
                                    value_.Get(script_state_->GetIsolate()));
  } else {
    DCHECK_EQ(state_, kRejecting);
    std::ignore = resolver->Reject(script_state_->GetContext(),
                                   value_.Get(script_state_->GetIsolate()));
  }

  // Don't reset `resolver_`, so that Promise() still works.
  state_ = kDone;
  value_.Reset();
}

void ScriptPromiseResolverBase::ScheduleResolveOrReject() {
  GetExecutionContext()
      ->GetTaskRunner(TaskType::kMicrotask)
      ->PostTask(FROM_HERE,
                 BindOnce(&ScriptPromiseResolverBase::ResolveOrRejectDeferred,
                          WrapPersistent(this)));
}

void ScriptPromiseResolverBase::ResolveOrRejectDeferred() {
  DCHECK(state_ == kResolving || state_ == kRejecting);
  if (!GetExecutionContext() ||
      script_state_->GetIsolate()->IsExecutionTerminating()) {
    state_ = kDone;
    value_.Reset();
    return;
  }

  ScriptState::Scope scope(script_state_.Get());
  ResolveOrRejectImmediately();
}

void ScriptPromiseResolverBase::Trace(Visitor* visitor) const {
  visitor->Trace(script_state_);
  visitor->Trace(resolver_);
  visitor->Trace(value_);
  visitor->Trace(lazy_source_location_);
}

ExecutionContext* ScriptPromiseResolverBase::GetExecutionContext() {
  if (!GetScriptState()->ContextIsValid()) {
    return nullptr;
  }
  auto* execution_context = ExecutionContext::From(script_state_);
  return execution_context->IsContextDestroyed() ? nullptr : execution_context;
}

}  // namespace blink
