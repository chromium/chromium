// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/ad_tracker/script_initiation_monitor.h"

#include "third_party/blink/renderer/core/ad_tracker/lazy_stack_trace.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/loader/document_loader.h"
#include "third_party/blink/renderer/core/probe/core_probes.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/loader/fetch/fetch_initiator_info.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "v8/include/v8.h"

namespace blink {

// static
void ScriptInitiationMonitor::Init() {
  CallbackScriptAncestry::SetCaptureFunction(&CaptureCallbackScriptAncestry);
}

// static
ScriptAncestryData ScriptInitiationMonitor::CaptureCallbackScriptAncestry(
    ScriptState& incumbent_script_state) {
  ExecutionContext* execution_context =
      ExecutionContext::From(&incumbent_script_state);
  ScriptInitiationMonitor* monitor =
      ScriptInitiationMonitor::FromExecutionContext(execution_context);
  if (!monitor) {
    return ScriptAncestryData();
  }
  return monitor->CaptureCallbackAncestry();
}

// static
ScriptInitiationMonitor* ScriptInitiationMonitor::FromExecutionContext(
    ExecutionContext* execution_context) {
  if (auto* window = DynamicTo<LocalDOMWindow>(execution_context)) {
    if (LocalFrame* frame = window->GetFrame()) {
      return frame->GetScriptInitiationMonitor();
    }
  }
  return nullptr;
}

ScriptInitiationMonitor::ScriptInitiationMonitor(LocalFrame* local_root)
    : local_root_(local_root) {
  local_root_->GetProbeSink()->AddScriptInitiationMonitor(this);
}

ScriptInitiationMonitor::~ScriptInitiationMonitor() {
  DCHECK(!local_root_);
}

void ScriptInitiationMonitor::Shutdown() {
  if (!local_root_) {
    return;
  }
  local_root_->GetProbeSink()->RemoveScriptInitiationMonitor(this);
  active_native_apis_.Clear();
  saved_active_native_apis_.clear();
  local_root_ = nullptr;
}

void ScriptInitiationMonitor::AddObserver(Observer* observer) {
  observers_.insert(observer);
}

void ScriptInitiationMonitor::RemoveObserver(Observer* observer) {
  observers_.erase(observer);
}

v8::Isolate* ScriptInitiationMonitor::GetIsolate() const {
  if (local_root_ && local_root_->DomWindow()) {
    return local_root_->DomWindow()->GetIsolate();
  }
  return v8::Isolate::TryGetCurrent();
}

void ScriptInitiationMonitor::Will(const probe::ExecuteScript& probe) {
  v8::Isolate* isolate = GetIsolate();
  LazyStackTrace stack_trace(isolate);
  V8ScriptId script_id(probe.script_id);
  for (auto& observer : observers_) {
    if (observer) {
      observer->WillExecuteScript(*probe.context, script_id, probe.script_url,
                                  stack_trace);
    }
  }
  // Suspend any active native API scopes while the script body itself executes
  // so that operations performed by a synchronously executing script (e.g.,
  // setTimeout, fetch) are not treated as part of the outer native API call.
  saved_active_native_apis_.push_back(active_native_apis_);
  active_native_apis_.Clear();
}

void ScriptInitiationMonitor::Did(const probe::ExecuteScript& probe) {
  if (!saved_active_native_apis_.empty()) {
    active_native_apis_ = saved_active_native_apis_.back();
    saved_active_native_apis_.pop_back();
  }
  V8ScriptId script_id(probe.script_id);
  for (auto& observer : observers_) {
    if (observer) {
      observer->DidExecuteScript(script_id);
    }
  }
}

void ScriptInitiationMonitor::Will(const probe::CallFunction& probe) {
  v8::Isolate* isolate = GetIsolate();
  LazyStackTrace stack_trace(isolate);
  V8ScriptId script_id(v8::Message::kNoScriptIdInfo);
  if (isolate && !probe.function.IsEmpty()) {
    script_id = V8ScriptId(probe.function->ScriptId());
  }
  const bool is_nested = probe.depth > 0;
  for (auto& observer : observers_) {
    if (observer) {
      observer->WillCallFunction(*probe.context, script_id, is_nested,
                                 stack_trace);
    }
  }
  // Suspend any active native API scopes while the JS callback runs.
  saved_active_native_apis_.push_back(active_native_apis_);
  active_native_apis_.Clear();
}

void ScriptInitiationMonitor::Did(const probe::CallFunction& probe) {
  if (!saved_active_native_apis_.empty()) {
    active_native_apis_ = saved_active_native_apis_.back();
    saved_active_native_apis_.pop_back();
  }
  v8::Isolate* isolate = GetIsolate();
  V8ScriptId script_id(v8::Message::kNoScriptIdInfo);
  if (isolate && !probe.function.IsEmpty()) {
    script_id = V8ScriptId(probe.function->ScriptId());
  }
  const bool is_nested = probe.depth > 0;
  for (auto& observer : observers_) {
    if (observer) {
      observer->DidCallFunction(script_id, is_nested);
    }
  }
}

void ScriptInitiationMonitor::DidCreateAsyncTask(
    probe::AsyncTaskContext* task_context) {
  v8::Isolate* isolate = GetIsolate();
  LazyStackTrace stack_trace(isolate);
  for (auto& observer : observers_) {
    if (observer) {
      observer->DidCreateAsyncTask(task_context, stack_trace);
    }
  }
}

void ScriptInitiationMonitor::DidStartAsyncTask(
    probe::AsyncTaskContext* task_context) {
  CHECK(task_context);
  DidStartAsyncTask(task_context->script_ancestry());
}

void ScriptInitiationMonitor::DidFinishAsyncTask(
    probe::AsyncTaskContext* task_context) {
  CHECK(task_context);
  DidFinishAsyncTask();
}

void ScriptInitiationMonitor::DidStartAsyncTask(
    const ScriptAncestryData& ancestry) {
  for (auto& observer : observers_) {
    if (observer) {
      observer->DidStartAsyncTask(ancestry);
    }
  }
}

void ScriptInitiationMonitor::DidFinishAsyncTask() {
  for (auto& observer : observers_) {
    if (observer) {
      observer->DidFinishAsyncTask();
    }
  }
}

void ScriptInitiationMonitor::DidRegisterDynamicScript(V8ScriptId script_id) {
  v8::Isolate* isolate = GetIsolate();
  LazyStackTrace stack_trace(isolate);
  for (auto& observer : observers_) {
    if (observer) {
      observer->DidRegisterDynamicScript(script_id, stack_trace);
    }
  }
}

void ScriptInitiationMonitor::DidCompileModuleScript(
    ExecutionContext& execution_context,
    V8ScriptId script_id,
    const String& script_url,
    bool is_inline,
    probe::AsyncTaskContext* task_context) {
  v8::Isolate* isolate = execution_context.GetIsolate();
  LazyStackTrace stack_trace(isolate);
  for (auto& observer : observers_) {
    if (observer) {
      observer->DidCompileModuleScript(execution_context, script_id, script_url,
                                       is_inline, task_context, stack_trace);
    }
  }
}

void ScriptInitiationMonitor::DidCreateLocalFrame(LocalFrame* frame) {
  v8::Isolate* isolate = GetIsolate();
  LazyStackTrace stack_trace(isolate);
  for (auto& observer : observers_) {
    if (observer) {
      observer->DidCreateFrame(frame, stack_trace);
    }
  }
}

void ScriptInitiationMonitor::DidSwapLocalFrame(LocalFrame* old_frame,
                                                LocalFrame* new_frame) {
  for (auto& observer : observers_) {
    if (observer) {
      observer->DidSwapFrame(old_frame, new_frame);
    }
  }
}

ScriptAncestryData ScriptInitiationMonitor::CaptureCallbackAncestry() {
  ScriptAncestryData ancestry;
  if (observers_.empty()) {
    return ancestry;
  }
  v8::Isolate* isolate = GetIsolate();
  LazyStackTrace stack_trace(isolate);
  for (auto& observer : observers_) {
    if (observer) {
      observer->DidCreateCallback(ancestry, stack_trace);
    }
  }
  return ancestry;
}

void ScriptInitiationMonitor::ScopedCallbackScriptAncestry::Enter(
    ExecutionContext* execution_context,
    const ScriptAncestryData& ancestry) {
  monitor_ = ScriptInitiationMonitor::FromExecutionContext(execution_context);
  if (!monitor_) {
    return;
  }
  monitor_->DidStartAsyncTask(ancestry);
}

void ScriptInitiationMonitor::ScopedCallbackScriptAncestry::Exit() {
  monitor_->DidFinishAsyncTask();
}

void ScriptInitiationMonitor::Trace(Visitor* visitor) const {
  visitor->Trace(local_root_);
  visitor->Trace(observers_);
}

}  // namespace blink
