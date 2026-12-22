// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_INSPECTOR_SANDBOX_WORLD_CONTEXT_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_INSPECTOR_SANDBOX_WORLD_CONTEXT_H_

#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/execution_context/execution_context_lifecycle_observer.h"
#include "third_party/blink/renderer/platform/bindings/trace_wrapper_v8_reference.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_map.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/wtf/forward.h"
#include "v8/include/v8-forward.h"

namespace blink {

class DOMWrapperWorld;
class LocalDOMWindow;
class LocalFrame;
class Node;
class SandboxWorldNode;
class SandboxWorldObjectMirror;
class ScriptState;

// Owns one sandbox world of a LocalDOMWindow. This is a prototype. A DevTools
// protocol client creates a sandbox world with Page.createIsolatedWorld and
// `sandboxWorld: true`. No other code creates a sandbox world.
//
// A script in a sandbox world can read the DOM of the main world through
// SandboxWorldNode objects. The script cannot change the DOM, cannot run main
// world script, and cannot get a different Blink object.
//
// SandboxWorldNode members do not run main world script and do not change the
// DOM. Each new member must keep these two properties.
//
// The world has no network access. It has no Web API, dynamic import()
// rejects, and `WebAssembly` is absent. Each new global and each new
// SandboxWorldNode member must keep this property.
//
// Two central rules enforce the boundary:
// - DOMDataStore::Set() fails a CHECK for a wrapper type other than
//   SandboxWorldNode in this world. Each path that associates a wrapper in a
//   non-main world writes to this store. V8DOMWrapper::CreateWrapper() has
//   the same CHECK, which fails earlier on the common path.
// - WindowProxyManager never creates a WindowProxy for this world.
//
// The v8::Context of the world has a plain global object with a kNonMasking
// named property interceptor backed by SandboxWorldObjectMirror. The global
// object exposes the ECMAScript built-ins, `document` (a read-only
// SandboxWorldNode view of the window's Document), `window` and `self` aliases
// (`window === self === globalThis`), and read-only mirrored main-world own
// data globals (with sandbox-local shadow-on-write). Blink WebIDL interfaces
// (such as Window, Node, fetch, and XMLHttpRequest) remain absent.
//
// A WindowProxy does not own the context. This object owns the context and
// disposes of the context when the window is destroyed. Script of a destroyed
// world can still run, for example in a promise reaction. After destruction,
// `document`, `window`, `self`, unresolved globals, and each SandboxWorldNode
// member throw a TypeError.
class CORE_EXPORT SandboxWorldContext final
    : public GarbageCollected<SandboxWorldContext>,
      public ExecutionContextLifecycleObserver {
 public:
  // Creates a new world and a new context for the current window of `frame`.
  // Reports the context to the inspector. Returns nullptr on failure.
  static SandboxWorldContext* Create(LocalFrame& frame,
                                     const String& world_name);

  // Returns the SandboxWorldContext that owns `script_state`, or nullptr.
  static SandboxWorldContext* From(ScriptState* script_state);

  // Returns the valid ScriptState of the sandbox world `world` in `window`, or
  // nullptr.
  static ScriptState* ScriptStateForWorld(LocalDOMWindow& window,
                                          const DOMWrapperWorld& world);

  SandboxWorldContext(LocalDOMWindow&, ScriptState*);

  ScriptState* GetScriptState() const { return script_state_.Get(); }

  // Returns false after ContextDestroyed().
  bool IsAlive() const { return script_state_ != nullptr; }

  // The message of the TypeError that `document` and each SandboxWorldNode
  // member throw after ContextDestroyed().
  static const char kDestroyedWorldMessage[];

  // Returns the read-only view of `node`. Returns the same view for the same
  // node while the view is alive. Returns nullptr for nullptr.
  SandboxWorldNode* Wrap(Node* node);

  // Returns the read-only view of the current Document of the window.
  SandboxWorldNode* WrapDocument();

  // Creates a fresh frozen plain object snapshot of the owning window's current
  // URL with standard Location read-only properties (each call returns a new
  // object, so `location !== location`). Must be called while IsAlive() is true
  // and DomWindow() is non-null. `script_state` must be non-null and is not
  // retained.
  v8::MaybeLocal<v8::Object> CreateLocationObject(
      ScriptState* script_state) const;

  // Returns the main-world v8::Context of the owning window if it has already
  // been initialized, or an empty handle otherwise. Never initializes a new
  // main-world context.
  v8::Local<v8::Context> GetMainWorldContextIfInitialized() const;

  // Returns the single-sink SandboxWorldObjectMirror for this world.
  SandboxWorldObjectMirror* ObjectMirror() { return object_mirror_.Get(); }

  // ExecutionContextLifecycleObserver:
  void ContextDestroyed() override;

  void Trace(Visitor*) const override;

 private:
  Member<ScriptState> script_state_;
  // ScriptState holds the context weakly. This reference keeps the context
  // alive.
  TraceWrapperV8Reference<v8::Context> context_;
  Member<SandboxWorldObjectMirror> object_mirror_;
  HeapHashMap<WeakMember<Node>, WeakMember<SandboxWorldNode>> nodes_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_INSPECTOR_SANDBOX_WORLD_CONTEXT_H_
