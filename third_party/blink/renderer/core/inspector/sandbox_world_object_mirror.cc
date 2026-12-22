// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/inspector/sandbox_world_object_mirror.h"

#include <cstdint>
#include <limits>

#include "base/check.h"
#include "base/functional/function_ref.h"
#include "third_party/blink/renderer/bindings/core/v8/script_value.h"
#include "third_party/blink/renderer/bindings/core/v8/to_v8_traits.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_node.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_sandbox_world_node.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_url.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_url_search_params.h"
#include "third_party/blink/renderer/core/css/css_computed_style_declaration.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/inspector/sandbox_world_context.h"
#include "third_party/blink/renderer/core/inspector/sandbox_world_node.h"
#include "third_party/blink/renderer/core/inspector/sandbox_world_object_mirror_util.h"
// Required for V8URL::ToWrappable() and V8URLSearchParams::ToWrappable() to
// see URL and URLSearchParams inheriting from ScriptWrappable.
#include "third_party/blink/renderer/core/url/url.h"
#include "third_party/blink/renderer/core/url/url_search_params.h"
#include "third_party/blink/renderer/platform/bindings/dom_data_store.h"
#include "third_party/blink/renderer/platform/bindings/dom_wrapper_world.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/bindings/v8_dom_wrapper.h"
#include "third_party/blink/renderer/platform/bindings/v8_throw_exception.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/text/string_view.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "v8/include/v8-array-buffer.h"
#include "v8/include/v8-container.h"
#include "v8/include/v8-date.h"
#include "v8/include/v8-exception.h"
#include "v8/include/v8-function.h"
#include "v8/include/v8-message.h"
#include "v8/include/v8-microtask-queue.h"
#include "v8/include/v8-object.h"
#include "v8/include/v8-primitive.h"
#include "v8/include/v8-proxy.h"
#include "v8/include/v8-regexp.h"
#include "v8/include/v8-template.h"
#include "v8/include/v8-typed-array.h"

namespace blink {

using blink::sandbox_world_object_mirror_internal::
    HandleBuiltinGetOwnPropertyDescriptorTrap;
using blink::sandbox_world_object_mirror_internal::HandleBuiltinHasTrap;
using blink::sandbox_world_object_mirror_internal::HandleBuiltinOwnKeysTrap;
using blink::sandbox_world_object_mirror_internal::HandleBuiltinStringGetTrap;
using blink::sandbox_world_object_mirror_internal::HandleBuiltinSymbolGetTrap;
using blink::sandbox_world_object_mirror_internal::
    HandleComputedStyleGetOwnPropertyDescriptorTrap;
using blink::sandbox_world_object_mirror_internal::HandleComputedStyleGetTrap;
using blink::sandbox_world_object_mirror_internal::HandleComputedStyleHasTrap;
using blink::sandbox_world_object_mirror_internal::
    HandleComputedStyleOwnKeysTrap;
using blink::sandbox_world_object_mirror_internal::IsBuiltinBinaryBufferOrView;
using blink::sandbox_world_object_mirror_internal::IsDestroyedOrMissingMirror;
using blink::sandbox_world_object_mirror_internal::kCellInternalFieldCount;
using blink::sandbox_world_object_mirror_internal::kCellKindIndex;
using blink::sandbox_world_object_mirror_internal::kCellMethodsIndex;
using blink::sandbox_world_object_mirror_internal::kCellTargetIndex;
using blink::sandbox_world_object_mirror_internal::NewSandboxTypedArrayMatching;
using blink::sandbox_world_object_mirror_internal::SetDescriptor;
using blink::sandbox_world_object_mirror_internal::TargetKind;
using blink::sandbox_world_object_mirror_internal::UnpackCell;

namespace {

// Periodically sweep dead phantom entries and empty buckets from
// `object_buckets_` so GC'd objects do not accumulate dead buckets across
// distinct identity hashes.
constexpr uint32_t kSweepInterval = 256;

struct MirrorEntry final : public GarbageCollected<MirrorEntry> {
  ScopedPersistent<v8::Object> target;
  ScopedPersistent<v8::Object> cell;
  ScopedPersistent<v8::Proxy> proxy;

  void ClearHandles() {
    target.Clear();
    cell.Clear();
    proxy.Clear();
  }

  void Trace(Visitor* visitor) const {}
};

// Rethrows execution termination and stack-overflow RangeError caught by an
// internal v8::TryCatch instead of swallowing them. Returns true if rethrown.
bool RethrowIfFatalOrStackOverflow(v8::Isolate* isolate,
                                   v8::TryCatch& try_catch) {
  if (!try_catch.HasCaught()) {
    return false;
  }
  if (try_catch.HasTerminated() || isolate->IsExecutionTerminating()) {
    try_catch.ReThrow();
    return true;
  }
  v8::Local<v8::Value> exception = try_catch.Exception();
  if (!exception.IsEmpty() && exception->IsObject() &&
      exception->IsNativeError()) {
    v8::Local<v8::String> ctor_name =
        exception.As<v8::Object>()->GetConstructorName();
    if (!ctor_name.IsEmpty() &&
        ToCoreString(isolate, ctor_name) == "RangeError") {
      try_catch.ReThrow();
      return true;
    }
  }
  return false;
}

// Normalize identity hashes so they never collide with WTF::HashMap's empty
// (0) or deleted (UINT32_MAX) sentinel keys.
uint32_t NormalizeBucketKey(int identity_hash) {
  uint32_t key = static_cast<uint32_t>(identity_hash);
  if (key == 0 || key == std::numeric_limits<uint32_t>::max()) {
    return 1;
  }
  return key;
}

struct TrapContext {
  STACK_ALLOCATED();

