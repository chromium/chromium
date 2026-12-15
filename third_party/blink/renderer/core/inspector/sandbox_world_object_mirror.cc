// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/inspector/sandbox_world_object_mirror.h"

#include <cstdint>
#include <limits>

#include "third_party/blink/renderer/bindings/core/v8/to_v8_traits.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_node.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/inspector/sandbox_world_context.h"
#include "third_party/blink/renderer/core/inspector/sandbox_world_node.h"
#include "third_party/blink/renderer/core/inspector/sandbox_world_object_mirror_builtins.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/bindings/v8_dom_wrapper.h"
#include "v8/include/v8-exception.h"
#include "v8/include/v8-function.h"
#include "v8/include/v8-object.h"
#include "v8/include/v8-primitive.h"
#include "v8/include/v8-proxy.h"
#include "v8/include/v8-template.h"

namespace blink {

using blink::sandbox_world_object_mirror_internal::IsDestroyedOrMissingMirror;
using blink::sandbox_world_object_mirror_internal::kCellInternalFieldCount;
using blink::sandbox_world_object_mirror_internal::kCellKindIndex;
using blink::sandbox_world_object_mirror_internal::kCellTargetIndex;
using blink::sandbox_world_object_mirror_internal::TargetKind;
using blink::sandbox_world_object_mirror_internal::UnpackCell;

namespace {

// Periodically sweep dead phantom entries and empty buckets from
// `object_buckets_` so GC'd objects do not accumulate dead buckets across
// distinct identity hashes.
constexpr uint32_t kSweepInterval = 256;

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

// --- v8::Proxy trap callbacks backed by SandboxWorldObjectMirror ---

void ProxyGetTrap(const v8::FunctionCallbackInfo<v8::Value>& info) {
  ScriptState* state = nullptr;
  SandboxWorldObjectMirror* mirror = nullptr;
  if (IsDestroyedOrMissingMirror(info, state, mirror)) {
    return;
  }
  v8::Isolate* isolate = info.GetIsolate();
  v8::Local<v8::Context> ctx = state->GetContext();
  if (info.Length() < 2 || !info[0]->IsObject()) {
    info.GetReturnValue().SetUndefined();
    return;
  }
  v8::Local<v8::Object> proxy_target = info[0].As<v8::Object>();
  v8::Local<v8::Value> prop = info[1];
  v8::Local<v8::Value> cell_val =
      mirror->GetCellFromProxyTarget(isolate, ctx, proxy_target);

  v8::Local<v8::Object> main_target;
  TargetKind kind = TargetKind::kOpaque;
  if (!UnpackCell(cell_val, main_target, kind) || kind == TargetKind::kOpaque) {
    info.GetReturnValue().SetUndefined();
    return;
  }

  v8::Local<v8::Context> main_context =
      mirror->Context()->GetMainWorldContextIfInitialized();
  if (main_context.IsEmpty()) {
    info.GetReturnValue().SetUndefined();
    return;
  }

  if (prop->IsSymbol()) {
    v8::Local<v8::Symbol> sym = prop.As<v8::Symbol>();
    if (sym->StrictEquals(v8::Symbol::GetIterator(isolate)) &&
        kind == TargetKind::kArray) {
      v8::Local<v8::Value> fn;
      if (proxy_target->Get(ctx, prop).ToLocal(&fn)) {
        info.GetReturnValue().Set(fn);
      }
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
  String prop_name = ToCoreString(isolate, prop_str);

  if (kind == TargetKind::kArray && prop_name == "length" &&
      main_target->IsArray()) {
    info.GetReturnValue().Set(v8::Integer::NewFromUnsigned(
        isolate, main_target.As<v8::Array>()->Length()));
    return;
  }
  if (kind == TargetKind::kFunction && prop_name == "name" &&
      main_target->IsFunction()) {
    v8::Local<v8::Value> debug_name =
        main_target.As<v8::Function>()->GetDebugName();
    info.GetReturnValue().Set(
        debug_name->IsString() ? debug_name
                               : V8AtomicString(isolate, "").As<v8::Value>());
    return;
  }

  // Primary sink read: own data properties only (no getters, no prototypes).
  v8::Local<v8::Value> raw_value;
  bool had_exception = false;
  if (mirror->TryReadOwnDataProperty(isolate, main_context, main_target,
                                     prop_str, raw_value, &had_exception)) {
    v8::Local<v8::Value> mirrored;
    if (mirror->MirrorValue(state, main_context, raw_value)
            .ToLocal(&mirrored)) {
      info.GetReturnValue().Set(mirrored);
    }
    return;
  }
  if (had_exception) {
    return;
  }

  // Fallback to the sandbox realm's own Object.prototype / Array.prototype
  // methods (e.g. arr.map, arr.filter, obj.hasOwnProperty, obj.toString).
  v8::Local<v8::Value> proto_val;
  if (proxy_target->Get(ctx, prop_str).ToLocal(&proto_val)) {
    info.GetReturnValue().Set(proto_val);
    return;
  }
  info.GetReturnValue().SetUndefined();
}

void ProxyHasTrap(const v8::FunctionCallbackInfo<v8::Value>& info) {
  ScriptState* state = nullptr;
  SandboxWorldObjectMirror* mirror = nullptr;
  if (IsDestroyedOrMissingMirror(info, state, mirror)) {
    return;
  }
  v8::Isolate* isolate = info.GetIsolate();
  v8::Local<v8::Context> ctx = state->GetContext();
  if (info.Length() < 2 || !info[0]->IsObject()) {
    info.GetReturnValue().Set(false);
    return;
  }
  v8::Local<v8::Object> proxy_target = info[0].As<v8::Object>();
  v8::Local<v8::Value> prop = info[1];
  v8::Local<v8::Value> cell_val =
      mirror->GetCellFromProxyTarget(isolate, ctx, proxy_target);

  v8::Local<v8::Object> main_target;
  TargetKind kind = TargetKind::kOpaque;
  if (!UnpackCell(cell_val, main_target, kind) || kind == TargetKind::kOpaque) {
    info.GetReturnValue().Set(false);
    return;
  }
  v8::Local<v8::Context> main_context =
      mirror->Context()->GetMainWorldContextIfInitialized();
  if (main_context.IsEmpty() || !prop->IsString()) {
    info.GetReturnValue().Set(false);
    return;
  }
  v8::Local<v8::String> prop_str = prop.As<v8::String>();
  String prop_name = ToCoreString(isolate, prop_str);
  if ((kind == TargetKind::kArray && prop_name == "length") ||
      (kind == TargetKind::kFunction && prop_name == "name")) {
    info.GetReturnValue().Set(true);
    return;
  }
  v8::Local<v8::Value> unused;
  bool had_exception = false;
  if (mirror->TryReadOwnDataProperty(isolate, main_context, main_target,
                                     prop_str, unused, &had_exception)) {
    info.GetReturnValue().Set(true);
    return;
  }
  if (had_exception) {
    return;
  }
  bool proto_has = false;
  if (proxy_target->Has(ctx, prop_str).To(&proto_has)) {
    info.GetReturnValue().Set(proto_has);
    return;
  }
  info.GetReturnValue().Set(false);
}

void ProxyOwnKeysTrap(const v8::FunctionCallbackInfo<v8::Value>& info) {
  ScriptState* state = nullptr;
  SandboxWorldObjectMirror* mirror = nullptr;
  if (IsDestroyedOrMissingMirror(info, state, mirror)) {
    return;
  }
  v8::Isolate* isolate = info.GetIsolate();
  v8::Local<v8::Context> ctx = state->GetContext();
  v8::Local<v8::Array> result = v8::Array::New(isolate, 0);
  if (info.Length() < 1 || !info[0]->IsObject()) {
    info.GetReturnValue().Set(result);
    return;
  }
  v8::Local<v8::Value> cell_val =
      mirror->GetCellFromProxyTarget(isolate, ctx, info[0].As<v8::Object>());
  v8::Local<v8::Object> main_target;
  TargetKind kind = TargetKind::kOpaque;
  if (!UnpackCell(cell_val, main_target, kind) || kind == TargetKind::kOpaque) {
    info.GetReturnValue().Set(result);
    return;
  }
  v8::Local<v8::Context> main_context =
      mirror->Context()->GetMainWorldContextIfInitialized();
  if (main_context.IsEmpty()) {
    info.GetReturnValue().Set(result);
    return;
  }
  Vector<String> names;
  if (!mirror->EnumerateOwnDataPropertyNames(isolate, main_context, main_target,
                                             names)) {
    return;
  }
  uint32_t idx = 0;
  bool has_length = false;
  for (const String& name : names) {
    if (name == "length") {
      has_length = true;
    }
    if (!result->CreateDataProperty(ctx, idx++, V8String(isolate, name))
             .FromMaybe(false)) {
      return;
    }
  }
  // ES Proxy invariant: non-configurable own properties on proxy_target must
  // appear in ownKeys.
  if (kind == TargetKind::kArray && !has_length) {
    if (!result
             ->CreateDataProperty(ctx, idx++, V8AtomicString(isolate, "length"))
             .FromMaybe(false)) {
      return;
    }
  }
  info.GetReturnValue().Set(result);
}

void ProxyGetOwnPropertyDescriptorTrap(
    const v8::FunctionCallbackInfo<v8::Value>& info) {
  ScriptState* state = nullptr;
  SandboxWorldObjectMirror* mirror = nullptr;
  if (IsDestroyedOrMissingMirror(info, state, mirror)) {
    return;
  }
  v8::Isolate* isolate = info.GetIsolate();
  v8::Local<v8::Context> ctx = state->GetContext();
  if (info.Length() < 2 || !info[0]->IsObject()) {
    info.GetReturnValue().SetUndefined();
    return;
  }
  v8::Local<v8::Value> cell_val =
      mirror->GetCellFromProxyTarget(isolate, ctx, info[0].As<v8::Object>());
  v8::Local<v8::Value> prop = info[1];

  v8::Local<v8::Object> main_target;
  TargetKind kind = TargetKind::kOpaque;
  if (!UnpackCell(cell_val, main_target, kind) || kind == TargetKind::kOpaque ||
      !prop->IsString()) {
    info.GetReturnValue().SetUndefined();
    return;
  }
  v8::Local<v8::String> prop_str = prop.As<v8::String>();
  String prop_name = ToCoreString(isolate, prop_str);

  auto set_desc = [&](v8::Local<v8::Value> value, bool writable,
                      bool enumerable, bool configurable) {
    v8::Local<v8::Object> desc = v8::Object::New(isolate);
    if (!desc->CreateDataProperty(ctx, V8AtomicString(isolate, "value"), value)
             .FromMaybe(false) ||
        !desc->CreateDataProperty(ctx, V8AtomicString(isolate, "writable"),
                                  v8::Boolean::New(isolate, writable))
             .FromMaybe(false) ||
        !desc->CreateDataProperty(ctx, V8AtomicString(isolate, "enumerable"),
                                  v8::Boolean::New(isolate, enumerable))
             .FromMaybe(false) ||
        !desc->CreateDataProperty(ctx, V8AtomicString(isolate, "configurable"),
                                  v8::Boolean::New(isolate, configurable))
             .FromMaybe(false)) {
      return;
    }
    info.GetReturnValue().Set(desc);
  };

  v8::Local<v8::Context> main_context =
      mirror->Context()->GetMainWorldContextIfInitialized();
  if (main_context.IsEmpty()) {
    info.GetReturnValue().SetUndefined();
    return;
  }

  if (kind == TargetKind::kArray && prop_name == "length" &&
      main_target->IsArray()) {
    set_desc(v8::Integer::NewFromUnsigned(
                 isolate, main_target.As<v8::Array>()->Length()),
             /*writable=*/true, /*enumerable=*/false, /*configurable=*/false);
    return;
  }
  if (kind == TargetKind::kFunction && prop_name == "name" &&
      main_target->IsFunction()) {
    v8::Local<v8::Value> debug_name =
        main_target.As<v8::Function>()->GetDebugName();
    set_desc(debug_name->IsString()
                 ? debug_name
                 : V8AtomicString(isolate, "").As<v8::Value>(),
             /*writable=*/false, /*enumerable=*/false, /*configurable=*/true);
    return;
  }
  v8::Local<v8::Value> raw_value;
  bool had_exception = false;
  if (!mirror->TryReadOwnDataProperty(isolate, main_context, main_target,
                                      prop_str, raw_value, &had_exception)) {
    if (!had_exception) {
      info.GetReturnValue().SetUndefined();
    }
    return;
  }
  v8::Local<v8::Value> mirrored;
  if (!mirror->MirrorValue(state, main_context, raw_value).ToLocal(&mirrored)) {
    return;
  }
  bool enumerable = true;
  {
    v8::TryCatch try_catch(isolate);
    v8::PropertyAttribute attrs = v8::None;
    if (main_target->GetRealNamedPropertyAttributes(main_context, prop_str)
            .To(&attrs)) {
      enumerable = (attrs & v8::DontEnum) == 0;
    } else if (RethrowIfFatalOrStackOverflow(isolate, try_catch)) {
      return;
    }
  }
  // Report configurable: true to satisfy ES Proxy invariants against the
  // extensible target; defineProperty/set/deleteProperty traps still reject
  // all mutations.
  set_desc(mirrored, /*writable=*/false, enumerable,
           /*configurable=*/true);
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

}  // namespace

SandboxWorldObjectMirror::SandboxWorldObjectMirror(SandboxWorldContext* context)
    : context_(context) {
  DCHECK(context_);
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
    v8::Local<v8::Object> proxy_target) {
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

v8::MaybeLocal<v8::Object> SandboxWorldObjectMirror::GetOrCreateSharedHandler(
    ScriptState* sandbox_state) {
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

bool SandboxWorldObjectMirror::TryReadOwnDataProperty(
    v8::Isolate* isolate,
    v8::Local<v8::Context> main_context,
    v8::Local<v8::Object> target,
    v8::Local<v8::String> key,
    v8::Local<v8::Value>& out_value,
    bool* out_had_exception) const {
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

bool SandboxWorldObjectMirror::EnumerateOwnDataPropertyNames(
    v8::Isolate* isolate,
    v8::Local<v8::Context> main_context,
    v8::Local<v8::Object> target,
    Vector<String>& out_names) const {
  if (target.IsEmpty() || main_context.IsEmpty() || target->IsProxy() ||
      target->IsModuleNamespaceObject()) {
    return true;
  }
  // Fail closed on objects with lookup interceptors (such as HTMLFormElement or
  // HTMLDocument) so interceptor enumerators never run.
  if (target->HasNamedLookupInterceptor() ||
      target->HasIndexedLookupInterceptor()) {
    return true;
  }
  v8::TryCatch try_catch(isolate);
  v8::Local<v8::Array> names;
  if (!target
           ->GetOwnPropertyNames(main_context, v8::PropertyFilter::SKIP_SYMBOLS,
                                 v8::KeyConversionMode::kConvertToString)
           .ToLocal(&names)) {
    return !RethrowIfFatalOrStackOverflow(isolate, try_catch);
  }
  uint32_t length = names->Length();
  for (uint32_t i = 0; i < length; ++i) {
    v8::Local<v8::Value> key_val;
    if (!names->Get(main_context, i).ToLocal(&key_val)) {
      if (RethrowIfFatalOrStackOverflow(isolate, try_catch)) {
        return false;
      }
      continue;
    }
    if (!key_val->IsString()) {
      continue;
    }
    v8::Local<v8::String> key_str = key_val.As<v8::String>();
    v8::Local<v8::Value> unused;
    bool had_exception = false;
    if (TryReadOwnDataProperty(isolate, main_context, target, key_str, unused,
                               &had_exception)) {
      out_names.push_back(ToCoreString(isolate, key_str));
    } else if (had_exception) {
      return false;
    }
  }
  return true;
}

v8::MaybeLocal<v8::Value> SandboxWorldObjectMirror::MirrorValue(
    ScriptState* sandbox_state,
    v8::Local<v8::Context> main_context,
    v8::Local<v8::Value> raw_value) {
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
    if (obj->IsProxy()) {
      v8::Local<v8::Proxy> opaque;
      if (!CreateOpaqueProxy(sandbox_state).ToLocal(&opaque)) {
        return v8::MaybeLocal<v8::Value>();
      }
      return opaque;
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
      if (!CreateOpaqueProxy(sandbox_state).ToLocal(&opaque)) {
        return v8::MaybeLocal<v8::Value>();
      }
      return opaque;
    }
    v8::Local<v8::Proxy> proxy;
    if (!WrapObjectAsProxy(sandbox_state, main_context, obj).ToLocal(&proxy)) {
      return v8::MaybeLocal<v8::Value>();
    }
    return proxy;
  }
  return v8::Undefined(isolate);
}

v8::MaybeLocal<v8::Proxy> SandboxWorldObjectMirror::CreateProxyForTarget(
    ScriptState* sandbox_state,
    v8::Local<v8::Object> target,
    TargetKind kind,
    v8::Local<v8::Object>& out_cell) {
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

  v8::Local<v8::Object> proxy_target;
  switch (kind) {
    case TargetKind::kArray:
      proxy_target = v8::Array::New(isolate, 0);
      break;
    default:
      proxy_target = v8::Object::New(isolate);
      break;
  }

  // Attach the cell to proxy_target via a non-forgeable v8::Private symbol so
  // all proxies share a single cached handler with zero per-object closures.
  if (!proxy_target
           ->SetPrivate(ctx, GetOrCreateCellPrivateKey(isolate), out_cell)
           .FromMaybe(false)) {
    return v8::MaybeLocal<v8::Proxy>();
  }
  v8::Local<v8::Object> handler;
  if (!GetOrCreateSharedHandler(sandbox_state).ToLocal(&handler)) {
    return v8::MaybeLocal<v8::Proxy>();
  }
  return v8::Proxy::New(ctx, proxy_target, handler);
}

v8::MaybeLocal<v8::Proxy> SandboxWorldObjectMirror::CreateOpaqueProxy(
    ScriptState* sandbox_state) {
  v8::Local<v8::Object> cell;
  return CreateProxyForTarget(sandbox_state, v8::Local<v8::Object>(),
                              TargetKind::kOpaque, cell);
}

v8::MaybeLocal<v8::Proxy> SandboxWorldObjectMirror::WrapObjectAsProxy(
    ScriptState* sandbox_state,
    v8::Local<v8::Context> main_context,
    v8::Local<v8::Object> target) {
  if (target.IsEmpty() || target->IsProxy() ||
      target->IsModuleNamespaceObject()) {
    return CreateOpaqueProxy(sandbox_state);
  }
  v8::Isolate* isolate = sandbox_state->GetIsolate();
  v8::Local<v8::Context> creation_context;
  if (!target->GetCreationContext(isolate).ToLocal(&creation_context) ||
      creation_context != main_context) {
    return CreateOpaqueProxy(sandbox_state);
  }
  if (V8DOMWrapper::IsWrapper(isolate, target) || target->IsApiWrapper() ||
      target->InternalFieldCount() > 0) {
    return CreateOpaqueProxy(sandbox_state);
  }

  TargetKind kind = TargetKind::kObject;
  if (target->IsArray()) {
    kind = TargetKind::kArray;
  } else if (target->IsFunction()) {
    kind = TargetKind::kFunction;
  }

  uint32_t bucket_key = NormalizeBucketKey(target->GetIdentityHash());
  auto it = object_buckets_.find(bucket_key);
  ObjectBucket* bucket = nullptr;
  if (it != object_buckets_.end()) {
    bucket = it->value.Get();
    // Prune garbage-collected phantom entries while checking for a live match.
    v8::Local<v8::Proxy> existing;
    HeapVector<Member<MirrorEntry>> live;
    for (const auto& entry : bucket->entries) {
      if (!entry) {
        continue;
      }
      if (entry->proxy.IsEmpty() || entry->target.IsEmpty()) {
        entry->ClearHandles();
        continue;
      }
      live.push_back(entry);
      if (existing.IsEmpty() && entry->target == target) {
        existing = entry->proxy.NewLocal(isolate);
      }
    }
    bucket->entries.swap(live);
    if (!existing.IsEmpty()) {
      return existing;
    }
  } else {
    bucket = MakeGarbageCollected<ObjectBucket>();
    object_buckets_.Set(bucket_key, bucket);
  }

  v8::Local<v8::Object> cell;
  v8::Local<v8::Proxy> proxy;
  if (!CreateProxyForTarget(sandbox_state, target, kind, cell)
           .ToLocal(&proxy)) {
    if (bucket->entries.empty()) {
      object_buckets_.erase(bucket_key);
    }
    return v8::MaybeLocal<v8::Proxy>();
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
  Vector<uint32_t> empty_keys;
  for (auto& kv : object_buckets_) {
    ObjectBucket* bucket = kv.value.Get();
    if (!bucket) {
      empty_keys.push_back(kv.key);
      continue;
    }
    HeapVector<Member<MirrorEntry>> live;
    for (const auto& entry : bucket->entries) {
      if (!entry) {
        continue;
      }
      if (entry->proxy.IsEmpty() || entry->target.IsEmpty()) {
        entry->ClearHandles();
        continue;
      }
      live.push_back(entry);
    }
    bucket->entries.swap(live);
    if (bucket->entries.empty()) {
      empty_keys.push_back(kv.key);
    }
  }
  for (uint32_t key : empty_keys) {
    object_buckets_.erase(key);
  }
}

void SandboxWorldObjectMirror::Invalidate(v8::Isolate* isolate) {
  for (auto& kv : object_buckets_) {
    for (const auto& entry : kv.value->entries) {
      if (!entry) {
        continue;
      }
      if (!entry->cell.IsEmpty()) {
        v8::Local<v8::Object> cell = entry->cell.NewLocal(isolate);
        cell->SetInternalField(kCellTargetIndex, v8::Undefined(isolate));
      }
      entry->ClearHandles();
    }
  }
  object_buckets_.clear();
  inserts_since_sweep_ = 0;
  cell_template_.Clear();
  cell_private_key_.Clear();
  shared_handler_.Reset();
}

void SandboxWorldObjectMirror::MirrorEntry::ClearHandles() {
  target.Clear();
  cell.Clear();
  proxy.Clear();
}

void SandboxWorldObjectMirror::MirrorEntry::Trace(Visitor* visitor) const {}

void SandboxWorldObjectMirror::ObjectBucket::Trace(Visitor* visitor) const {
  visitor->Trace(entries);
}

void SandboxWorldObjectMirror::Trace(Visitor* visitor) const {
  visitor->Trace(context_);
  visitor->Trace(object_buckets_);
  visitor->Trace(shared_handler_);
}

}  // namespace blink
