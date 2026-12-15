// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_TOOL_SOURCE_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_TOOL_SOURCE_H_

#include <optional>

#include "base/containers/span.h"
#include "base/types/pass_key.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/content_extraction/script_tools.mojom-blink.h"
#include "third_party/blink/renderer/bindings/core/v8/active_script_wrappable.h"
#include "third_party/blink/renderer/bindings/core/v8/frozen_array.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/dom/abort_signal.h"
#include "third_party/blink/renderer/core/dom/events/event_target.h"
#include "third_party/blink/renderer/core/execution_context/execution_context_lifecycle_observer.h"
#include "third_party/blink/renderer/core/frame/frame.h"
#include "third_party/blink/renderer/core/script_tools/tool.h"
#include "third_party/blink/renderer/core/script_tools/utils.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

class DOMWindow;
class ExceptionState;
class GetToolsOptions;
class ScriptState;
class ToolSourceManager;

// Implements the `ToolSource` Web IDL interface (see `tool_source.idl`).
//
// The source is a browsing context, identified by the `FrameToken` of its
// current `Frame` in this process, which is also how the browser identifies it.
// The browsing context's JavaScript `WindowProxy` stays the same across
// navigations, but the `Frame` behind it can change (e.g. `LocalFrame` <->
// `RemoteFrame`); this object follows these swaps as a
// `Frame::LifecycleObserver` to keep the token current, and resolves `source`
// from it.
//
// The object stops tracking the source browsing context in the following
// cases: the options `signal` is aborted, the source browsing context is
// discarded, or the execution context the `ToolSource` object is associated
// with is destroyed. In each case `tools_` becomes empty and a `change` event
// is dispatched if `tools_` wasn't empty (unless the execution context is
// destroyed, or `signal` was already aborted when constructed). Each
// `ToolSource` has a `ToolSourceManager` associated with the `LocalDOMWindow`
// of its relevant realm. The `ToolSourceManager` observes the tools of the
// source frame's token to update `tools_`.
class CORE_EXPORT ToolSource final : public EventTarget,
                                     public ActiveScriptWrappable<ToolSource>,
                                     public ExecutionContextLifecycleObserver,
                                     public Frame::LifecycleObserver {
  DEFINE_WRAPPERTYPEINFO();

 public:
  using PassKey = base::PassKey<ToolSource>;

  static ToolSource* Create(ScriptState* script_state,
                            DOMWindow* source,
                            const GetToolsOptions* options,
                            ExceptionState& exception_state);

  // Use `Create()`. Starts tracking `frame`, whose browsing context is the
  // source, with `manager`, unless `manager` is null (e.g. because `signal`
  // was already aborted).
  ToolSource(PassKey,
             ScriptState* script_state,
             Frame& frame,
             OriginList from_origins,
             AbortSignal* signal,
             ToolSourceManager* manager);
  ~ToolSource() override;

  // Web-exposed attributes.
  DOMWindow* source() const;
  const FrozenArray<Tool>& tools() const { return *tools_; }
  DEFINE_ATTRIBUTE_EVENT_LISTENER(change, kChange)

  // Called by `ToolSourceManager` with all the tools that the current document
  // in `source()` has exposed to this document's origin.
  void MaybeUpdateTools(
      base::span<const mojom::blink::ExposedScriptToolPtr> exposed_tools);

  uint64_t CreationIndex() const { return creation_index_; }

  // EventTarget (public for ActiveScriptWrappable):
  ExecutionContext* GetExecutionContext() const override;

  void Trace(Visitor* visitor) const override;

 private:
  static uint64_t NextCreationIndex();

  // EventTarget:
  const AtomicString& InterfaceName() const override;

  // ActiveScriptWrappable:
  bool HasPendingActivity() const override;

  // ExecutionContextLifecycleObserver:
  void ContextDestroyed() override;

  // Frame::LifecycleObserver:
  void DidSwapFrame(Frame& old_frame, Frame& new_frame) override;
  void FrameDetached(Frame& frame) override;

  bool IsObserving() const { return manager_ != nullptr; }
  void StopObserving();

  const uint64_t creation_index_;
  // The realm this object was created in, in which its `Tool`s are created.
  const Member<ScriptState> script_state_;
  const OriginList from_origins_;
  // The manager of the `LocalDOMWindow` of this object's relevant realm while
  // it's tracking. Null afterwards (or from the start if already aborted).
  Member<ToolSourceManager> manager_;
  Member<AbortSignal::AlgorithmHandle> abort_handle_;
  Member<FrozenArray<Tool>> tools_;
  // The token of the source browsing context's current Frame, or nullopt once
  // the browsing context is discarded.
  std::optional<FrameToken> frame_token_;
  // The window of the source browsing context once it was discarded, when it
  // can no longer be resolved from a token.
  Member<DOMWindow> discarded_source_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_TOOL_SOURCE_H_
