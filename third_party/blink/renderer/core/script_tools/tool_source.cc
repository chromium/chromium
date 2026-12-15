// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/script_tools/tool_source.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "third_party/blink/renderer/bindings/core/v8/v8_get_tools_options.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_microtasks_scope.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/event_target_names.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/dom_window.h"
#include "third_party/blink/renderer/core/frame/frame.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/script_tools/tool_source_manager.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/hash_set.h"
#include "third_party/blink/renderer/platform/wtf/wtf.h"

namespace blink {

namespace {

// Whether a `ToolSource` in a document with `document_origin` that wants the
// tools of `from_origins` sees the tools of a document with
// `tool_owner_origin`. Matches the browser's filtering for
// `ModelContextHost.GetScriptTools()`.
bool IsToolOwnerRequested(const SecurityOrigin& tool_owner_origin,
                          const SecurityOrigin& document_origin,
                          const OriginList& from_origins) {
  if (tool_owner_origin.IsSameOriginWith(&document_origin)) {
    return true;
  }
  return std::ranges::any_of(
      from_origins, [&](const scoped_refptr<const SecurityOrigin>& origin) {
        return origin->IsSameOriginWith(&tool_owner_origin);
      });
}

// Returns the tools in `exposed_tools` that a `ToolSource` in a document with
// `document_origin` that wants the tools of `from_origins` sees.
Vector<const mojom::blink::ExposedScriptTool*> GetVisibleTools(
    base::span<const mojom::blink::ExposedScriptToolPtr> exposed_tools,
    const SecurityOrigin& document_origin,
    const OriginList& from_origins) {
  Vector<const mojom::blink::ExposedScriptTool*> visible_tools;
  for (const auto& exposed_tool : exposed_tools) {
    if (IsToolOwnerRequested(*exposed_tool->origin, document_origin,
                             from_origins)) {
      visible_tools.push_back(exposed_tool.get());
    }
  }
  return visible_tools;
}

// Whether `visible_tools` and `tools` have the same tools, compared by tool ID.
bool HaveSameTools(
    const Vector<const mojom::blink::ExposedScriptTool*>& visible_tools,
    const FrozenArray<Tool>& tools) {
  if (visible_tools.size() != tools.size()) {
    return false;
  }
  HashSet<ScriptToolToken> tool_ids;
  tool_ids.ReserveCapacityForSize(tools.size());
  for (const Tool* tool : tools) {
    tool_ids.insert(tool->ToolId());
  }
  return std::ranges::all_of(
      visible_tools, [&](const mojom::blink::ExposedScriptTool* exposed_tool) {
        return tool_ids.Contains(exposed_tool->tool->tool_id.value());
      });
}

// Creates the `Tool`s for `visible_tools` in the realm of `script_state`.
FrozenArray<Tool>* CreateTools(
    ScriptState& script_state,
    const Vector<const mojom::blink::ExposedScriptTool*>& visible_tools) {
  HeapVector<Member<Tool>> tools;
  tools.reserve(visible_tools.size());
  ScriptState::Scope scope(&script_state);
  V8DoNotRunMicrotasksScope microtasks_scope(&script_state);
  for (const mojom::blink::ExposedScriptTool* exposed_tool : visible_tools) {
    if (Tool* tool = Tool::TryCreate(script_state, *exposed_tool)) {
      tools.push_back(tool);
    }
  }
  return MakeGarbageCollected<FrozenArray<Tool>>(std::move(tools));
}

}  // namespace

// static
ToolSource* ToolSource::Create(ScriptState* script_state,
                               DOMWindow* source,
                               const GetToolsOptions* options,
                               ExceptionState& exception_state) {
  LocalDOMWindow& window = *LocalDOMWindow::From(script_state);
  Document* document = window.document();
  if (!document || !document->IsActive() || !document->GetFrame()) {
    exception_state.ThrowDOMException(DOMExceptionCode::kInvalidStateError,
                                      "The document is not active.");
    return nullptr;
  }

  Frame* frame = source->GetFrame();
  if (!frame || !frame->GetPage()) {
    exception_state.ThrowDOMException(DOMExceptionCode::kInvalidStateError,
                                      "The source has no browsing context.");
    return nullptr;
  }

  std::optional<OriginList> from_origins =
      ParseScriptToolOriginList(options->fromOrigins());
  if (!from_origins) {
    exception_state.ThrowSecurityError(
        "Only secure origins are allowed in the fromOrigins list.");
    return nullptr;
  }

  AbortSignal* signal = options->hasSignal() ? options->signal() : nullptr;
  ToolSourceManager* manager =
      signal && signal->aborted() ? nullptr : &ToolSourceManager::From(window);
  return MakeGarbageCollected<ToolSource>(PassKey(), script_state, *frame,
                                          std::move(*from_origins), signal,
                                          manager);
}

ToolSource::ToolSource(PassKey,
                       ScriptState* script_state,
                       Frame& frame,
                       OriginList from_origins,
                       AbortSignal* signal,
                       ToolSourceManager* manager)
    : ActiveScriptWrappable<ToolSource>({}),
      ExecutionContextLifecycleObserver(ExecutionContext::From(script_state)),
      creation_index_(NextCreationIndex()),
      script_state_(script_state),
      from_origins_(std::move(from_origins)),
      manager_(manager),
      frame_token_(frame.GetFrameToken()) {
  frame.AddLifecycleObserver(this);
  if (!manager_) {
    tools_ = MakeGarbageCollected<FrozenArray<Tool>>();
    return;
  }
  if (signal) {
    abort_handle_ = signal->AddAlgorithm(
        BindOnce(&ToolSource::StopObserving, WrapWeakPersistent(this)));
  }
  manager_->Observe(*this, *frame_token_);
  // The tools of the frame may already be known, e.g. if another `ToolSource`
  // tracks it.
  // TODO(crbug.com/581478899): Check if GC timing exposure can be avoided
  // here. Whether a `ToolSource` finds cached tools depends on when a
  // previous `ToolSource` is garbage-collected.
  Vector<const mojom::blink::ExposedScriptTool*> visible_tools =
      GetVisibleTools(manager_->GetCurrentTools(*frame_token_),
                      *GetExecutionContext()->GetSecurityOrigin(),
                      from_origins_);
  tools_ = CreateTools(*script_state_, visible_tools);
}

ToolSource::~ToolSource() = default;

DOMWindow* ToolSource::source() const {
  if (!frame_token_) {
    return discarded_source_.Get();
  }
  Frame* frame = Frame::ResolveFrame(*frame_token_);
  return frame ? frame->DomWindow() : nullptr;
}

void ToolSource::MaybeUpdateTools(
    base::span<const mojom::blink::ExposedScriptToolPtr> exposed_tools) {
  CHECK(IsObserving());
  if (!frame_token_ || !script_state_->ContextIsValid()) {
    return;
  }
  Vector<const mojom::blink::ExposedScriptTool*> visible_tools =
      GetVisibleTools(exposed_tools,
                      *GetExecutionContext()->GetSecurityOrigin(),
                      from_origins_);
  if (HaveSameTools(visible_tools, *tools_)) {
    return;
  }
  tools_ = CreateTools(*script_state_, visible_tools);
  DispatchEvent(*Event::Create(event_type_names::kChange));
}

const AtomicString& ToolSource::InterfaceName() const {
  return event_target_names::kToolSource;
}

ExecutionContext* ToolSource::GetExecutionContext() const {
  return ExecutionContextLifecycleObserver::GetExecutionContext();
}

bool ToolSource::HasPendingActivity() const {
  return IsObserving() && HasEventListeners(event_type_names::kChange);
}

void ToolSource::ContextDestroyed() {
  StopObserving();
}

void ToolSource::DidSwapFrame(Frame& old_frame, Frame& new_frame) {
  frame_token_ = new_frame.GetFrameToken();
  if (IsObserving()) {
    manager_->Observe(*this, *frame_token_);
  }
}

void ToolSource::FrameDetached(Frame& frame) {
  frame_token_.reset();
  discarded_source_ = frame.DomWindow();
  // Already stopped observing, so there's nothing to clean up.
  if (!IsObserving()) {
    return;
  }
  // `Frame::LifecycleObserver` callbacks run under a `ScriptForbiddenScope`,
  // and firing `change` can run script, so `StopObserving()` runs in a task.
  ExecutionContext* execution_context = GetExecutionContext();
  if (!execution_context) {
    return;
  }
  // TODO(crbug.com/581478899): Pick the task source once the spec defines one.
  execution_context->GetTaskRunner(TaskType::kMiscPlatformAPI)
      ->PostTask(FROM_HERE, BindOnce(&ToolSource::StopObserving,
                                     WrapWeakPersistent(this)));
}

// static
uint64_t ToolSource::NextCreationIndex() {
  DCHECK(IsMainThread());
  static uint64_t next_creation_index = 0;
  return next_creation_index++;
}

void ToolSource::StopObserving() {
  if (!IsObserving()) {
    return;
  }
  abort_handle_.Clear();
  // This object stays a `Frame::LifecycleObserver`, so that `source` keeps
  // following the source reference.
  manager_->Unobserve(*this);
  manager_ = nullptr;
  if (tools_->empty()) {
    return;
  }
  tools_ = MakeGarbageCollected<FrozenArray<Tool>>();
  // Do not dispatch events while the ExecutionContext is destroyed (which runs
  // under `ScriptForbiddenScope` and possibly `EventDispatchForbiddenScope`).
  ExecutionContext* execution_context = GetExecutionContext();
  if (!execution_context || execution_context->IsContextDestroyed()) {
    return;
  }
  DispatchEvent(*Event::Create(event_type_names::kChange));
}

void ToolSource::Trace(Visitor* visitor) const {
  visitor->Trace(script_state_);
  visitor->Trace(manager_);
  visitor->Trace(abort_handle_);
  visitor->Trace(tools_);
  visitor->Trace(discarded_source_);
  EventTarget::Trace(visitor);
  ExecutionContextLifecycleObserver::Trace(visitor);
  Frame::LifecycleObserver::Trace(visitor);
}

}  // namespace blink