 public:
  v8::Isolate* isolate = nullptr;
  ScriptState* state = nullptr;
  SandboxWorldObjectMirror* mirror = nullptr;
  v8::Local<v8::Context> ctx;
  v8::Local<v8::Context> main_context;
  v8::Local<v8::Object> proxy_target;
  v8::Local<v8::Value> cell_val;
  v8::Local<v8::Object> main_target;
  TargetKind kind = TargetKind::kOpaque;
};

// Resolves the sandbox world, internal cell, target object, and main-world
// context for a Proxy trap. Returns false if the world is destroyed (exception
// already thrown, `out_destroyed` is true) or if the target is missing,
// opaque, or has no initialized main-world context (`out_destroyed` is false).
// Exception: `TargetKind::kComputedStyle` proxies are backed directly by a
// Blink CSSComputedStyleDeclaration rather than a main-world JS object, so
// they return true without requiring an initialized main-world context.
bool ResolveTrapContext(const v8::FunctionCallbackInfo<v8::Value>& info,
                        int min_args,
                        TrapContext& out,
                        bool& out_destroyed) {
  out_destroyed = false;
  if (IsDestroyedOrMissingMirror(info, out.state, out.mirror)) {
    out_destroyed = true;
    return false;
  }
  out.isolate = info.GetIsolate();
  out.ctx = out.state->GetContext();
  if (info.Length() < min_args || !info[0]->IsObject()) {
    return false;
  }
  out.proxy_target = info[0].As<v8::Object>();
  out.cell_val = out.mirror->GetCellFromProxyTarget(out.isolate, out.ctx,
                                                    out.proxy_target);
  if (!UnpackCell(out.cell_val, out.main_target, out.kind) ||
      out.kind == TargetKind::kOpaque) {
    return false;
  }
  // Computed-style proxies read directly from a Blink
  // CSSComputedStyleDeclaration and do not depend on a main-world V8 context.
  if (out.kind == TargetKind::kComputedStyle) {
    return true;
  }
  out.main_context = out.mirror->Context()->GetMainWorldContextIfInitialized();
  return !out.main_context.IsEmpty();
}

// Returns true and throws the destroyed-world TypeError when the sandbox world
// or its mirror is gone. Returns false and populates `out_state` and
// `out_mirror` when the world is alive.
template <typename T>
bool IsDestroyedOrMissingMirrorProp(const v8::PropertyCallbackInfo<T>& info,
                                    ScriptState*& out_state,
                                    SandboxWorldObjectMirror*& out_mirror) {
  v8::Isolate* isolate = info.GetIsolate();
  v8::Local<v8::Context> holder_context;
  if (!info.Holder()->GetCreationContext(isolate).ToLocal(&holder_context)) {
    V8ThrowException::ThrowTypeError(
        isolate, SandboxWorldContext::kDestroyedWorldMessage);
    return true;
  }
  out_state = ScriptState::From(isolate, holder_context);
  SandboxWorldContext* context =
      out_state ? SandboxWorldContext::From(out_state) : nullptr;
  SandboxWorldObjectMirror* mirror =
      context ? context->ObjectMirror() : nullptr;
  if (!context || !context->IsAlive() || !mirror) {
    V8ThrowException::ThrowTypeError(
        isolate, SandboxWorldContext::kDestroyedWorldMessage);
    return true;
  }
  out_mirror = mirror;
  return false;
}

// Unwraps nested main-world JS Proxy objects via non-executing
// v8::Proxy::GetTarget() (zero JS execution, zero Proxy trap invocations) with
// a strict depth bound and creation-context check. Returns false if any proxy
// in the chain is revoked, exceeds the nesting limit, has a non-object target,
// or resolves outside `main_context`.
bool UnwrapMainWorldProxy(v8::Isolate* isolate,
                          v8::Local<v8::Context> main_context,
                          v8::Local<v8::Object> maybe_proxy,
                          v8::Local<v8::Object>& out_target) {
  if (maybe_proxy.IsEmpty() || main_context.IsEmpty()) {
    return false;
  }
  // Cap nested JS Proxy unwrapping depth so deeply nested proxy chains fail
  // closed without unbounded work.
  static constexpr int kMaxProxyUnwrapDepth = 16;
  v8::Local<v8::Object> current = maybe_proxy;
  int depth = 0;
  while (current->IsProxy()) {
    if (depth >= kMaxProxyUnwrapDepth) {
      return false;
    }
    auto proxy = current.As<v8::Proxy>();
    if (proxy->IsRevoked()) {
      return false;
    }
    v8::Local<v8::Value> target = proxy->GetTarget();
    if (target.IsEmpty() || !target->IsObject()) {
      return false;
    }
    current = target.As<v8::Object>();
    ++depth;
  }
  // Enforce main-context ownership here so callers that bypass
  // WrapObjectAsProxy (such as the Node branch in MirrorValue) also fail
  // closed on cross-realm proxy targets.
  v8::Local<v8::Context> creation_context;
  if (!current->GetCreationContext(isolate).ToLocal(&creation_context) ||
      creation_context != main_context) {
    return false;
  }
  out_target = current;
  return true;
}

// Filters out Blink WebIDL globals (constructors, methods, namespaces, and
// non-Node wrappers) when exposing own data properties on `window`. Returns
// true if `value` may be exposed; returns false when `value` is filtered out or
// when a fatal/stack-overflow exception is rethrown into `isolate` (in which
// case `*out_had_exception` is set to true when non-null; it is otherwise left
// unchanged).
bool IsAllowedMainWorldGlobalValue(v8::Isolate* isolate,
                                   v8::Local<v8::Context> main_context,
                                   v8::Local<v8::Value> value,
                                   LocalDOMWindow* owning_window,
                                   bool* out_had_exception = nullptr) {
  if (value.IsEmpty() || value->IsPrimitive()) {
    return true;
  }
  if (!value->IsObject()) {
    return false;
  }
  auto obj = value.As<v8::Object>();
  if (obj->IsProxy()) {
    v8::Local<v8::Object> unwrapped;
    if (!UnwrapMainWorldProxy(isolate, main_context, obj, unwrapped)) {
      // Fail closed on revoked, cross-realm, or over-depth proxy chains on
      // `window` so proxied forbidden APIs remain hidden.
      return false;
    }
    obj = unwrapped;
  }
  if (obj->IsFunction()) {
    v8::Local<v8::Context> creation_context;
    if (!obj->GetCreationContext(isolate).ToLocal(&creation_context) ||
        creation_context != main_context) {
      return false;
    }
    // Reject native C++ FunctionTemplate callbacks (fetch, XMLHttpRequest,
    // Node, setTimeout, postMessage, URL constructor, etc.), which have no JS
    // script ID.
    return obj.As<v8::Function>()->ScriptId() != v8::Message::kNoScriptIdInfo;
  }
  if (Node* node = V8Node::ToWrappable(isolate, obj)) {
    return owning_window && node->GetDocument().domWindow() == owning_window;
  }
  v8::Local<v8::Context> creation_context;
  if (!obj->GetCreationContext(isolate).ToLocal(&creation_context) ||
      creation_context != main_context) {
    return false;
  }
  // Allow Blink URL wrappers and standard ECMAScript binary buffers/views
  // (including Blink-backed ArrayBuffer/TypedArray instances such as
  // TextEncoder().encode()), which inherit from V8's
  // JSAPIObjectWithEmbedderSlots (causing IsApiWrapper() to return true) and
  // expose only read-only access in the mirror.
  if (V8URL::ToWrappable(isolate, obj) ||
      V8URLSearchParams::ToWrappable(isolate, obj) ||
      IsBuiltinBinaryBufferOrView(obj)) {
    return true;
  }
  // Reject Blink ScriptWrappable, gin::Wrappable (CppHeap), module namespace
  // objects, and any other V8 API wrapper objects.
  if (V8DOMWrapper::IsWrapper(isolate, obj) || obj->IsApiWrapper() ||
      obj->InternalFieldCount() > 0 || obj->IsModuleNamespaceObject()) {
    return false;
  }
  // Reject WebIDL namespace objects (such as CSS, WebAssembly, GPU* constants),
  // which define a ReadOnly own Symbol.toStringTag property. Note: this
  // fail-closed heuristic also hides frozen plain objects that define an own
  // Symbol.toStringTag property, because Blink does not tag WebIDL namespace
  // objects with an embedder internal field.
  v8::TryCatch try_catch(isolate);
  v8::MicrotasksScope microtasks_scope(
      main_context, v8::MicrotasksScope::kDoNotRunMicrotasks);
  v8::Local<v8::Symbol> tag_sym = v8::Symbol::GetToStringTag(isolate);
  bool has_tag = false;
  if (!obj->HasRealNamedProperty(main_context, tag_sym).To(&has_tag)) {
    if (RethrowIfFatalOrStackOverflow(isolate, try_catch) &&
        out_had_exception) {
      *out_had_exception = true;
    }
    return false;
  }
  if (has_tag) {
    v8::PropertyAttribute attrs = v8::None;
    if (!obj->GetRealNamedPropertyAttributes(main_context, tag_sym)
             .To(&attrs)) {
      if (RethrowIfFatalOrStackOverflow(isolate, try_catch) &&
          out_had_exception) {
        *out_had_exception = true;
      }
      return false;
    }
    if (attrs & v8::ReadOnly) {
      return false;
    }
  }
  return true;
}

// --- v8::Proxy trap callbacks backed by SandboxWorldObjectMirror ---

// Returns the sandbox prototype object to fall back to for property lookups
// (`get` and `has`) that miss own data properties. For allow-listed built-in
// kinds (Map, Set, Date, RegExp, ArrayBuffer, TypedArray, DataView), skip the
// built-in prototype(s) and fall back only to Object.prototype so unsupported
// or mutator prototype methods stay hidden consistently across `get` and `has`.
v8::Local<v8::Object> GetFallbackPrototypeObject(
    v8::Local<v8::Object> proxy_target,
    TargetKind kind) {
  int hops;
  switch (kind) {
    case TargetKind::kMap:
    case TargetKind::kSet:
    case TargetKind::kDate:
    case TargetKind::kRegExp:
    case TargetKind::kArrayBuffer:
    case TargetKind::kDataView:
      hops = 2;
      break;
    case TargetKind::kTypedArray:
      // TypedArray instances inherit through <Type>.prototype ->
      // %TypedArray%.prototype -> Object.prototype.
      hops = 3;
      break;
    case TargetKind::kObject:
    case TargetKind::kArray:
    case TargetKind::kFunction:
    case TargetKind::kOpaque:
    case TargetKind::kError:
    case TargetKind::kUrl:
    case TargetKind::kUrlSearchParams:
    case TargetKind::kComputedStyle:
      return proxy_target;
  }
  v8::Local<v8::Object> current = proxy_target;
  for (int i = 0; i < hops; ++i) {
    v8::Local<v8::Value> next = current->GetPrototype();
    if (next.IsEmpty() || !next->IsObject()) {
      return v8::Local<v8::Object>();
    }
    current = next.As<v8::Object>();
  }
  return current;
}

void ProxyGetTrap(const v8::FunctionCallbackInfo<v8::Value>& info) {
  TrapContext trap;
  bool destroyed = false;
  if (!ResolveTrapContext(info, /*min_args=*/2, trap, destroyed)) {
    if (!destroyed) {
      info.GetReturnValue().SetUndefined();
    }
    return;
  }
  v8::Local<v8::Value> prop = info[1];
  if (trap.kind == TargetKind::kComputedStyle) {
    HandleComputedStyleGetTrap(trap.state, trap.mirror, trap.proxy_target, prop,
                               trap.cell_val, trap.main_target, info);
    return;
  }

  if (prop->IsSymbol()) {
    v8::Local<v8::Symbol> sym = prop.As<v8::Symbol>();
    if (sym->StrictEquals(v8::Symbol::GetIterator(trap.isolate)) &&
        trap.kind == TargetKind::kArray) {
      v8::Local<v8::Value> fn;
      if (trap.proxy_target->Get(trap.ctx, prop).ToLocal(&fn)) {
        info.GetReturnValue().Set(fn);
      }
      return;
    }
    if (HandleBuiltinSymbolGetTrap(trap.isolate, trap.ctx, sym, trap.cell_val,
                                   trap.main_target, trap.kind, info)) {
      return;
    }
    info.GetReturnValue().SetUndefined();
    return;
  }

  if (!prop->IsString()) {
    info.GetReturnValue().SetUndefined();
    return;
  }
  v8::Local<v8::String> prop_str = prop.As<v8::String>();
  String prop_name = ToCoreString(trap.isolate, prop_str);

  if (trap.kind == TargetKind::kArray && prop_name == "length" &&
      trap.main_target->IsArray()) {
    info.GetReturnValue().Set(v8::Integer::NewFromUnsigned(
        trap.isolate, trap.main_target.As<v8::Array>()->Length()));
    return;
  }
  if (trap.kind == TargetKind::kFunction && prop_name == "name" &&
      trap.main_target->IsFunction()) {
    v8::Local<v8::Value> debug_name =
        trap.main_target.As<v8::Function>()->GetDebugName();
    info.GetReturnValue().Set(
        debug_name->IsString()
            ? debug_name
            : V8AtomicString(trap.isolate, "").As<v8::Value>());
    return;
  }
  if (HandleBuiltinStringGetTrap(trap.state, trap.mirror, trap.main_context,
                                 trap.cell_val, trap.main_target, trap.kind,
                                 prop_name, info)) {
    return;
  }

  // Primary sink read: own data properties only (no getters, no prototypes).
  v8::Local<v8::Value> raw_value;
  bool had_exception = false;
  if (SandboxWorldObjectMirror::TryReadOwnDataProperty(
          trap.isolate, trap.main_context, trap.main_target, prop_str,
          raw_value, &had_exception)) {
    v8::Local<v8::Value> mirrored;
    if (trap.mirror->MirrorValue(trap.main_context, raw_value)
            .ToLocal(&mirrored)) {
      info.GetReturnValue().Set(mirrored);
    }
    return;
  }
  if (had_exception) {
    return;
  }

  // Fallback to the sandbox realm's own prototype methods.
  v8::Local<v8::Object> fallback_obj =
      GetFallbackPrototypeObject(trap.proxy_target, trap.kind);
  if (fallback_obj.IsEmpty()) {
    info.GetReturnValue().SetUndefined();
    return;
  }
  v8::Local<v8::Value> proto_val;
  if (fallback_obj->Get(trap.ctx, prop_str).ToLocal(&proto_val)) {
    info.GetReturnValue().Set(proto_val);
    return;
  }
  info.GetReturnValue().SetUndefined();
}

void ProxyHasTrap(const v8::FunctionCallbackInfo<v8::Value>& info) {
  TrapContext trap;
  bool destroyed = false;
  if (!ResolveTrapContext(info, /*min_args=*/2, trap, destroyed)) {
    if (!destroyed) {
      info.GetReturnValue().Set(false);
    }
    return;
  }
  v8::Local<v8::Value> prop = info[1];
  if (trap.kind == TargetKind::kComputedStyle) {
    HandleComputedStyleHasTrap(trap.isolate, trap.ctx, trap.mirror,
                               trap.proxy_target, prop, trap.main_target, info);
    return;
  }
  if (!prop->IsString()) {
    info.GetReturnValue().Set(false);
    return;
  }
  v8::Local<v8::String> prop_str = prop.As<v8::String>();
  String prop_name = ToCoreString(trap.isolate, prop_str);
  if ((trap.kind == TargetKind::kArray && prop_name == "length") ||
      (trap.kind == TargetKind::kFunction && prop_name == "name")) {
    info.GetReturnValue().Set(true);
    return;
  }
  if (HandleBuiltinHasTrap(trap.main_target, trap.kind, prop_name, info)) {
    return;
  }
  v8::Local<v8::Value> unused;
  bool had_exception = false;
  if (SandboxWorldObjectMirror::TryReadOwnDataProperty(
          trap.isolate, trap.main_context, trap.main_target, prop_str, unused,
          &had_exception)) {
    info.GetReturnValue().Set(true);
    return;
  }
  if (had_exception) {
    return;
  }
  v8::Local<v8::Object> fallback_obj =
      GetFallbackPrototypeObject(trap.proxy_target, trap.kind);
  if (fallback_obj.IsEmpty()) {
    info.GetReturnValue().Set(false);
    return;
  }
  bool proto_has = false;
  if (fallback_obj->Has(trap.ctx, prop_str).To(&proto_has)) {
    info.GetReturnValue().Set(proto_has);
    return;
  }
  info.GetReturnValue().Set(false);
}

void ProxyOwnKeysTrap(const v8::FunctionCallbackInfo<v8::Value>& info) {
  TrapContext trap;
  bool destroyed = false;
  if (!ResolveTrapContext(info, /*min_args=*/1, trap, destroyed)) {
    if (!destroyed) {
      info.GetReturnValue().Set(v8::Array::New(info.GetIsolate(), 0));
    }
    return;
  }
  v8::Local<v8::Array> result = v8::Array::New(trap.isolate, 0);
  if (trap.kind == TargetKind::kComputedStyle) {
    HandleComputedStyleOwnKeysTrap(trap.isolate, trap.ctx, trap.mirror,
                                   trap.main_target, result, info);
    return;
  }
  if (HandleBuiltinOwnKeysTrap(trap.isolate, trap.ctx, trap.main_context,
                               trap.mirror, trap.main_target, trap.kind, result,
                               info)) {
    return;
  }
  Vector<String> names;
  if (!SandboxWorldObjectMirror::EnumerateOwnDataPropertyNames(
          trap.isolate, trap.main_context, trap.main_target, names)) {
    return;
  }
  uint32_t idx = 0;
  bool has_length = false;
  bool has_last_index = false;
  for (const String& name : names) {
    if (name == "length") {
      has_length = true;
    } else if (name == "lastIndex") {
      has_last_index = true;
    }
    if (!result
             ->CreateDataProperty(trap.ctx, idx++, V8String(trap.isolate, name))
             .FromMaybe(false)) {
      return;
    }
  }
  // ES Proxy invariant: non-configurable own properties on proxy_target must
  // appear in ownKeys.
  if (trap.kind == TargetKind::kArray && !has_length) {
    if (!result
             ->CreateDataProperty(trap.ctx, idx++,
                                  V8AtomicString(trap.isolate, "length"))
             .FromMaybe(false)) {
      return;
    }
  }
  if (trap.kind == TargetKind::kRegExp && !has_last_index) {
    if (!result
             ->CreateDataProperty(trap.ctx, idx++,
                                  V8AtomicString(trap.isolate, "lastIndex"))
             .FromMaybe(false)) {
      return;
    }
  }
  info.GetReturnValue().Set(result);
}

void ProxyGetOwnPropertyDescriptorTrap(
    const v8::FunctionCallbackInfo<v8::Value>& info) {
  TrapContext trap;
  bool destroyed = false;
  if (!ResolveTrapContext(info, /*min_args=*/2, trap, destroyed)) {
    if (!destroyed) {
      info.GetReturnValue().SetUndefined();
    }
    return;
  }
  v8::Local<v8::Value> prop = info[1];
  if (!prop->IsString()) {
    info.GetReturnValue().SetUndefined();
    return;
  }
  v8::Local<v8::String> prop_str = prop.As<v8::String>();
  String prop_name = ToCoreString(trap.isolate, prop_str);

  using blink::sandbox_world_object_mirror_internal::PropertyDescriptorFlags;

  if (trap.kind == TargetKind::kComputedStyle) {
    HandleComputedStyleGetOwnPropertyDescriptorTrap(
        trap.isolate, trap.ctx, trap.mirror, trap.main_target, prop_name, info);
    return;
  }
  if (trap.kind == TargetKind::kArray && prop_name == "length" &&
      trap.main_target->IsArray()) {
    SetDescriptor(
        trap.isolate, trap.ctx, info,
        v8::Integer::NewFromUnsigned(
            trap.isolate, trap.main_target.As<v8::Array>()->Length()),
        PropertyDescriptorFlags{
            .writable = true, .enumerable = false, .configurable = false});
    return;
  }
  if (trap.kind == TargetKind::kFunction && prop_name == "name" &&
      trap.main_target->IsFunction()) {
    v8::Local<v8::Value> debug_name =
        trap.main_target.As<v8::Function>()->GetDebugName();
    SetDescriptor(
        trap.isolate, trap.ctx, info,
        debug_name->IsString()
            ? debug_name
            : V8AtomicString(trap.isolate, "").As<v8::Value>(),
        PropertyDescriptorFlags{
            .writable = false, .enumerable = false, .configurable = true});
    return;
  }
  if (HandleBuiltinGetOwnPropertyDescriptorTrap(
          trap.isolate, trap.ctx, trap.main_context, trap.mirror, trap.cell_val,
          trap.main_target, trap.kind, prop_name, info)) {
    return;
  }
  v8::Local<v8::Value> raw_value;
  bool had_exception = false;
  if (!SandboxWorldObjectMirror::TryReadOwnDataProperty(
          trap.isolate, trap.main_context, trap.main_target, prop_str,
          raw_value, &had_exception)) {
    if (!had_exception) {
      info.GetReturnValue().SetUndefined();
    }
    return;
  }
  v8::Local<v8::Value> mirrored;
  if (!trap.mirror->MirrorValue(trap.main_context, raw_value)
           .ToLocal(&mirrored)) {
    return;
  }
  bool is_enumerable = true;
  {
    v8::TryCatch try_catch(trap.isolate);
    v8::PropertyAttribute attrs = v8::None;
    if (trap.main_target
            ->GetRealNamedPropertyAttributes(trap.main_context, prop_str)
            .To(&attrs)) {
      is_enumerable = (attrs & v8::DontEnum) == 0;
    } else if (RethrowIfFatalOrStackOverflow(trap.isolate, try_catch)) {
      return;
    }
  }
  // Report configurable: true to satisfy ES Proxy invariants against the
  // extensible target; defineProperty/set/deleteProperty traps still reject
  // all mutations.
  SetDescriptor(trap.isolate, trap.ctx, info, mirrored,
                PropertyDescriptorFlags{.writable = false,
                                        .enumerable = is_enumerable,
                                        .configurable = true});
}

void ProxyRejectMutationTrap(const v8::FunctionCallbackInfo<v8::Value>& info) {
  ScriptState* state = nullptr;
  SandboxWorldObjectMirror* mirror = nullptr;
  if (IsDestroyedOrMissingMirror(info, state, mirror)) {
    return;
  }
  info.GetReturnValue().Set(false);
}

void ProxyGetPrototypeOfTrap(const v8::FunctionCallbackInfo<v8::Value>& info) {
  ScriptState* state = nullptr;
  SandboxWorldObjectMirror* mirror = nullptr;
  if (IsDestroyedOrMissingMirror(info, state, mirror)) {
    return;
  }
  if (info.Length() < 1 || !info[0]->IsObject()) {
    info.GetReturnValue().SetNull();
    return;
  }
  v8::Local<v8::Object> proxy_target = info[0].As<v8::Object>();
  info.GetReturnValue().Set(proxy_target->GetPrototype());
}

// --- Global kNonMasking NamedPropertyHandler callbacks ---

v8::Intercepted GlobalNamedGetterCallback(
    v8::Local<v8::Name> property,
    const v8::PropertyCallbackInfo<v8::Value>& info) {
  if (!property->IsString()) {
    return v8::Intercepted::kNo;
  }
  ScriptState* state = nullptr;
  SandboxWorldObjectMirror* mirror = nullptr;
  if (IsDestroyedOrMissingMirrorProp(info, state, mirror)) {
    return v8::Intercepted::kYes;
  }
  bool had_exception = false;
  v8::Local<v8::Value> value;
  if (!mirror
           ->GetGlobalProperty(info.GetIsolate(), property.As<v8::String>(),
                               &had_exception)
           .ToLocal(&value)) {
    return had_exception ? v8::Intercepted::kYes : v8::Intercepted::kNo;
  }
  info.GetReturnValue().Set(value);
  return v8::Intercepted::kYes;
}

v8::Intercepted GlobalNamedQueryCallback(
    v8::Local<v8::Name> property,
    const v8::PropertyCallbackInfo<v8::Integer>& info) {
  if (!property->IsString()) {
    return v8::Intercepted::kNo;
  }
  ScriptState* state = nullptr;
  SandboxWorldObjectMirror* mirror = nullptr;
  if (IsDestroyedOrMissingMirrorProp(info, state, mirror)) {
    return v8::Intercepted::kYes;
  }
  bool had_exception = false;
  v8::PropertyAttribute attrs = v8::None;
  if (!mirror->HasGlobalProperty(info.GetIsolate(), property.As<v8::String>(),
                                 &attrs, &had_exception)) {
    return had_exception ? v8::Intercepted::kYes : v8::Intercepted::kNo;
  }
  // Report writable/configurable attributes (preserving DontEnum) so top-level
  // writes (including sloppy-mode assignments and top-level `var`) create
  // sandbox-local own properties that shadow the main-world mirror without
  // mutating main world, while Object.keys(globalThis) and for..in omit
  // non-enumerable main-world globals.
  v8::PropertyAttribute reported =
      (attrs & v8::DontEnum) ? v8::DontEnum : v8::None;
  info.GetReturnValue().Set(static_cast<int32_t>(reported));
  return v8::Intercepted::kYes;
}

v8::Intercepted GlobalNamedDeleterCallback(
    v8::Local<v8::Name> property,
    const v8::PropertyCallbackInfo<v8::Boolean>& info) {
  if (!property->IsString()) {
    return v8::Intercepted::kNo;
  }
  ScriptState* state = nullptr;
  SandboxWorldObjectMirror* mirror = nullptr;
  if (IsDestroyedOrMissingMirrorProp(info, state, mirror)) {
    return v8::Intercepted::kYes;
  }
  v8::Isolate* isolate = info.GetIsolate();
  bool had_exception = false;
  if (!mirror->HasGlobalProperty(isolate, property.As<v8::String>(),
                                 /*out_attrs=*/nullptr, &had_exception)) {
    return had_exception ? v8::Intercepted::kYes : v8::Intercepted::kNo;
  }
  info.GetReturnValue().Set(false);
  if (info.ShouldThrowOnError()) {
    V8ThrowException::ThrowTypeError(
        isolate, "Cannot delete read-only mirrored global property.");
  }
  return v8::Intercepted::kYes;
}

void GlobalNamedEnumeratorCallback(
    const v8::PropertyCallbackInfo<v8::Array>& info) {
  ScriptState* state = nullptr;
  SandboxWorldObjectMirror* mirror = nullptr;
  if (IsDestroyedOrMissingMirrorProp(info, state, mirror)) {
    return;
  }
  v8::Isolate* isolate = info.GetIsolate();
  v8::Local<v8::Context> ctx = state->GetContext();
  Vector<String> names;
  if (!mirror->EnumerateGlobalPropertyNames(isolate, names)) {
    return;
  }
  auto result = v8::Array::New(isolate, names.size());
  for (uint32_t i = 0; i < names.size(); ++i) {
    if (!result->CreateDataProperty(ctx, i, V8String(isolate, names[i]))
             .FromMaybe(false)) {
      return;
    }
  }
  info.GetReturnValue().Set(result);
}

bool EnumerateFilteredOwnPropertyNames(
    v8::Isolate* isolate,
    v8::Local<v8::Context> main_context,
    v8::Local<v8::Object> target,
    base::FunctionRef<bool(v8::Local<v8::String>, bool*)> filter,
    Vector<String>& out_names) {
  v8::Local<v8::Array> names;
  {
    v8::TryCatch try_catch(isolate);
    if (!target
             ->GetOwnPropertyNames(main_context,
                                   v8::PropertyFilter::SKIP_SYMBOLS,
                                   v8::KeyConversionMode::kConvertToString)
             .ToLocal(&names)) {
      return !RethrowIfFatalOrStackOverflow(isolate, try_catch);
    }
  }
  uint32_t length = names->Length();
  for (uint32_t i = 0; i < length; ++i) {
    v8::Local<v8::Value> key_val;
    {
      v8::TryCatch try_catch(isolate);
      if (!names->Get(main_context, i).ToLocal(&key_val)) {
        if (RethrowIfFatalOrStackOverflow(isolate, try_catch)) {
          return false;
        }
        continue;
      }
    }
    if (!key_val->IsString()) {
      continue;
    }
    auto key_str = key_val.As<v8::String>();
    bool had_exception = false;
    if (filter(key_str, &had_exception)) {
      out_names.push_back(ToCoreString(isolate, key_str));
    } else if (had_exception) {
      return false;
    }
  }
  return true;
}

}  // namespace

struct SandboxWorldObjectMirror::ObjectBucket final
    : public GarbageCollected<ObjectBucket> {
  HeapVector<Member<MirrorEntry>> entries;

  void Trace(Visitor* visitor) const { visitor->Trace(entries); }
};

struct SandboxWorldObjectMirror::IteratorStateEntry final
    : public GarbageCollected<IteratorStateEntry> {
  ScopedPersistent<v8::Object> state;

  void Trace(Visitor* visitor) const {}
};

struct SandboxWorldObjectMirror::ComputedStyleEntry final
    : public GarbageCollected<ComputedStyleEntry> {
  ScopedPersistent<v8::Object> cell;
  Member<CSSComputedStyleDeclaration> declaration;

  void Trace(Visitor* visitor) const { visitor->Trace(declaration); }
};

// static
v8::Local<v8::ObjectTemplate> SandboxWorldObjectMirror::CreateGlobalTemplate(
    v8::Isolate* isolate) {
  auto global_template = v8::ObjectTemplate::New(isolate);
  // kNonMasking guarantees sandbox built-ins (Object, Array, JSON, console,
  // document, window, self, getComputedStyle) and sandbox-local own properties
  // always resolve first. Leaving setter unset enables sandbox-local
  // shadow-on-write on globalThis so sloppy-mode assignments (`result = ...`,
  // `for (i = 0; ...)`) and top-level `var` never get hijacked by main-world
  // globals and never mutate the main world.
  global_template->SetHandler(v8::NamedPropertyHandlerConfiguration(
      GlobalNamedGetterCallback,
      /*setter=*/nullptr, GlobalNamedQueryCallback, GlobalNamedDeleterCallback,
      GlobalNamedEnumeratorCallback, v8::Local<v8::Value>(),
      static_cast<v8::PropertyHandlerFlags>(
          static_cast<int>(v8::PropertyHandlerFlags::kNonMasking) |
          static_cast<int>(v8::PropertyHandlerFlags::kOnlyInterceptStrings) |
          static_cast<int>(v8::PropertyHandlerFlags::kHasNoSideEffect))));
  return global_template;
}

SandboxWorldObjectMirror::SandboxWorldObjectMirror(SandboxWorldContext* context)
    : context_(context) {
  CHECK(context_);
}

v8::MaybeLocal<v8::Proxy> SandboxWorldObjectMirror::CreateComputedStyleProxy(
    Element* element,
    const StringView& pseudo_element) {
  ScriptState* sandbox_state = context_->GetScriptState();
  v8::Isolate* isolate = sandbox_state->GetIsolate();
  v8::Local<v8::Context> ctx = sandbox_state->GetContext();
  uint32_t style_id;
  do {
    style_id = next_computed_style_id_++;
    if (style_id == 0 || style_id == std::numeric_limits<uint32_t>::max()) {
      style_id = 1;
      next_computed_style_id_ = 2;
    }
  } while (style_id_to_computed_style_.Contains(style_id));
  v8::Local<v8::Array> id_holder = v8::Array::New(isolate, 1);
  if (!id_holder
           ->CreateDataProperty(ctx, 0,
                                v8::Integer::NewFromUnsigned(isolate, style_id))
           .FromMaybe(false)) {
    return v8::MaybeLocal<v8::Proxy>();
  }
  v8::Local<v8::Object> cell;
  v8::Local<v8::Proxy> proxy;
  if (!CreateProxyForTarget(id_holder, TargetKind::kComputedStyle, cell)
           .ToLocal(&proxy)) {
    return v8::MaybeLocal<v8::Proxy>();
  }
  auto* entry = MakeGarbageCollected<ComputedStyleEntry>();
  entry->cell.Set(isolate, cell);
  entry->cell.SetPhantom();
  entry->declaration = MakeGarbageCollected<CSSComputedStyleDeclaration>(
      element, /*allow_visited_style=*/false, pseudo_element.ToString());
  style_id_to_computed_style_.Set(style_id, entry);
  if (++inserts_since_sweep_ >= kSweepInterval) {
    inserts_since_sweep_ = 0;
    SweepDeadEntries();
  }
  return proxy;
}

CSSComputedStyleDeclaration*
SandboxWorldObjectMirror::GetComputedStyleDeclaration(
    v8::Local<v8::Context> ctx,
    v8::Local<v8::Object> cell_target) {
  if (cell_target.IsEmpty() || !cell_target->IsArray()) {
    return nullptr;
  }
  v8::Local<v8::Value> id_val;
  if (!cell_target.As<v8::Array>()->Get(ctx, 0).ToLocal(&id_val) ||
      !id_val->IsUint32()) {
    return nullptr;
  }
  uint32_t style_id = id_val.As<v8::Uint32>()->Value();
  if (style_id == 0 || style_id == std::numeric_limits<uint32_t>::max()) {
    return nullptr;
  }
  auto it = style_id_to_computed_style_.find(style_id);
  if (it == style_id_to_computed_style_.end()) {
    return nullptr;
  }
  return it->value->declaration;
}

v8::Local<v8::ObjectTemplate> SandboxWorldObjectMirror::GetOrCreateCellTemplate(
    v8::Isolate* isolate) {
  if (!cell_template_.IsEmpty()) {
    return cell_template_.NewLocal(isolate);
  }
  v8::Local<v8::ObjectTemplate> tmpl = v8::ObjectTemplate::New(isolate);
  tmpl->SetInternalFieldCount(kCellInternalFieldCount);
  cell_template_.Set(isolate, tmpl);
  return tmpl;
}

v8::Local<v8::Private> SandboxWorldObjectMirror::GetOrCreateCellPrivateKey(
    v8::Isolate* isolate) {
  if (!cell_private_key_.IsEmpty()) {
    return cell_private_key_.NewLocal(isolate);
  }
  v8::Local<v8::Private> key = v8::Private::New(isolate);
  cell_private_key_.Set(isolate, key);
  return key;
}

v8::Local<v8::Value> SandboxWorldObjectMirror::GetCellFromProxyTarget(
    v8::Isolate* isolate,
    v8::Local<v8::Context> ctx,
    v8::Local<v8::Object> proxy_target) const {
  if (cell_private_key_.IsEmpty() || proxy_target.IsEmpty()) {
    return v8::Undefined(isolate);
  }
  v8::Local<v8::Private> key = cell_private_key_.NewLocal(isolate);
  bool has_private = false;
  if (!proxy_target->HasPrivate(ctx, key).To(&has_private) || !has_private) {
    return v8::Undefined(isolate);
  }
  v8::Local<v8::Value> val;
  if (!proxy_target->GetPrivate(ctx, key).ToLocal(&val)) {
    return v8::Undefined(isolate);
  }
  return val;
}

v8::MaybeLocal<v8::Object>
SandboxWorldObjectMirror::GetOrCreateSharedHandler() {
  ScriptState* sandbox_state = context_->GetScriptState();
  if (!sandbox_state) {
    return v8::MaybeLocal<v8::Object>();
  }
  v8::Isolate* isolate = sandbox_state->GetIsolate();
  if (!shared_handler_.IsEmpty()) {
    return shared_handler_.Get(isolate);
  }
  v8::Local<v8::Context> ctx = sandbox_state->GetContext();
  v8::Local<v8::Object> handler = v8::Object::New(isolate);
  v8::Local<v8::Function> reject_fn;
  if (!v8::Function::New(ctx, ProxyRejectMutationTrap, v8::Local<v8::Value>(),
                         0, v8::ConstructorBehavior::kThrow)
           .ToLocal(&reject_fn)) {
    return v8::MaybeLocal<v8::Object>();
  }
  auto set_trap = [&](const char* name, v8::FunctionCallback cb) -> bool {
    v8::Local<v8::Function> fn;
    if (!v8::Function::New(ctx, cb, v8::Local<v8::Value>(), 0,
                           v8::ConstructorBehavior::kThrow)
             .ToLocal(&fn)) {
      return false;
    }
    return handler->CreateDataProperty(ctx, V8AtomicString(isolate, name), fn)
        .FromMaybe(false);
  };
  auto set_reject = [&](const char* name) -> bool {
    return handler
        ->CreateDataProperty(ctx, V8AtomicString(isolate, name), reject_fn)
        .FromMaybe(false);
  };

  if (!set_trap("get", ProxyGetTrap) || !set_trap("has", ProxyHasTrap) ||
      !set_trap("ownKeys", ProxyOwnKeysTrap) ||
      !set_trap("getOwnPropertyDescriptor",
                ProxyGetOwnPropertyDescriptorTrap) ||
      !set_trap("getPrototypeOf", ProxyGetPrototypeOfTrap) ||
      !set_reject("set") || !set_reject("deleteProperty") ||
      !set_reject("defineProperty") || !set_reject("setPrototypeOf") ||
      !set_reject("preventExtensions")) {
    return v8::MaybeLocal<v8::Object>();
  }
  shared_handler_.Reset(isolate, handler);
  return handler;
}

// static
bool SandboxWorldObjectMirror::TryReadOwnDataProperty(
    v8::Isolate* isolate,
    v8::Local<v8::Context> main_context,
    v8::Local<v8::Object> target,
    v8::Local<v8::String> key,
    v8::Local<v8::Value>& out_value,
    bool* out_had_exception) {
  if (out_had_exception) {
    *out_had_exception = false;
  }
  if (target.IsEmpty() || main_context.IsEmpty() || target->IsProxy() ||
      target->IsModuleNamespaceObject()) {
    return false;
  }
  v8::TryCatch try_catch(isolate);
  bool has_real = false;
  if (!target->HasRealNamedProperty(main_context, key).To(&has_real)) {
    if (RethrowIfFatalOrStackOverflow(isolate, try_catch) &&
        out_had_exception) {
      *out_had_exception = true;
    }
    return false;
  }
  if (!has_real) {
    return false;
  }
  // Reject both JS getters (AccessorPair) and native C++ callbacks
  // (AccessorInfo) so no accessor code can execute.
  bool has_callback = true;
  if (!target->HasRealNamedCallbackProperty(main_context, key)
           .To(&has_callback)) {
    if (RethrowIfFatalOrStackOverflow(isolate, try_catch) &&
        out_had_exception) {
      *out_had_exception = true;
    }
    return false;
  }
  if (has_callback) {
    return false;
  }
  v8::Local<v8::Value> value;
  if (!target->GetRealNamedProperty(main_context, key).ToLocal(&value)) {
    if (RethrowIfFatalOrStackOverflow(isolate, try_catch) &&
        out_had_exception) {
      *out_had_exception = true;
    }
    return false;
  }
  out_value = value;
  return true;
}

bool SandboxWorldObjectMirror::TryReadGlobalDataProperty(
    v8::Isolate* isolate,
    v8::Local<v8::Context> main_context,
    v8::Local<v8::Object> global,
    v8::Local<v8::String> key,
    v8::Local<v8::Value>& out_value,
    bool* out_had_exception) const {
  if (out_had_exception) {
    *out_had_exception = false;
  }
  // Exclude "WebAssembly" so the kNonMasking interceptor does not re-expose it
  // after SandboxWorldContext::Create deletes it from the sandbox global, and
  // exclude "chrome" because embedder-installed window.chrome is a plain
  // object not caught by wrapper or Symbol.toStringTag checks.
  String key_str = ToCoreString(isolate, key);
  if (key_str == "WebAssembly" || key_str == "chrome") {
    return false;
  }
  v8::Local<v8::Value> value;
  if (!TryReadOwnDataProperty(isolate, main_context, global, key, value,
                              out_had_exception)) {
    return false;
  }
  if (!IsAllowedMainWorldGlobalValue(isolate, main_context, value,
                                     context_->DomWindow(),
                                     out_had_exception)) {
    return false;
  }
  out_value = value;
  return true;
}

// static
bool SandboxWorldObjectMirror::EnumerateOwnDataPropertyNames(
    v8::Isolate* isolate,
    v8::Local<v8::Context> main_context,
    v8::Local<v8::Object> target,
    Vector<String>& out_names) {
  if (target.IsEmpty() || main_context.IsEmpty() || target->IsProxy() ||
      target->IsModuleNamespaceObject()) {
    return true;
  }
  // Fail closed on objects with lookup interceptors (such as HTMLFormElement
  // or HTMLDocument) so interceptor enumerators never run.
  if (target->HasNamedLookupInterceptor() ||
      target->HasIndexedLookupInterceptor()) {
    return true;
  }
  return EnumerateFilteredOwnPropertyNames(
      isolate, main_context, target,
      [&](v8::Local<v8::String> key_str, bool* had_exception) {
        v8::Local<v8::Value> unused;
        return TryReadOwnDataProperty(isolate, main_context, target, key_str,
                                      unused, had_exception);
      },
      out_names);
}

bool SandboxWorldObjectMirror::HasGlobalProperty(
    v8::Isolate* isolate,
    v8::Local<v8::String> key,
    v8::PropertyAttribute* out_attrs,
    bool* out_had_exception) const {
  if (out_had_exception) {
    *out_had_exception = false;
  }
  v8::Local<v8::Context> main_context =
      context_->GetMainWorldContextIfInitialized();
  if (main_context.IsEmpty()) {
    return false;
  }
  v8::Local<v8::Object> global = main_context->Global();
  v8::Local<v8::Value> unused;
  if (!TryReadGlobalDataProperty(isolate, main_context, global, key, unused,
                                 out_had_exception)) {
    return false;
  }
  if (out_attrs) {
    v8::TryCatch try_catch(isolate);
    v8::MicrotasksScope microtasks_scope(
        main_context, v8::MicrotasksScope::kDoNotRunMicrotasks);
    v8::PropertyAttribute attrs = v8::None;
    if (global->GetRealNamedPropertyAttributes(main_context, key).To(&attrs)) {
      *out_attrs = attrs;
    } else if (RethrowIfFatalOrStackOverflow(isolate, try_catch)) {
      if (out_had_exception) {
        *out_had_exception = true;
      }
      return false;
    } else {
      *out_attrs = v8::None;
    }
  }
  return true;
}

v8::MaybeLocal<v8::Value> SandboxWorldObjectMirror::GetGlobalProperty(
    v8::Isolate* isolate,
    v8::Local<v8::String> key,
    bool* out_had_exception) {
  if (out_had_exception) {
    *out_had_exception = false;
  }
  v8::Local<v8::Context> main_context =
      context_->GetMainWorldContextIfInitialized();
  if (main_context.IsEmpty()) {
    return v8::MaybeLocal<v8::Value>();
  }
  v8::Local<v8::Value> raw_value;
  if (!TryReadGlobalDataProperty(isolate, main_context, main_context->Global(),
                                 key, raw_value, out_had_exception)) {
    return v8::MaybeLocal<v8::Value>();
  }
  v8::Local<v8::Value> mirrored;
  if (!MirrorValue(main_context, raw_value).ToLocal(&mirrored)) {
    if (out_had_exception) {
      *out_had_exception = true;
    }
    return v8::MaybeLocal<v8::Value>();
  }
  return mirrored;
}

bool SandboxWorldObjectMirror::EnumerateGlobalPropertyNames(
    v8::Isolate* isolate,
    Vector<String>& out_names) const {
  v8::Local<v8::Context> main_context =
      context_->GetMainWorldContextIfInitialized();
  if (main_context.IsEmpty()) {
    return true;
  }
  v8::Local<v8::Object> global = main_context->Global();
  return EnumerateFilteredOwnPropertyNames(
      isolate, main_context, global,
      [&](v8::Local<v8::String> key_str, bool* had_exception) {
        v8::Local<v8::Value> unused;
        return TryReadGlobalDataProperty(isolate, main_context, global, key_str,
                                         unused, had_exception);
      },
      out_names);
}

v8::Local<v8::Object> SandboxWorldObjectMirror::GetExistingNodeMainWorldWrapper(
    v8::Isolate* isolate,
    const Node* node,
    v8::Local<v8::Context>& out_main_context) const {
  if (!node) {
    return v8::Local<v8::Object>();
  }
  out_main_context = context_->GetMainWorldContextIfInitialized();
  if (out_main_context.IsEmpty()) {
    return v8::Local<v8::Object>();
  }
  v8::Local<v8::Object> wrapper;
  // Non-allocating lookup: untouched nodes have no main-world wrapper and
  // cannot carry main-world JS expando properties.
  if (!DOMWrapperWorld::MainWorld(isolate)
           .DomDataStore()
           .Get<false>(isolate, node)
           .ToLocal(&wrapper)) {
    return v8::Local<v8::Object>();
  }
  v8::Local<v8::Context> creation_context;
  if (!wrapper->GetCreationContext(isolate).ToLocal(&creation_context) ||
      creation_context != out_main_context) {
    return v8::Local<v8::Object>();
  }
  return wrapper;
}

bool SandboxWorldObjectMirror::HasNodeExpandoProperty(
    const Node* node,
    const StringView& name) const {
  if (!context_->IsAlive()) {
    return false;
  }
  v8::Isolate* isolate = context_->GetScriptState()->GetIsolate();
  v8::Local<v8::Context> main_context;
  v8::Local<v8::Object> wrapper =
      GetExistingNodeMainWorldWrapper(isolate, node, main_context);
  if (wrapper.IsEmpty()) {
    return false;
  }
  v8::Local<v8::Value> unused;
  return TryReadOwnDataProperty(isolate, main_context, wrapper,
                                V8String(isolate, name), unused);
}

ScriptValue SandboxWorldObjectMirror::GetNodeExpandoProperty(
    const Node* node,
    const StringView& name) {
  if (!context_->IsAlive()) {
    return ScriptValue();
  }
  v8::Isolate* isolate = context_->GetScriptState()->GetIsolate();
  v8::Local<v8::Context> main_context;
  v8::Local<v8::Object> wrapper =
      GetExistingNodeMainWorldWrapper(isolate, node, main_context);
  if (wrapper.IsEmpty()) {
    return ScriptValue();
  }
  v8::Local<v8::Value> raw_value;
  if (!TryReadOwnDataProperty(isolate, main_context, wrapper,
                              V8String(isolate, name), raw_value)) {
    return ScriptValue();
  }
  v8::Local<v8::Value> mirrored;
  if (!MirrorValue(main_context, raw_value).ToLocal(&mirrored)) {
    return ScriptValue();
  }
  return ScriptValue(isolate, mirrored);
}

void SandboxWorldObjectMirror::EnumerateNodeExpandoNames(
    const Node* node,
    Vector<String>& out_names) const {
  if (!context_->IsAlive()) {
    return;
  }
  v8::Isolate* isolate = context_->GetScriptState()->GetIsolate();
  v8::Local<v8::Context> main_context;
  v8::Local<v8::Object> wrapper =
      GetExistingNodeMainWorldWrapper(isolate, node, main_context);
  if (wrapper.IsEmpty()) {
    return;
  }
  EnumerateOwnDataPropertyNames(isolate, main_context, wrapper, out_names);
}

v8::Local<v8::Value> SandboxWorldObjectMirror::UnwrapSandboxKey(
    v8::Isolate* isolate,
    v8::Local<v8::Value> sandbox_key) {
  if (sandbox_key.IsEmpty() || sandbox_key->IsPrimitive()) {
    return sandbox_key;
  }
  if (!sandbox_key->IsObject()) {
    return v8::Local<v8::Value>();
  }
  auto obj = sandbox_key.As<v8::Object>();
  if (SandboxWorldNode* sandbox_node =
          V8SandboxWorldNode::ToWrappable(isolate, obj)) {
    v8::Local<v8::Context> unused_ctx;
    v8::Local<v8::Object> main_wrapper = GetExistingNodeMainWorldWrapper(
        isolate, sandbox_node->GetNode(), unused_ctx);
    return main_wrapper.IsEmpty() ? v8::Local<v8::Value>()
                                  : main_wrapper.As<v8::Value>();
  }
  if (obj->IsProxy()) {
    if (!context_->IsAlive() || shared_handler_.IsEmpty()) {
      return v8::Local<v8::Value>();
    }
    auto proxy = obj.As<v8::Proxy>();
    if (proxy->IsRevoked() ||
        !proxy->GetHandler()->StrictEquals(shared_handler_.Get(isolate))) {
      return v8::Local<v8::Value>();
    }
    v8::Local<v8::Value> raw_proxy_target = proxy->GetTarget();
    if (raw_proxy_target.IsEmpty() || !raw_proxy_target->IsObject()) {
      return v8::Local<v8::Value>();
    }
    v8::Local<v8::Context> sandbox_ctx =
        context_->GetScriptState()->GetContext();
    v8::Local<v8::Value> cell_val = GetCellFromProxyTarget(
        isolate, sandbox_ctx, raw_proxy_target.As<v8::Object>());
    v8::Local<v8::Object> main_target;
    TargetKind kind = TargetKind::kOpaque;
    if (!UnpackCell(cell_val, main_target, kind) ||
        kind == TargetKind::kOpaque) {
      return v8::Local<v8::Value>();
    }
    return main_target;
  }
  return v8::Local<v8::Value>();
}

v8::MaybeLocal<v8::Value> SandboxWorldObjectMirror::MirrorValue(
    v8::Local<v8::Context> main_context,
    v8::Local<v8::Value> raw_value) {
  ScriptState* sandbox_state = context_->GetScriptState();
  if (!sandbox_state) {
    return v8::MaybeLocal<v8::Value>();
  }
  v8::Isolate* isolate = sandbox_state->GetIsolate();
  if (raw_value.IsEmpty() || raw_value->IsUndefined()) {
    return v8::Undefined(isolate);
  }
  if (raw_value->IsNull()) {
    return v8::Null(isolate);
  }
  if (raw_value->IsBoolean()) {
    return v8::Boolean::New(isolate, raw_value->BooleanValue(isolate));
  }
  if (raw_value->IsNumber()) {
    return v8::Number::New(isolate, raw_value.As<v8::Number>()->Value());
  }
  if (raw_value->IsString() || raw_value->IsBigInt() || raw_value->IsSymbol()) {
    return raw_value;
  }
  if (raw_value->IsObject()) {
    v8::Local<v8::Object> obj = raw_value.As<v8::Object>();
    // Unwrap main-world JS Proxy objects via non-executing GetTarget() so
    // reactive stores (Vue 3, Pinia, SolidJS) expose their raw backing state
    // with zero Proxy trap execution.
    if (obj->IsProxy()) {
      v8::Local<v8::Object> unwrapped;
      if (!UnwrapMainWorldProxy(isolate, main_context, obj, unwrapped)) {
        v8::Local<v8::Proxy> opaque;
        if (!CreateOpaqueProxy().ToLocal(&opaque)) {
          return v8::MaybeLocal<v8::Value>();
        }
        return opaque;
      }
      obj = unwrapped;
    }
    // Mirror same-window DOM Nodes as SandboxWorldNode so framework references
    // (such as React fiber stateNode) stay inside the sandbox DOM model.
    if (Node* node = V8Node::ToWrappable(isolate, obj)) {
      LocalDOMWindow* window = context_->DomWindow();
      if (window && node->GetDocument().domWindow() == window) {
        return ToV8Traits<SandboxWorldNode>::ToV8(sandbox_state,
                                                  context_->Wrap(node));
      }
      v8::Local<v8::Proxy> opaque;
      if (!CreateOpaqueProxy().ToLocal(&opaque)) {
        return v8::MaybeLocal<v8::Value>();
      }
      return opaque;
    }
    v8::Local<v8::Proxy> proxy;
    if (!WrapObjectAsProxy(main_context, obj).ToLocal(&proxy)) {
      return v8::MaybeLocal<v8::Value>();
    }
    return proxy;
  }
  return v8::Undefined(isolate);
}

v8::MaybeLocal<v8::Proxy> SandboxWorldObjectMirror::CreateProxyForTarget(
    v8::Local<v8::Object> target,
    TargetKind kind,
    v8::Local<v8::Object>& out_cell) {
  ScriptState* sandbox_state = context_->GetScriptState();
  if (!sandbox_state) {
    return v8::MaybeLocal<v8::Proxy>();
  }
  v8::Isolate* isolate = sandbox_state->GetIsolate();
  v8::Local<v8::Context> ctx = sandbox_state->GetContext();

  // Reuse a single cached ObjectTemplate per object mirror so creating proxies
  // does not allocate a fresh V8 hidden class/map per object.
  v8::Local<v8::ObjectTemplate> cell_template =
      GetOrCreateCellTemplate(isolate);
  if (!cell_template->NewInstance(ctx).ToLocal(&out_cell)) {
    return v8::MaybeLocal<v8::Proxy>();
  }
  out_cell->SetInternalField(kCellTargetIndex,
                             !target.IsEmpty()
                                 ? target.As<v8::Value>()
                                 : v8::Undefined(isolate).As<v8::Value>());
  out_cell->SetInternalField(
      kCellKindIndex, v8::Integer::New(isolate, static_cast<int32_t>(kind)));
  out_cell->SetInternalField(kCellMethodsIndex, v8::Undefined(isolate));

  v8::Local<v8::Object> proxy_target;
  switch (kind) {
    case TargetKind::kArray:
      proxy_target = v8::Array::New(isolate, 0);
      break;
    case TargetKind::kMap:
      proxy_target = v8::Map::New(isolate);
      break;
    case TargetKind::kSet:
      proxy_target = v8::Set::New(isolate);
      break;
    case TargetKind::kDate: {
      double ms = target->IsDate() ? target.As<v8::Date>()->ValueOf()
                                   : std::numeric_limits<double>::quiet_NaN();
      v8::Local<v8::Value> date_val;
      if (v8::Date::New(ctx, ms).ToLocal(&date_val) && date_val->IsObject()) {
        proxy_target = date_val.As<v8::Object>();
      } else {
        proxy_target = v8::Object::New(isolate);
      }
      break;
    }
    case TargetKind::kRegExp: {
      v8::Local<v8::RegExp> empty_re;
      if (v8::RegExp::New(ctx, V8AtomicString(isolate, ""), v8::RegExp::kNone)
              .ToLocal(&empty_re)) {
        proxy_target = empty_re;
      } else {
        proxy_target = v8::Object::New(isolate);
      }
      break;
    }
    case TargetKind::kError: {
      // Enter `ctx` so v8::Exception::Error uses the sandbox Error.prototype.
      v8::Context::Scope ctx_scope(ctx);
      v8::Local<v8::Value> err_val =
          v8::Exception::Error(V8AtomicString(isolate, ""));
      proxy_target = err_val->IsObject() ? err_val.As<v8::Object>()
                                         : v8::Object::New(isolate);
      break;
    }
    case TargetKind::kArrayBuffer: {
      if (target->IsSharedArrayBuffer()) {
        proxy_target = v8::SharedArrayBuffer::New(isolate, 0);
      } else if (v8::Local<v8::ArrayBuffer> empty_buf;
                 target->IsArrayBuffer() &&
                 v8::ArrayBuffer::MaybeNew(isolate, 0).ToLocal(&empty_buf)) {
        proxy_target = empty_buf;
      }
      break;
    }
    case TargetKind::kTypedArray: {
      if (v8::Local<v8::ArrayBuffer> empty_buf;
          target->IsTypedArray() &&
          v8::ArrayBuffer::MaybeNew(isolate, 0).ToLocal(&empty_buf)) {
        proxy_target = NewSandboxTypedArrayMatching(target.As<v8::TypedArray>(),
                                                    empty_buf, 0);
      }
      break;
    }
    case TargetKind::kDataView: {
      if (v8::Local<v8::ArrayBuffer> empty_buf;
          v8::ArrayBuffer::MaybeNew(isolate, 0).ToLocal(&empty_buf)) {
        proxy_target = v8::DataView::New(empty_buf, 0, 0);
      }
      break;
    }
    case TargetKind::kUrl:
    case TargetKind::kUrlSearchParams:
    case TargetKind::kObject:
    case TargetKind::kFunction:
    case TargetKind::kOpaque:
    case TargetKind::kComputedStyle:
      break;
  }
  if (proxy_target.IsEmpty()) {
    proxy_target = v8::Object::New(isolate);
  }

  // Attach the cell to proxy_target via a non-forgeable v8::Private symbol so
  // all proxies share a single cached handler with zero per-object closures.
  if (!proxy_target
           ->SetPrivate(ctx, GetOrCreateCellPrivateKey(isolate), out_cell)
           .FromMaybe(false)) {
    return v8::MaybeLocal<v8::Proxy>();
  }
  v8::Local<v8::Object> handler;
  if (!GetOrCreateSharedHandler().ToLocal(&handler)) {
    return v8::MaybeLocal<v8::Proxy>();
  }
  return v8::Proxy::New(ctx, proxy_target, handler);
}

v8::MaybeLocal<v8::Proxy> SandboxWorldObjectMirror::CreateOpaqueProxy() {
  v8::Local<v8::Object> cell;
  return CreateProxyForTarget(v8::Local<v8::Object>(), TargetKind::kOpaque,
                              cell);
}

v8::MaybeLocal<v8::Proxy> SandboxWorldObjectMirror::WrapObjectAsProxy(
    v8::Local<v8::Context> main_context,
    v8::Local<v8::Object> target) {
  ScriptState* sandbox_state = context_->GetScriptState();
  if (!sandbox_state) {
    return v8::MaybeLocal<v8::Proxy>();
  }
  if (target.IsEmpty() || main_context.IsEmpty() || target->IsProxy() ||
      target->IsModuleNamespaceObject()) {
    return CreateOpaqueProxy();
  }
  v8::Isolate* isolate = sandbox_state->GetIsolate();
  v8::Local<v8::Context> creation_context;
  if (!target->GetCreationContext(isolate).ToLocal(&creation_context) ||
      creation_context != main_context) {
    return CreateOpaqueProxy();
  }
  TargetKind kind = TargetKind::kObject;
  if (V8URL::ToWrappable(isolate, target)) {
    kind = TargetKind::kUrl;
  } else if (V8URLSearchParams::ToWrappable(isolate, target)) {
    kind = TargetKind::kUrlSearchParams;
  } else if (IsBuiltinBinaryBufferOrView(target)) {
    if (target->IsArrayBuffer() || target->IsSharedArrayBuffer()) {
      kind = TargetKind::kArrayBuffer;
    } else if (target->IsTypedArray()) {
      kind = TargetKind::kTypedArray;
    } else {
      kind = TargetKind::kDataView;
    }
  } else {
    if (V8DOMWrapper::IsWrapper(isolate, target) || target->IsApiWrapper() ||
        target->InternalFieldCount() > 0) {
      return CreateOpaqueProxy();
    }
    if (target->IsArray()) {
      kind = TargetKind::kArray;
    } else if (target->IsMap()) {
      kind = TargetKind::kMap;
    } else if (target->IsSet()) {
      kind = TargetKind::kSet;
    } else if (target->IsFunction()) {
      kind = TargetKind::kFunction;
    } else if (target->IsDate()) {
      kind = TargetKind::kDate;
    } else if (target->IsRegExp()) {
      kind = TargetKind::kRegExp;
    } else if (target->IsNativeError()) {
      kind = TargetKind::kError;
    }
  }

  uint32_t bucket_key = NormalizeBucketKey(target->GetIdentityHash());
  auto it = object_buckets_.find(bucket_key);
  ObjectBucket* bucket = nullptr;
  if (it != object_buckets_.end()) {
    bucket = it->value.Get();
    // Prune garbage-collected phantom entries while checking for a live match.
    v8::Local<v8::Proxy> existing;
    EraseIf(bucket->entries, [&](const Member<MirrorEntry>& entry) {
      if (entry->proxy.IsEmpty() || entry->target.IsEmpty()) {
        entry->ClearHandles();
        return true;
      }
      if (existing.IsEmpty() && entry->target == target) {
        existing = entry->proxy.NewLocal(isolate);
      }
      return false;
    });
    if (!existing.IsEmpty()) {
      return existing;
    }
  }

  v8::Local<v8::Object> cell;
  v8::Local<v8::Proxy> proxy;
  if (!CreateProxyForTarget(target, kind, cell).ToLocal(&proxy)) {
    if (bucket && bucket->entries.empty()) {
      object_buckets_.erase(bucket_key);
    }
    return v8::MaybeLocal<v8::Proxy>();
  }

  if (!bucket) {
    bucket = MakeGarbageCollected<ObjectBucket>();
    object_buckets_.Set(bucket_key, bucket);
  }

  // Use phantom weak handles so unreferenced proxies and stale main-world
  // object graphs can be collected by V8 GC without waiting for navigation.
  auto* entry = MakeGarbageCollected<MirrorEntry>();
  entry->target.Set(isolate, target);
  entry->target.SetPhantom();
  entry->cell.Set(isolate, cell);
  entry->cell.SetPhantom();
  entry->proxy.Set(isolate, proxy);
  entry->proxy.SetPhantom();
  bucket->entries.push_back(entry);

  if (++inserts_since_sweep_ >= kSweepInterval) {
    inserts_since_sweep_ = 0;
    SweepDeadEntries();
  }

  return proxy;
}

void SandboxWorldObjectMirror::SweepDeadEntries() {
  object_buckets_.erase_if([](const auto& kv) {
    ObjectBucket* bucket = kv.value.Get();
    EraseIf(bucket->entries, [](const Member<MirrorEntry>& entry) {
      if (entry->proxy.IsEmpty() || entry->target.IsEmpty()) {
        entry->ClearHandles();
        return true;
      }
      return false;
    });
    return bucket->entries.empty();
  });
  EraseIf(iterator_states_, [](const Member<IteratorStateEntry>& entry) {
    return entry->state.IsEmpty();
  });
  style_id_to_computed_style_.erase_if(
      [](const auto& kv) { return kv.value->cell.IsEmpty(); });
}

v8::MaybeLocal<v8::Object> SandboxWorldObjectMirror::CreateIteratorStateCell(
    v8::Isolate* isolate,
    v8::Local<v8::Context> sandbox_context,
    v8::Local<v8::Object> raw_items) {
  // Store `[raw_items, 0]` in internal fields and track the cell with a phantom
  // weak handle so Invalidate() clears the raw main-world reference without
  // entering V8 script execution.
  v8::Local<v8::Object> state_cell;
  if (!GetOrCreateCellTemplate(isolate)
           ->NewInstance(sandbox_context)
           .ToLocal(&state_cell)) {
    return v8::MaybeLocal<v8::Object>();
  }
  state_cell->SetInternalField(kCellTargetIndex, raw_items);
  state_cell->SetInternalField(kCellKindIndex,
                               v8::Integer::NewFromUnsigned(isolate, 0));
  state_cell->SetInternalField(kCellMethodsIndex, v8::Undefined(isolate));

  auto* entry = MakeGarbageCollected<IteratorStateEntry>();
  entry->state.Set(isolate, state_cell);
  entry->state.SetPhantom();
  iterator_states_.push_back(entry);
  if (++inserts_since_sweep_ >= kSweepInterval) {
    inserts_since_sweep_ = 0;
    SweepDeadEntries();
  }
  return state_cell;
}

void SandboxWorldObjectMirror::Invalidate(v8::Isolate* isolate) {
  for (const auto& kv : object_buckets_) {
    for (const auto& entry : kv.value->entries) {
      if (!entry->cell.IsEmpty()) {
        v8::Local<v8::Object> cell = entry->cell.NewLocal(isolate);
        cell->SetInternalField(kCellTargetIndex, v8::Undefined(isolate));
        cell->SetInternalField(kCellMethodsIndex, v8::Undefined(isolate));
      }
      entry->ClearHandles();
    }
  }
  object_buckets_.clear();
  for (const Member<IteratorStateEntry>& entry : iterator_states_) {
    if (entry->state.IsEmpty()) {
      continue;
    }
    v8::Local<v8::Object> state_cell = entry->state.NewLocal(isolate);
    state_cell->SetInternalField(kCellTargetIndex, v8::Undefined(isolate));
    entry->state.Clear();
  }
  iterator_states_.clear();
  for (const auto& kv : style_id_to_computed_style_) {
    if (kv.value->cell.IsEmpty()) {
      continue;
    }
    v8::Local<v8::Object> cell = kv.value->cell.NewLocal(isolate);
    cell->SetInternalField(kCellTargetIndex, v8::Undefined(isolate));
    cell->SetInternalField(kCellMethodsIndex, v8::Undefined(isolate));
    kv.value->cell.Clear();
  }
  style_id_to_computed_style_.clear();
  inserts_since_sweep_ = 0;
  cell_template_.Clear();
  cell_private_key_.Clear();
  shared_handler_.Reset();
}

void SandboxWorldObjectMirror::Trace(Visitor* visitor) const {
  visitor->Trace(context_);
  visitor->Trace(object_buckets_);
  visitor->Trace(iterator_states_);
  visitor->Trace(style_id_to_computed_style_);
  visitor->Trace(shared_handler_);
}

}  // namespace blink
