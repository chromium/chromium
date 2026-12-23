// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_TOOL_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_TOOL_H_

#include "base/memory/scoped_refptr.h"
#include "base/types/pass_key.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/content_extraction/script_tools.mojom-blink.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/execution_context/execution_context_lifecycle_observer.h"
#include "third_party/blink/renderer/platform/bindings/script_wrappable.h"
#include "third_party/blink/renderer/platform/bindings/trace_wrapper_v8_reference.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {

class DOMWindow;
class ExecutionContext;
class ScriptObject;
class ScriptState;
class ScriptValue;
class SecurityOrigin;
class ToolExecuteOptions;

// The web-exposed representation of a tool registered via WebMCP.
//
// A `Tool` is an immutable snapshot: it holds a copy of the
// `mojom::blink::ScriptTool` as it existed when it is provided to script, and
// nothing mutates it afterwards.
//
// Critically, a `Tool` carries the non-web-exposed `tool_id` of the tool it
// describes. `Tool.execute()` and `ModelContext.executeTool()` route on that
// identifier rather than on the tool's name, so a caller holding a `Tool` for a
// tool that has since been unregistered will fail to execute, instead of
// silently executing a *different* tool that happens to have since been
// registered under the same name.
class CORE_EXPORT Tool final : public ScriptWrappable,
                               public ExecutionContextClient {
  DEFINE_WRAPPERTYPEINFO();

 public:
  using PassKey = base::PassKey<Tool>;

  // Creates a `Tool` for `exposed_tool` in `script_state`'s realm, which must
  // be valid and entered. `execute()` executes the tool on behalf of that
  // realm's document. Returns null on failure: if `exposed_tool`'s frame no
  // longer exists, or its schemas can't be parsed.
  static Tool* TryCreate(ScriptState& script_state,
                         const mojom::blink::ExposedScriptTool& exposed_tool);

  // `context` is the execution context of the realm the `Tool` is exposed to
  // (its relevant global object). `source` is the (non-null) window of the
  // document that registered the tool, and `origin` is that document's origin;
  // `script_tool` is a snapshot of the tool's state. `input_schema` and
  // `output_schema` are the `input_schema` and `output_schema` of
  // `script_tool`'s natural language properties already parsed into script
  // values, and are each empty iff the corresponding member is null or absent.
  Tool(PassKey,
       ExecutionContext* context,
       DOMWindow* source,
       scoped_refptr<const SecurityOrigin> origin,
       mojom::blink::ScriptToolPtr script_tool,
       const ScriptValue& input_schema,
       const ScriptValue& output_schema);
  ~Tool() override;

  // Not web-exposed. The stable identity of the underlying registered tool.
  const ScriptToolToken& ToolId() const {
    return script_tool_->tool_id.value();
  }
  const scoped_refptr<const SecurityOrigin>& GetSecurityOrigin() const {
    return origin_;
  }
  bool HasNaturalLanguageProperties() const {
    return !!script_tool_->natural_language_properties;
  }

  // Web-exposed attributes. See `tool.idl`.
  const String& name() const;
  const String& description() const;
  // Returns a null `String` if the tool was registered without a title, which
  // the bindings expose to script as the empty string.
  const String& title() const;
  // Null once the registering window is no longer its frame's current window,
  // i.e., once the registering frame has navigated to a new window or been
  // removed. See `source_`.
  DOMWindow* source() const;
  String origin() const;
  // These return null if the tool was registered without the corresponding
  // member.
  ScriptObject inputSchema(ScriptState* script_state) const;
  ScriptObject outputSchema(ScriptState* script_state) const;
  ScriptObject annotations(ScriptState* script_state) const;
  // `input_object` is empty when the argument was omitted or explicitly
  // `undefined`. `options` is null when the argument was omitted.
  ScriptPromise<IDLAny> execute(ScriptState* script_state,
                                ScriptObject input_object = ScriptObject(),
                                const ToolExecuteOptions* options = nullptr);

  // The `[CachedAttribute]` invalidation predicate for `inputSchema`,
  // `outputSchema`, and `annotations`. `this` is an immutable snapshot, so the
  // cached V8 values are never stale.
  bool IsSnapshotDirty() const { return false; }

  void Trace(Visitor* visitor) const override;

 private:
  // The window of the document that registered this tool.
  //
  // This is weak so that a retained `Tool` doesn't keep that window (and, for a
  // same-process window, its `Document`) alive after the registering frame
  // navigates away or is removed. See the documentation above the `source()`
  // getter for more.
  //
  // While our usage of `WeakMember` would normally make garbage collection
  // timing observable if we just returned `source_` from `source()`, that
  // getter instead explicitly returns null as soon as `source_` is disconnected
  // from its frame. If we unconditionally returned `source_`, then after the
  // registering frame is removed, there would be a gap between frame
  // disconnection and garbage collection where script would observe a
  // non-null, detached `WindowProxy` (the window keeps its wrapper), which
  // makes the value that script sees non-deterministic. (After a navigation,
  // the old window's wrapper is cleared, so script would see null either way.)
  //
  // TODO(crbug.com/587729363): When a registering frame that lives in another
  // process navigates within that process (remote => remote, from this
  // renderer's perspective), `source_` remains the same `RemoteDOMWindow`,
  // backing both documents. So `source()` keeps returning the same object,
  // exposed to script as the same `WindowProxy`, which now points to the *new*
  // remote document, instead of null, despite the spec calling for null in this
  // case.
  WeakMember<DOMWindow> source_;
  const scoped_refptr<const SecurityOrigin> origin_;
  mojom::blink::ScriptToolPtr script_tool_;
  TraceWrapperV8Reference<v8::Value> input_schema_;
  TraceWrapperV8Reference<v8::Value> output_schema_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_TOOL_H_
