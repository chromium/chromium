// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/bindings/core/v8/v8_microtasks_scope.h"

#include "third_party/blink/renderer/core/execution_context/agent.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/platform/scheduler/public/event_loop.h"

namespace blink {

V8RunMicrotasksScope::V8RunMicrotasksScope(ExecutionContext* execution_context)
    : V8RunMicrotasksScope(execution_context, execution_context->GetAgent()) {}

V8RunMicrotasksScope::V8RunMicrotasksScope(ExecutionContext* execution_context,
                                           Agent* agent)
    : deferred_agent_(agent->event_loop()->ShouldDeferMicrotaskCheckpoints()
                          ? agent
                          : nullptr),
      scope_(execution_context->GetIsolate(),
             agent->event_loop()->microtask_queue(),
             deferred_agent_ ? v8::MicrotasksScope::kDoNotRunMicrotasks
                             : v8::MicrotasksScope::kRunMicrotasks) {
  if (deferred_agent_) [[unlikely]] {
    deferred_agent_->event_loop()->IncrementDeferredMicrotasksScopeDepth();
  }
}

void V8RunMicrotasksScope::DecrementDeferredDepth() {
  deferred_agent_->event_loop()->DecrementDeferredMicrotasksScopeDepth();
}

// static
int V8RunMicrotasksScope::GetCurrentDepth(ExecutionContext* execution_context) {
  scheduler::EventLoop& event_loop =
      *execution_context->GetAgent()->event_loop();
  return event_loop.microtask_queue()->GetMicrotasksScopeDepth() +
         event_loop.DeferredMicrotasksScopeDepth();
}

}  // namespace blink
