// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_BINDINGS_CORE_V8_V8_MICROTASKS_SCOPE_H_
#define THIRD_PARTY_BLINK_RENDERER_BINDINGS_CORE_V8_V8_MICROTASKS_SCOPE_H_

#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "v8/include/cppgc/macros.h"
#include "v8/include/v8-microtask-queue.h"

namespace blink {

class Agent;
class ExecutionContext;

class V8DoNotRunMicrotasksScope final {
  CPPGC_STACK_ALLOCATED();

 public:
  explicit V8DoNotRunMicrotasksScope(ScriptState* script_state)
      : V8DoNotRunMicrotasksScope(ExecutionContext::From(script_state)) {}

  explicit V8DoNotRunMicrotasksScope(ExecutionContext* execution_context)
      : scope_(execution_context->GetIsolate(),
               ToMicrotaskQueue(execution_context),
               v8::MicrotasksScope::kDoNotRunMicrotasks) {}

  V8DoNotRunMicrotasksScope(const V8DoNotRunMicrotasksScope&) = delete;
  V8DoNotRunMicrotasksScope& operator=(const V8DoNotRunMicrotasksScope&) =
      delete;

 private:
  v8::MicrotasksScope scope_;
};

class CORE_EXPORT V8RunMicrotasksScope final {
  CPPGC_STACK_ALLOCATED();

 public:
  explicit V8RunMicrotasksScope(ScriptState* script_state)
      : V8RunMicrotasksScope(ExecutionContext::From(script_state)) {}

  explicit V8RunMicrotasksScope(ExecutionContext* execution_context);
  ~V8RunMicrotasksScope() {
    if (deferred_agent_) [[unlikely]] {
      DecrementDeferredDepth();
    }
  }

  V8RunMicrotasksScope(const V8RunMicrotasksScope&) = delete;
  V8RunMicrotasksScope& operator=(const V8RunMicrotasksScope&) = delete;

  // Returns the effective microtasks scope depth for `execution_context`'s
  // EventLoop, including active V8RunMicrotasksScope instances that were
  // downgraded to kDoNotRunMicrotasks due to deferred checkpoints (which V8
  // does not count in v8::MicrotaskQueue::GetMicrotasksScopeDepth()). Blink
  // callers querying recursion/call depth must use this rather than V8's depth
  // API directly.
  static int GetCurrentDepth(ExecutionContext* execution_context);

 private:
  V8RunMicrotasksScope(ExecutionContext* execution_context, Agent* agent);
  void DecrementDeferredDepth();

  // Non-null only when this scope was downgraded to kDoNotRunMicrotasks due to
  // deferred checkpoints. Stored on the scope so destruction decrements the
  // same EventLoop even if the context's Agent changes (e.g.
  // LocalDOMWindow::ResetWindowAgent()).
  Agent* const deferred_agent_;
  v8::MicrotasksScope scope_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_BINDINGS_CORE_V8_V8_MICROTASKS_SCOPE_H_
