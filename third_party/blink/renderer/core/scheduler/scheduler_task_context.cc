// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/scheduler/scheduler_task_context.h"

#include "third_party/blink/renderer/core/dom/abort_signal.h"
#include "third_party/blink/renderer/core/scheduler/dom_task_signal.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"

namespace blink {

SchedulerTaskContext::SchedulerTaskContext(ScriptState* scheduler_script_state,
                                           AbortSignal* abort_source,
                                           DOMTaskSignal* priority_source)
    : abort_source_(abort_source),
      priority_source_(priority_source),
      scheduler_script_state_(scheduler_script_state) {}

void SchedulerTaskContext::Trace(Visitor* visitor) const {
  visitor->Trace(abort_source_);
  visitor->Trace(priority_source_);
  visitor->Trace(scheduler_script_state_);
}

AbortSignal* SchedulerTaskContext::AbortSource() {
  return abort_source_.Get();
}

DOMTaskSignal* SchedulerTaskContext::PrioritySource() {
  return priority_source_.Get();
}

const ScriptState* SchedulerTaskContext::GetScriptState() const {
  return scheduler_script_state_.Get();
}

}  // namespace blink
