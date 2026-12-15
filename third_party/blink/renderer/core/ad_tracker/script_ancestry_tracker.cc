// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/ad_tracker/script_ancestry_tracker.h"

#include "third_party/blink/renderer/core/ad_tracker/lazy_stack_trace.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/probe/core_probes.h"
#include "third_party/blink/renderer/platform/bindings/thread_debugger.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/wtf/text/format.h"
#include "v8/include/v8-inspector.h"

namespace blink {

namespace {

v8_inspector::V8DebuggerId GetDebuggerIdForCurrentContext(
    v8::Isolate* isolate) {
  v8::Local<v8::Context> v8_context = isolate->GetCurrentContext();
  CHECK(!v8_context.IsEmpty());
  int context_id = v8_inspector::V8ContextInfo::executionContextId(v8_context);
  return ThreadDebugger::From(isolate)->GetV8Inspector()->uniqueDebuggerId(
      context_id);
}

String GenerateFakeUrlFromScriptId(V8ScriptId script_id) {
  // Null string is used to represent scripts with neither a name nor an ID.
  if (script_id.value() == v8::Message::kNoScriptIdInfo) {
    return String();
  }

  // The prefix cannot appear in real URLs.
  return Format("{{ id {} }}", script_id.value());
}

}  // namespace

ScriptAncestryTracker::ScriptAncestryTracker(LocalFrame* local_root,
                                             ScriptInitiationMonitor* monitor)
    : local_root_(local_root), monitor_(monitor) {
  CHECK(local_root_);
  CHECK(monitor_);
  monitor_->AddObserver(this);
}

ScriptAncestryTracker::~ScriptAncestryTracker() = default;

v8::Isolate* ScriptAncestryTracker::GetIsolate() const {
  return monitor_ ? monitor_->GetIsolate() : v8::Isolate::TryGetCurrent();
}

void ScriptAncestryTracker::WillExecuteScript(
    ExecutionContext& execution_context,
    V8ScriptId script_id,
    const String& script_url,
    LazyStackTrace& stack_trace) {
  running_sync_tasks_++;

  if (script_id.value() <= 0) {
    return;
  }

  // Note: V8 occasionally reports the document's URL instead of an empty string
  // for inline scripts or evals. We check for both to accurately identify them
  // as inline, ensuring they are assigned a synthetic ID and correctly linked
  // to their initiating parent in the compilation graph.
  bool is_inline_script =
      script_url.empty() || script_url == execution_context.Url().GetString();
  RegisterScriptWithUrl(execution_context, script_id, script_url,
                        is_inline_script, stack_trace);

  MaybeSetBottomMostScript(execution_context, script_id);
}

void ScriptAncestryTracker::DidExecuteScript(V8ScriptId script_id) {
  running_sync_tasks_--;

  MaybeResetBottomMostScript();

  if (running_sync_tasks_ == 0) {
    monkey_patch_calls_in_scope_.Clear();
  }
}

void ScriptAncestryTracker::DidRegisterDynamicScript(
    V8ScriptId script_id,
    LazyStackTrace& stack_trace) {
  std::optional<V8ScriptId> marked_script_id;

  // If there was a marked script on the async stack when the script was first
  // written, use that state regardless of what's on the sync stack.
  if (!async_script_stack_.empty() && async_script_stack_.back().has_value()) {
    marked_script_id = async_script_stack_.back();
  } else {
    marked_script_id = GetMarkedScriptInStack(stack_trace, kDomInsertionApis);
  }

  RegisterScript(script_id, marked_script_id);
}

void ScriptAncestryTracker::DidCompileModuleScript(
    ExecutionContext& execution_context,
    V8ScriptId script_id,
    const String& script_url,
    bool is_inline,
    probe::AsyncTaskContext* task_context,
    LazyStackTrace& stack_trace) {
  if (script_id.value() <= 0) {
    return;
  }
  RegisterScriptWithUrl(execution_context, script_id, script_url, is_inline,
                        stack_trace);
  if (task_context && IsMarkedScript(script_id)) {
    task_context->script_ancestry().SetMarkedScript(GetTrackerType(),
                                                    script_id);
  }
}

void ScriptAncestryTracker::WillCallFunction(
    ExecutionContext& execution_context,
    V8ScriptId script_id,
    bool is_nested,
    LazyStackTrace& stack_trace) {
  running_sync_tasks_++;

  // Do not process nested microtasks as that might potentially lead to a
  // slowdown of custom element callbacks.
  if (is_nested || script_id.value() <= 0) {
    return;
  }

  MaybeSetBottomMostScript(execution_context, script_id);
}

void ScriptAncestryTracker::DidCallFunction(V8ScriptId script_id,
                                            bool is_nested) {
  running_sync_tasks_--;

  if (is_nested) {
    return;
  }
  MaybeResetBottomMostScript();

  if (running_sync_tasks_ == 0) {
    monkey_patch_calls_in_scope_.Clear();
  }
}

void ScriptAncestryTracker::DidCreateAsyncTask(
    probe::AsyncTaskContext* task_context,
    LazyStackTrace& stack_trace) {
  DCHECK(task_context);
  if (script_metadata_.empty() && !HasMarkedFrames()) {
    return;
  }

  if (MonkeyPatchableApiSet active_dom_insertion_apis =
          base::Intersection(monitor_->ActiveNativeApis(), kDomInsertionApis);
      !script_metadata_.empty() && !active_dom_insertion_apis.empty()) {
    v8::Isolate* isolate = GetIsolate();
    if (isolate && !isolate->GetCurrentContext().IsEmpty()) {
      // Note: We do this check separately from GetMarkedScriptInStack because
      // we don't want to count it against the 1-call-per-sync-stack budget in
      // case downstream callers want to call GetMarkedScriptInStack.
      if (WasApiCalledByNonAttributedScript(isolate, active_dom_insertion_apis,
                                            stack_trace)) {
        return;
      }
    }
  }

  if (std::optional<V8ScriptId> script_id =
          GetMarkedScriptInStack(stack_trace)) {
    task_context->script_ancestry().SetMarkedScript(GetTrackerType(),
                                                    *script_id);
  }
}

void ScriptAncestryTracker::DidCreateCallback(ScriptAncestryData& ancestry,
                                              LazyStackTrace& stack_trace) {
  if (script_metadata_.empty() && !HasMarkedFrames()) {
    return;
  }

  if (std::optional<V8ScriptId> script_id =
          GetMarkedScriptInStack(stack_trace)) {
    ancestry.SetMarkedScript(GetTrackerType(), *script_id);
  }
}

void ScriptAncestryTracker::DidStartAsyncTask(
    const ScriptAncestryData& ancestry) {
  async_script_stack_.emplace_back(ancestry.GetMarkedScript(GetTrackerType()));
}

void ScriptAncestryTracker::DidFinishAsyncTask() {
  CHECK(!async_script_stack_.empty());
  async_script_stack_.pop_back();
}

void ScriptAncestryTracker::DidCreateFrame(LocalFrame* frame,
                                           LazyStackTrace& stack_trace) {
  if (!frame || frame->IsMainFrame()) {
    return;
  }

  // If the parent frame was created by a marked script, inherit that status.
  if (const Frame* parent = frame->Tree().Parent()) {
    if (const auto* local_parent = DynamicTo<LocalFrame>(parent)) {
      if (ScriptAncestryTracker::IsMarkedFrame(local_parent)) {
        marked_frames_.insert(frame, GetInitiatingScriptId(local_parent));
        return;
      }
    }
  }

  // Note: For initial documents and same-origin frames created synchronously
  // by script (e.g. appendChild or srcdoc), the creating script is on the
  // stack. Cross-origin OOPIFs and remote swaps do not carry initiating V8
  // script state across process boundaries without explicit browser-side IPC
  // propagation.
  std::optional<V8ScriptId> marked_script_id =
      GetMarkedScriptInStack(stack_trace, kDomInsertionApis);
  if (!marked_script_id.has_value()) {
    return;
  }

  marked_frames_.insert(frame, *marked_script_id);
}

void ScriptAncestryTracker::DidSwapFrame(LocalFrame* old_frame,
                                         LocalFrame* new_frame) {
  if (!old_frame || !new_frame) {
    return;
  }
  auto it = marked_frames_.find(old_frame);
  if (it != marked_frames_.end()) {
    V8ScriptId initiating_id = it->value;
    marked_frames_.erase(it);
    marked_frames_.insert(new_frame, initiating_id);
  }
}

bool ScriptAncestryTracker::IsMarkedFrame(const LocalFrame* frame) const {
  if (!frame) {
    return false;
  }
  return marked_frames_.Contains(const_cast<LocalFrame*>(frame));
}

V8ScriptId ScriptAncestryTracker::GetInitiatingScriptId(
    const LocalFrame* frame) const {
  if (!frame) {
    return V8ScriptId();
  }
  auto it = marked_frames_.find(const_cast<LocalFrame*>(frame));
  return it != marked_frames_.end() ? it->value : V8ScriptId();
}

bool ScriptAncestryTracker::IsMarkedExecutionContext(
    ExecutionContext* execution_context) const {
  if (!execution_context) {
    return false;
  }
  // TODO(jkarlin): Do the same check for worker contexts.
  if (auto* window = DynamicTo<LocalDOMWindow>(execution_context)) {
    return IsMarkedFrame(window->GetFrame());
  }
  return false;
}

std::optional<V8ScriptId> ScriptAncestryTracker::GetMarkedScriptInStack(
    LazyStackTrace& stack_trace,
    MonkeyPatchableApiSet ignore_monkey_patches) {
  // If the currently executing context is within a frame created by a marked
  // script (or marked frame), classify the stack as marked and return the
  // creating script's id.
  if (HasMarkedFrames()) {
    if (v8::Isolate* isolate = GetIsolate()) {
      v8::HandleScope handle_scope(isolate);
      v8::Local<v8::Context> v8_context = isolate->GetCurrentContext();
      if (!v8_context.IsEmpty()) {
        if (auto* window =
                DynamicTo<LocalDOMWindow>(ToExecutionContext(v8_context))) {
          if (const LocalFrame* frame = window->GetFrame();
              IsMarkedFrame(frame)) {
            V8ScriptId initiating_id = GetInitiatingScriptId(frame);
            // Return the initiating script ID if present, or an empty
            // V8ScriptId (engaged in std::optional) to classify execution
            // inside a marked frame as marked even without a specific creating
            // script ID.
            return initiating_id.value() > 0 ? initiating_id : V8ScriptId();
          }
        }
      }
    }
  }

  if (script_metadata_.empty()) {
    return std::nullopt;
  }

  // Only honor monkey-patch heuristics for APIs whose native C++ implementation
  // is currently active on the call stack, so a monkey-patched JS wrapper
  // cannot exploit the exemption for unrelated operations (e.g., subresource
  // requests or frame creation) performed outside the native API call.
  ignore_monkey_patches.RetainAll(monitor_->ActiveNativeApis());

  v8::Isolate* isolate = GetIsolate();

  // When `ignore_monkey_patches` is non-empty, we inspect the top five stack
  // frames instead of just the top frame. It allows us to capture publisher
  // monkey patch scenarios (i.e., one or more publisher monkey patches that
  // passively invoke a marked script's intent).
  size_t limit = !ignore_monkey_patches.empty() ? 5 : 1;
  auto stack = stack_trace.GetStack(limit);

  if (stack.empty()) {
    if (!async_script_stack_.empty() &&
        async_script_stack_.back().has_value()) {
      V8ScriptId script_id = *async_script_stack_.back();
      if (IsMarkedScript(script_id)) {
        return script_id;
      }
    }
    return std::nullopt;
  }

  std::optional<V8ScriptId> matched_script;
  int matched_script_index = -1;

  for (size_t i = 0; i < stack.size(); ++i) {
    V8ScriptId script_id(stack[i].id);
    if (script_id.value() <= 0) {
      return std::nullopt;
    }

    if (IsMarkedScript(script_id)) {
      matched_script_index = static_cast<int>(i);
      matched_script = script_id;
      break;
    }
  }

  if (!matched_script.has_value()) {
    // The top scripts on the stack are not marked scripts belonging to this
    // domain.
    //
    // If the top scripts on the stack are non-marked, then we consider the
    // stack to be non-marked related, as publisher script may be running an
    // event callback.
    return std::nullopt;
  }

  if (!ignore_monkey_patches.empty()) {
    PatchedApiFunctionVector patched_apis =
        GetPatchedApiFunctions(isolate, ignore_monkey_patches);
    if (!patched_apis.empty()) {
      MonkeyPatchCallerResult result =
          FindMonkeyPatchCaller(isolate, patched_apis, stack);
      if (result.matched_api.has_value()) {
        if (result.marked_caller_id.has_value()) {
          // The API was invoked by a marked script. Attribute the call to it.
          return result.marked_caller_id;
        }
        // The API was invoked by a non-marked script. Allow this to bypass
        // the marked-script-in-stack check once per synchronous task.
        if (IsFirstMonkeyPatchCall(*result.matched_api)) {
          return std::nullopt;
        }
      }
    }
  }

  // If the API was not found in the stack (e.g., cached patch or exceeds the
  // stack scan limit), fall back to the top stack frame's status.

  // Top script is non-marked.
  if (matched_script_index > 0) {
    return std::nullopt;
  }

  // Top script is marked. Attribute to marked script.
  return matched_script;
}

void ScriptAncestryTracker::Shutdown() {
  marked_frames_.clear();
  script_metadata_.clear();
  async_script_stack_.clear();
  bottom_most_script_depth_ = 0;
  monkey_patch_calls_in_scope_.Clear();
  if (monitor_) {
    monitor_->RemoveObserver(this);
    monitor_ = nullptr;
  }
  local_root_ = nullptr;
}

void ScriptAncestryTracker::Trace(Visitor* visitor) const {
  ScriptInitiationMonitor::Observer::Trace(visitor);
  visitor->Trace(local_root_);
  visitor->Trace(monitor_);
  visitor->Trace(marked_frames_);
}

void ScriptAncestryTracker::RegisterScript(
    V8ScriptId script_id,
    std::optional<V8ScriptId> marked_script_id) {
  DCHECK_NE(v8::Message::kNoScriptIdInfo, script_id.value());
  String script_name = GenerateFakeUrlFromScriptId(script_id);

  v8::Isolate* isolate = GetIsolate();
  v8::HandleScope handle_scope(isolate);
  OnScriptRegistered(CHECK_DEREF(CurrentExecutionContext(isolate)), script_id,
                     script_name, marked_script_id);

  if (IsMarkedScript(script_id) && !GetScriptMetadata(script_id)) {
    v8_inspector::V8DebuggerId debugger_id =
        GetDebuggerIdForCurrentContext(isolate);
    script_metadata_.insert(script_id,
                            ScriptMetadata{debugger_id, script_name});
  }
}

void ScriptAncestryTracker::RegisterScriptWithUrl(
    ExecutionContext& execution_context,
    V8ScriptId script_id,
    const String& script_url,
    bool is_inline_script,
    LazyStackTrace& stack_trace) {
  if (script_id.value() <= 0) {
    return;
  }

  String url =
      is_inline_script ? GenerateFakeUrlFromScriptId(script_id) : script_url;

  std::optional<V8ScriptId> marked_script_id =
      GetMarkedScriptInStack(stack_trace, kDomInsertionApis);

  OnScriptRegistered(execution_context, script_id, url, marked_script_id);

  if (IsMarkedScript(script_id) && !GetScriptMetadata(script_id)) {
    v8_inspector::V8DebuggerId debugger_id =
        GetDebuggerIdForCurrentContext(execution_context.GetIsolate());
    script_metadata_.insert(script_id, ScriptMetadata{debugger_id, url});
  }
}

const ScriptAncestryTracker::ScriptMetadata*
ScriptAncestryTracker::GetScriptMetadata(V8ScriptId script_id) const {
  auto it = script_metadata_.find(script_id);
  return it != script_metadata_.end() ? &it->value : nullptr;
}

bool ScriptAncestryTracker::IsFirstMonkeyPatchCall(MonkeyPatchableApi api) {
  // The heuristic only applies on the first call to an API within a task.
  // Note, running_sync_tasks_ will be 0 when in a promise callback microtask,
  // since we're not monitoring promises we don't apply the allow-once heuristic
  // in that scenario.
  if (running_sync_tasks_ == 0) {
    return true;
  }
  if (monkey_patch_calls_in_scope_.Has(api)) {
    return false;
  }
  monkey_patch_calls_in_scope_.Put(api);
  return true;
}

ScriptAncestryTracker::PatchedApiFunctionVector
ScriptAncestryTracker::GetPatchedApiFunctions(
    v8::Isolate* isolate,
    MonkeyPatchableApiSet apis) const {
  PatchedApiFunctionVector patched_apis;
  for (MonkeyPatchableApi api : apis) {
    MonkeyPatchableApiFunctionInfo api_info =
        GetMonkeyPatchableApiFunctionInfo(isolate, api);
    v8::Local<v8::Function> api_function;
    if (api_info.is_monkey_patched &&
        api_info.function.ToLocal(&api_function)) {
      patched_apis.push_back(PatchedApiFunction{api, api_function});
    }
  }
  return patched_apis;
}

ScriptAncestryTracker::MonkeyPatchCallerResult
ScriptAncestryTracker::FindMonkeyPatchCaller(
    v8::Isolate* isolate,
    base::span<const PatchedApiFunction> patched_apis,
    base::span<const v8::StackTrace::ScriptData> stack) const {
  MonkeyPatchCallerResult result;
  if (stack.size() <= 1 || patched_apis.empty()) {
    return result;
  }

  auto find_matching_api = [&](const v8::Local<v8::Function>& fn)
      -> std::optional<MonkeyPatchableApi> {
    for (const auto& patched : patched_apis) {
      if (IsFunctionAMonkeyPatch(isolate, fn, patched.function)) {
        return patched.api;
      }
    }
    return std::nullopt;
  };

  // Look for the first tracked patched API in the stack, skip past any
  // contiguous chained patched API wrappers, and inspect the true caller.
  for (size_t i = 0; i < stack.size() - 1; ++i) {
    if (std::optional<MonkeyPatchableApi> matched_api =
            find_matching_api(stack[i].function)) {
      size_t caller_index = i + 1;
      while (caller_index < stack.size()) {
        std::optional<MonkeyPatchableApi> outer_api =
            find_matching_api(stack[caller_index].function);
        if (!outer_api.has_value()) {
          break;
        }
        matched_api = *outer_api;
        ++caller_index;
      }
      if (caller_index == stack.size()) {
        return result;
      }
      result.matched_api = matched_api;
      V8ScriptId caller_id(stack[caller_index].id);
      if (caller_id.value() > 0 && IsMarkedScript(caller_id)) {
        result.marked_caller_id = caller_id;
      }
      return result;
    }
  }

  return result;
}

void ScriptAncestryTracker::MaybeSetBottomMostScript(
    ExecutionContext& execution_context,
    V8ScriptId script_id) {
  DCHECK_GT(running_sync_tasks_, 0);
  if (bottom_most_script_depth_ == 0 && IsMarkedScript(script_id)) {
    bottom_most_script_depth_ = running_sync_tasks_;
    OnBottomMostScriptStarted(execution_context);
  }
}

void ScriptAncestryTracker::MaybeResetBottomMostScript() {
  if (bottom_most_script_depth_ > 0 &&
      running_sync_tasks_ < bottom_most_script_depth_) {
    OnBottomMostScriptFinished();
    bottom_most_script_depth_ = 0;
  }
}

bool ScriptAncestryTracker::WasApiCalledByNonAttributedScript(
    v8::Isolate* isolate,
    MonkeyPatchableApiSet apis,
    LazyStackTrace& stack_trace) const {
  PatchedApiFunctionVector patched_apis = GetPatchedApiFunctions(isolate, apis);
  if (patched_apis.empty()) {
    return false;
  }

  auto stack = stack_trace.GetStack(5);
  MonkeyPatchCallerResult result =
      FindMonkeyPatchCaller(isolate, patched_apis, stack);
  return result.matched_api.has_value() && !result.marked_caller_id.has_value();
}

}  // namespace blink
