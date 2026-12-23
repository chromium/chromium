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
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/wtf.h"

namespace blink {

namespace {

// Whether a `ToolSource` in a document with `document_origin` that wants the
// tools of `from_origins` sees the tools of a document with
// `tool_owner_origin`. Matches the browser's filtering for
// `ModelContextHost::GetScriptTools()`.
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
  // The two checks below are about two different documents: the document of
  // the realm that constructs the `ToolSource` must be active, and `source`,
  // which can be any window, must still have a browsing context.
  LocalDOMWindow& window = *LocalDOMWindow::From(script_state);
  Document* document = window.document();
  if (!document || !document->IsActive()) {
    exception_state.ThrowDOMException(DOMExceptionCode::kInvalidStateError,
                                      "The document is not active.");
    return nullptr;
  }
  CHECK(document->GetFrame());

  // A `DOMWindow` loses its frame as soon as the frame starts detaching, so
  // this also rejects a frame in the middle of being detached.
  Frame* frame = source->GetFrame();
  if (!frame) {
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
      tools_(MakeGarbageCollected<FrozenArray<Tool>>()),
      frame_token_(frame.GetFrameToken()) {
  // Follow the source browsing context across frame swaps, so that `source`
  // keeps returning its WindowProxy, whether or not tools are tracked.
  frame.AddLifecycleObserver(this);
  if (!manager_) {
    return;
  }
  if (signal) {
    abort_handle_ = signal->AddAlgorithm(
        BindOnce(&ToolSource::StopObserving, WrapWeakPersistent(this)));
  }
  manager_->Observe(*this, *frame_token_);
  // The manager may already have the tools of the frame, e.g. if another
  // `ToolSource` tracks it. `tools` always starts empty; they're applied from
  // a task, with `change`.
  // TODO(crbug.com/581478899): Pick the task source once the spec defines one.
  GetExecutionContext()
      ->GetTaskRunner(TaskType::kMiscPlatformAPI)
      ->PostTask(FROM_HERE, BindOnce(&ToolSource::UpdateToolsFromManager,
                                     WrapWeakPersistent(this)));
}

ToolSource::~ToolSource() = default;

DOMWindow* ToolSource::source() const {
  // Like `MessageEvent::source()`, this keeps returning the WindowProxy of the
  // source browsing context, including once it's discarded. (`Tool::source()`
  // deliberately differs: it's null once the registering document is no
  // longer active.)
  if (!frame_token_) {
    return discarded_source_.Get();
  }
  // The token is updated synchronously on swaps and reset synchronously on
  // detach, so it always resolves in between.
  Frame* frame = Frame::ResolveFrame(*frame_token_);
  CHECK(frame);
  return frame->DomWindow();
}

void ToolSource::MaybeUpdateTools(
    base::span<const mojom::blink::ExposedScriptToolPtr> exposed_tools) {
  CHECK(IsObserving());
  // Stopping is synchronous, so a tracking `ToolSource` has a frame.
  CHECK(frame_token_);
  if (!script_state_->ContextIsValid()) {
    return;
  }
  Vector<const mojom::blink::ExposedScriptTool*> visible_tools =
      GetVisibleTools(exposed_tools,
                      *GetExecutionContext()->GetSecurityOrigin(),
                      from_origins_);
  std::ranges::sort(
      visible_tools, [](const mojom::blink::ExposedScriptTool* a,
                        const mojom::blink::ExposedScriptTool* b) {
        return CodeUnitCompareLessThan(a->tool->name, b->tool->name);
      });
  FrozenArray<Tool>* tools = CreateTools(*script_state_, visible_tools);
  // Compare the created tools, not `visible_tools`: a tool that can't be
  // created (e.g. whose schema doesn't parse) isn't in `tools_`, and must not
  // make every update look like a change. Both arrays are sorted by name, so
  // the same tools appear in the same order.
  if (std::ranges::equal(*tools, *tools_, {}, &Tool::ToolId, &Tool::ToolId)) {
    return;
  }
  tools_ = tools;
  DispatchEvent(*Event::Create(event_type_names::kChange));
}

void ToolSource::UpdateToolsFromManager() {
  if (!IsObserving()) {
    return;
  }
  // Nothing to do if the manager doesn't have the frame's tools yet: the
  // browser sends them once it tracks the frame, which updates `tools`.
  MaybeUpdateTools(manager_->GetCurrentTools(*frame_token_));
}

const AtomicString& ToolSource::InterfaceName() const {
  return event_target_names::kToolSource;
}

ExecutionContext* ToolSource::GetExecutionContext() const {
  return ExecutionContextLifecycleObserver::GetExecutionContext();
}

bool ToolSource::HasPendingActivity() const {
  // A `ToolSource` with a `change` listener must stay alive as long as the
  // event can still fire: while it tracks its source, and once it stopped,
  // until the `change` queued by `StopObserving()` is dispatched.
  return (IsObserving() || change_dispatch_scheduled_) &&
         HasEventListeners(event_type_names::kChange);
}

void ToolSource::ContextDestroyed() {
  StopObserving();
}

void ToolSource::DidSwapFrame(Frame& old_frame, Frame& new_frame) {
  // This object follows exactly one browsing context, so `old_frame` can only
  // be the frame whose token it holds.
  CHECK_EQ(old_frame.GetFrameToken(), *frame_token_);
  frame_token_ = new_frame.GetFrameToken();
  if (IsObserving()) {
    manager_->Observe(*this, *frame_token_);
  }
}

void ToolSource::FrameDetached(Frame& frame) {
  CHECK_EQ(frame.GetFrameToken(), *frame_token_);
  frame_token_.reset();
  // Keep the last window of the discarded browsing context, so that `source`
  // can still return its WindowProxy. `Tool::source()` deliberately behaves
  // differently; see the comment there.
  discarded_source_ = frame.DomWindow();
  // `frame` is normally the source, in another browsing context. If it's this
  // document's own frame, `ContextDestroyed()` already ran earlier in this
  // same `Frame::Detach()` and stopped observing, so this does nothing.
  // Either way, `Frame::LifecycleObserver` callbacks can't run script;
  // `StopObserving()` queues the `change` event.
  StopObserving();
}

// static
uint64_t ToolSource::NextCreationIndex() {
  DCHECK(IsMainThread());
  static uint64_t next_creation_index = 0;
  return next_creation_index++;
}

void ToolSource::StopObserving() {
  // Stopping can be triggered more than once: by `signal`, by the discard of
  // the source browsing context, and by the destruction of this document's
  // context, in any order. Only the first one does anything.
  if (!IsObserving()) {
    return;
  }
  abort_handle_.Clear();
  // This object stays a `Frame::LifecycleObserver`, so that `source` keeps
  // following the source browsing context. So `DidSwapFrame()` and
  // `FrameDetached()` keep running, even once this document's context is
  // gone (for a `ToolSource` that another realm still references); all they
  // do then is keep `frame_token_` and `discarded_source_` current.
  manager_->Unobserve(*this);
  manager_ = nullptr;
  if (tools_->empty()) {
    return;
  }
  tools_ = MakeGarbageCollected<FrozenArray<Tool>>();
  // `tools` changes synchronously, but `change` is dispatched from a task:
  // this can run where script can't (`Frame::LifecycleObserver` callbacks,
  // `ContextDestroyed()`), and inside `signal`'s abort algorithms, which
  // shouldn't run script either.
  ExecutionContext* execution_context = GetExecutionContext();
  if (!execution_context || execution_context->IsContextDestroyed()) {
    return;
  }
  change_dispatch_scheduled_ = true;
  // TODO(crbug.com/581478899): Pick the task source once the spec defines one.
  execution_context->GetTaskRunner(TaskType::kMiscPlatformAPI)
      ->PostTask(FROM_HERE, BindOnce(&ToolSource::DispatchChangeEvent,
                                     WrapPersistent(this)));
}

void ToolSource::DispatchChangeEvent() {
  change_dispatch_scheduled_ = false;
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
