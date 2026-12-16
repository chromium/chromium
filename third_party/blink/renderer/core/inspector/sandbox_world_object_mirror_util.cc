// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/inspector/sandbox_world_object_mirror_util.h"

#include <array>
#include <string_view>
#include <utility>

#include "base/containers/span.h"
#include "base/numerics/safe_conversions.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_url.h"
#include "third_party/blink/renderer/core/inspector/sandbox_world_context.h"
#include "third_party/blink/renderer/core/inspector/sandbox_world_object_mirror.h"
#include "third_party/blink/renderer/core/url/url.h"
#include "third_party/blink/renderer/core/url/url_search_params.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/bindings/v8_throw_exception.h"
#include "third_party/blink/renderer/platform/wtf/hash_set.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"
#include "third_party/blink/renderer/platform/wtf/text/string_view.h"
#include "v8/include/v8-container.h"
#include "v8/include/v8-context.h"
#include "v8/include/v8-date.h"
#include "v8/include/v8-exception.h"
#include "v8/include/v8-function.h"
#include "v8/include/v8-isolate.h"
#include "v8/include/v8-message.h"
#include "v8/include/v8-object.h"
#include "v8/include/v8-primitive.h"
#include "v8/include/v8-regexp.h"

namespace blink::sandbox_world_object_mirror_internal {

namespace {

v8::MaybeLocal<v8::Object> GetOrCreateCellCache(v8::Isolate* isolate,
                                                v8::Local<v8::Data> cell_data) {
  v8::Local<v8::Object> cell;
  if (!UnpackCellObject(cell_data, cell)) {
    return v8::MaybeLocal<v8::Object>();
  }
  v8::Local<v8::Data> methods_data = cell->GetInternalField(kCellMethodsIndex);
  if (!methods_data.IsEmpty() && methods_data->IsValue()) {
    v8::Local<v8::Value> methods_val = methods_data.As<v8::Value>();
    if (methods_val->IsObject()) {
      return methods_val.As<v8::Object>();
    }
  }
  v8::Local<v8::Object> cache = v8::Object::New(isolate);
  cell->SetInternalField(kCellMethodsIndex, cache);
  return cache;
}

// Lazily creates and caches a method function on the proxy cell so repeated
// property reads preserve function identity (`map.get === map.get`) and avoid
// allocating a new closure on every access.
v8::MaybeLocal<v8::Function> GetOrCreateCachedMethod(
    v8::Isolate* isolate,
    v8::Local<v8::Context> ctx,
    v8::Local<v8::Data> cell_data,
    const StringView& cache_key,
    v8::FunctionCallback cb,
    int length) {
  v8::Local<v8::Object> cache;
  if (!GetOrCreateCellCache(isolate, cell_data).ToLocal(&cache)) {
    return v8::MaybeLocal<v8::Function>();
  }
  v8::Local<v8::String> key = V8AtomicString(isolate, cache_key);
  v8::Local<v8::Value> existing;
  bool has_own = false;
  if (cache->HasOwnProperty(ctx, key).To(&has_own) && has_own &&
      cache->Get(ctx, key).ToLocal(&existing) && existing->IsFunction()) {
    return existing.As<v8::Function>();
  }
  v8::Local<v8::Function> fn;
  if (!v8::Function::New(ctx, cb, cell_data, length,
                         v8::ConstructorBehavior::kThrow)
           .ToLocal(&fn)) {
    return v8::MaybeLocal<v8::Function>();
  }
  fn->SetName(key);
  if (!cache->CreateDataProperty(ctx, key, fn).FromMaybe(false)) {
    return v8::MaybeLocal<v8::Function>();
  }
  return fn;
}

void SetCachedMethod(v8::Isolate* isolate,
                     v8::Local<v8::Context> ctx,
                     v8::Local<v8::Value> cell_val,
                     const StringView& cache_key,
                     v8::FunctionCallback cb,
                     int length,
                     const v8::FunctionCallbackInfo<v8::Value>& info) {
  v8::Local<v8::Function> fn;
  if (GetOrCreateCachedMethod(isolate, ctx, cell_val, cache_key, cb, length)
          .ToLocal(&fn)) {
    info.GetReturnValue().Set(fn);
  }
}

// Lazily creates a cached named forwarder whose callback data is `[cell, prop]`
// — allocating the 2-element pair array only on a cache miss.
v8::MaybeLocal<v8::Function> GetOrCreateNamedForwarder(
    v8::Isolate* isolate,
    v8::Local<v8::Context> ctx,
    v8::Local<v8::Value> cell_val,
    const StringView& cache_key,
    v8::Local<v8::Value> prop_key,
    v8::FunctionCallback cb,
    int length) {
  v8::Local<v8::Object> cache;
  if (!GetOrCreateCellCache(isolate, cell_val).ToLocal(&cache)) {
    return v8::MaybeLocal<v8::Function>();
  }
  v8::Local<v8::String> key = V8AtomicString(isolate, cache_key);
  v8::Local<v8::Value> existing;
  bool has_own = false;
  if (cache->HasOwnProperty(ctx, key).To(&has_own) && has_own &&
      cache->Get(ctx, key).ToLocal(&existing) && existing->IsFunction()) {
    return existing.As<v8::Function>();
  }
  v8::Local<v8::Array> pair = v8::Array::New(isolate, 2);
  if (!pair->CreateDataProperty(ctx, 0, cell_val).FromMaybe(false) ||
      !pair->CreateDataProperty(ctx, 1, prop_key).FromMaybe(false)) {
    return v8::MaybeLocal<v8::Function>();
  }
  v8::Local<v8::Function> fn;
  if (!v8::Function::New(ctx, cb, pair, length, v8::ConstructorBehavior::kThrow)
           .ToLocal(&fn)) {
    return v8::MaybeLocal<v8::Function>();
  }
  fn->SetName(key);
  if (!cache->CreateDataProperty(ctx, key, fn).FromMaybe(false)) {
    return v8::MaybeLocal<v8::Function>();
  }
  return fn;
}

void SetNamedForwarder(v8::Isolate* isolate,
                       v8::Local<v8::Context> ctx,
                       v8::Local<v8::Value> cell_val,
                       const StringView& cache_key,
                       v8::Local<v8::Value> prop_key,
                       v8::FunctionCallback cb,
                       int length,
                       const v8::FunctionCallbackInfo<v8::Value>& info) {
  v8::Local<v8::Function> fn;
  if (GetOrCreateNamedForwarder(isolate, ctx, cell_val, cache_key, prop_key, cb,
                                length)
          .ToLocal(&fn)) {
    info.GetReturnValue().Set(fn);
  }
}

// Selects the snapshot stride (2 for Map, 1 for Set) and the mirrored element
// shape yielded by `LazyIteratorNextCallback` on each `.next()` step.
enum class LazyIterMode {
  // Map.prototype.entries / [Symbol.iterator]: yields mirrored `[key, value]`.
  kMapEntries,
  // Map.prototype.keys: yields each mirrored key.
  kMapKeys,
  // Map.prototype.values: yields each mirrored value.
  kMapValues,
  // Set.prototype.values / keys / [Symbol.iterator]: yields each mirrored item.
  kSetValues,
  // Set.prototype.entries: yields mirrored `[value, value]` pairs.
  kSetEntries,
};

// Distinguishes whether an iterator result object represents a yielded element
// or exhaustion (`{value: undefined, done: true}`).
enum class IteratorStepState {
  // The iterator produced a mirrored value (`done: false`).
  kYielded,
  // The iterator reached the end of its snapshot (`done: true`).
  kDone,
};

// Distinguishes Map vs. Set collection dispatch for lookup and `forEach`
// callbacks.
enum class CollectionKind {
  // Backed by a main-world `v8::Map` (`[key, value]` pairs in `AsArray()`).
  kMap,
  // Backed by a main-world `v8::Set` (single values in `AsArray()`).
  kSet,
};

constexpr bool IsMapIterMode(LazyIterMode mode) {
  switch (mode) {
    case LazyIterMode::kMapEntries:
    case LazyIterMode::kMapKeys:
    case LazyIterMode::kMapValues:
      return true;
    case LazyIterMode::kSetValues:
    case LazyIterMode::kSetEntries:
      return false;
  }
}

void SetIteratorStep(v8::Isolate* isolate,
                     v8::Local<v8::Context> ctx,
                     v8::Local<v8::Value> value,
                     IteratorStepState step_state,
                     const v8::FunctionCallbackInfo<v8::Value>& info) {
  v8::Local<v8::Object> step = v8::Object::New(isolate);
  if (!step->CreateDataProperty(ctx, V8AtomicString(isolate, "value"), value)
           .FromMaybe(false) ||
      !step->CreateDataProperty(
               ctx, V8AtomicString(isolate, "done"),
               v8::Boolean::New(isolate,
                                step_state == IteratorStepState::kDone))
           .FromMaybe(false)) {
    return;
  }
  info.GetReturnValue().Set(step);
}

v8::MaybeLocal<v8::Value> CreateMirroredPair(v8::Isolate* isolate,
                                             v8::Local<v8::Context> ctx,
                                             v8::Local<v8::Value> first,
                                             v8::Local<v8::Value> second) {
  v8::Local<v8::Array> pair = v8::Array::New(isolate, 2);
  if (!pair->CreateDataProperty(ctx, 0, first).FromMaybe(false) ||
      !pair->CreateDataProperty(ctx, 1, second).FromMaybe(false)) {
    return v8::MaybeLocal<v8::Value>();
  }
  return pair;
}

template <LazyIterMode kMode>
v8::MaybeLocal<v8::Value> MirrorLazyIterValue(
    ScriptState* state,
    v8::Local<v8::Context> main_context,
    SandboxWorldObjectMirror* mirror,
    v8::Local<v8::Array> items,
    uint32_t index) {
  v8::Isolate* isolate = state->GetIsolate();
  v8::Local<v8::Context> ctx = state->GetContext();
  if constexpr (kMode == LazyIterMode::kMapEntries) {
    v8::Local<v8::Value> raw_k;
    v8::Local<v8::Value> raw_v;
    v8::Local<v8::Value> mirrored_k;
    v8::Local<v8::Value> mirrored_v;
    if (!items->Get(ctx, index).ToLocal(&raw_k) ||
        !items->Get(ctx, index + 1).ToLocal(&raw_v) ||
        !mirror->MirrorValue(main_context, raw_k).ToLocal(&mirrored_k) ||
        !mirror->MirrorValue(main_context, raw_v).ToLocal(&mirrored_v)) {
      return v8::MaybeLocal<v8::Value>();
    }
    return CreateMirroredPair(isolate, ctx, mirrored_k, mirrored_v);
  }
  const uint32_t raw_index =
      kMode == LazyIterMode::kMapValues ? index + 1 : index;
  v8::Local<v8::Value> raw_item;
  v8::Local<v8::Value> mirrored;
  if (!items->Get(ctx, raw_index).ToLocal(&raw_item) ||
      !mirror->MirrorValue(main_context, raw_item).ToLocal(&mirrored)) {
    return v8::MaybeLocal<v8::Value>();
  }
  if constexpr (kMode == LazyIterMode::kSetEntries) {
    return CreateMirroredPair(isolate, ctx, mirrored, mirrored);
  }
  return mirrored;
}

// Advances a lazy ES iterator over a raw `Map::AsArray()` or `Set::AsArray()`
// snapshot, mirroring each entry on demand without touching mutable
// Array.prototype state.
template <LazyIterMode kMode>
void LazyIteratorNextCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  ScriptState* state = nullptr;
  SandboxWorldObjectMirror* mirror = nullptr;
  if (IsDestroyedOrMissingMirror(info, state, mirror)) {
    return;
  }
  v8::Isolate* isolate = info.GetIsolate();
  v8::Local<v8::Context> ctx = state->GetContext();
  v8::Local<v8::Object> state_cell;
  if (!UnpackCellObject(info.Data(), state_cell)) {
    return;
  }
  v8::Local<v8::Data> items_data =
      state_cell->GetInternalField(kCellTargetIndex);
  v8::Local<v8::Data> index_data = state_cell->GetInternalField(kCellKindIndex);
  if (items_data.IsEmpty() || !items_data->IsValue() || index_data.IsEmpty() ||
      !index_data->IsValue()) {
    return;
  }
  auto items_val = items_data.As<v8::Value>();
  auto index_val = index_data.As<v8::Value>();
  if (items_val->IsUndefined()) {
    SetIteratorStep(isolate, ctx, v8::Undefined(isolate),
                    IteratorStepState::kDone, info);
    return;
  }
  if (!items_val->IsArray() || !index_val->IsUint32()) {
    return;
  }
  auto items = items_val.As<v8::Array>();
  uint32_t index = index_val.As<v8::Uint32>()->Value();
  constexpr uint32_t kStep = IsMapIterMode(kMode) ? 2 : 1;

  v8::Local<v8::Context> main_context =
      mirror->Context()->GetMainWorldContextIfInitialized();
  if (main_context.IsEmpty() || index + (kStep - 1) >= items->Length()) {
    // Release the raw main-world snapshot once iteration completes.
    state_cell->SetInternalField(kCellTargetIndex, v8::Undefined(isolate));
    SetIteratorStep(isolate, ctx, v8::Undefined(isolate),
                    IteratorStepState::kDone, info);
    return;
  }

  state_cell->SetInternalField(
      kCellKindIndex, v8::Integer::NewFromUnsigned(isolate, index + kStep));

  v8::Local<v8::Value> value;
  if (MirrorLazyIterValue<kMode>(state, main_context, mirror, items, index)
          .ToLocal(&value)) {
    SetIteratorStep(isolate, ctx, value, IteratorStepState::kYielded, info);
  }
}

void IteratorSelfCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  info.GetReturnValue().Set(info.This());
}

v8::Local<v8::Value> GetSandboxIteratorPrototype(
    v8::Isolate* isolate,
    v8::Local<v8::Context> sandbox_context) {
  v8::TryCatch try_catch(isolate);
  v8::Local<v8::Value> iter_ctor;
  if (!sandbox_context->Global()
           ->Get(sandbox_context, V8AtomicString(isolate, "Iterator"))
           .ToLocal(&iter_ctor) ||
      !iter_ctor->IsObject()) {
    return v8::Local<v8::Value>();
  }
  v8::Local<v8::Value> iter_proto;
  if (!iter_ctor.As<v8::Object>()
           ->Get(sandbox_context, V8AtomicString(isolate, "prototype"))
           .ToLocal(&iter_proto) ||
      !iter_proto->IsObject()) {
    return v8::Local<v8::Value>();
  }
  return iter_proto;
}

template <LazyIterMode kMode>
v8::MaybeLocal<v8::Object> CreateLazyIterator(
    v8::Isolate* isolate,
    v8::Local<v8::Context> sandbox_context,
    SandboxWorldObjectMirror* mirror,
    v8::Local<v8::Array> raw_items) {
  v8::Local<v8::Object> iter_state;
  if (!mirror->CreateIteratorStateCell(isolate, sandbox_context, raw_items)
           .ToLocal(&iter_state)) {
    return v8::MaybeLocal<v8::Object>();
  }
  v8::Local<v8::Value> iter_proto =
      GetSandboxIteratorPrototype(isolate, sandbox_context);
  if (isolate->IsExecutionTerminating()) {
    return v8::MaybeLocal<v8::Object>();
  }
  v8::Local<v8::Object> iter =
      !iter_proto.IsEmpty()
          ? v8::Object::New(isolate, iter_proto, nullptr, nullptr, 0)
          : v8::Object::New(isolate);
  v8::Local<v8::Function> next_fn;
  if (!v8::Function::New(sandbox_context, LazyIteratorNextCallback<kMode>,
                         iter_state, 0, v8::ConstructorBehavior::kThrow)
           .ToLocal(&next_fn)) {
    return v8::MaybeLocal<v8::Object>();
  }
  v8::Local<v8::String> next_name = V8AtomicString(isolate, "next");
  next_fn->SetName(next_name);
  if (!iter->CreateDataProperty(sandbox_context, next_name, next_fn)
           .FromMaybe(false)) {
    return v8::MaybeLocal<v8::Object>();
  }
  if (iter_proto.IsEmpty()) {
    v8::Local<v8::Function> self_fn;
    if (!v8::Function::New(sandbox_context, IteratorSelfCallback,
                           v8::Local<v8::Value>(), 0,
                           v8::ConstructorBehavior::kThrow)
             .ToLocal(&self_fn) ||
        !iter->CreateDataProperty(sandbox_context,
                                  v8::Symbol::GetIterator(isolate), self_fn)
             .FromMaybe(false)) {
      return v8::MaybeLocal<v8::Object>();
    }
  }
  return iter;
}

// --- Read-only Map and Set container methods (O(1) get/has, plus forEach) ---

// Unpacks the main-world collection cell, checks that its target matches
// `collection_kind` and that the main-world context is initialized, and unwraps
// argument 0 (defaulting to `undefined`) into a raw main-world lookup key.
//
// Returns true only when all three out-parameters (`out_main_context`,
// `out_target`, and `out_raw_key`) are valid and non-empty. Returns false when
// the cell is missing/mismatched, the main-world context is uninitialized, or
// the sandbox key cannot map to any main-world object (for example, an opaque
// or newly created sandbox object); on failure, earlier out-parameters may have
// been partially populated and must be ignored by callers.
bool UnwrapCollectionLookup(const v8::FunctionCallbackInfo<v8::Value>& info,
                            SandboxWorldObjectMirror* mirror,
                            CollectionKind collection_kind,
                            v8::Local<v8::Context>& out_main_context,
                            v8::Local<v8::Object>& out_target,
                            v8::Local<v8::Value>& out_raw_key) {
  v8::Isolate* isolate = info.GetIsolate();
  TargetKind unused_kind = TargetKind::kOpaque;
  const bool matches_kind =
      collection_kind == CollectionKind::kMap
          ? (UnpackCell(info.Data(), out_target, unused_kind) &&
             out_target->IsMap())
          : (UnpackCell(info.Data(), out_target, unused_kind) &&
             out_target->IsSet());
  if (!matches_kind) {
    return false;
  }
  out_main_context = mirror->Context()->GetMainWorldContextIfInitialized();
  if (out_main_context.IsEmpty()) {
    return false;
  }
  v8::Local<v8::Value> lookup_key =
      info.Length() > 0 ? info[0] : v8::Undefined(isolate).As<v8::Value>();
  out_raw_key = mirror->UnwrapSandboxKey(isolate, lookup_key);
  return !out_raw_key.IsEmpty();
}

void MapGetCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  ScriptState* state = nullptr;
  SandboxWorldObjectMirror* mirror = nullptr;
  if (IsDestroyedOrMissingMirror(info, state, mirror)) {
    return;
  }
  v8::Local<v8::Context> main_context;
  v8::Local<v8::Object> target;
  v8::Local<v8::Value> raw_key;
  if (!UnwrapCollectionLookup(info, mirror, CollectionKind::kMap, main_context,
                              target, raw_key)) {
    info.GetReturnValue().SetUndefined();
    return;
  }
  bool is_found = false;
  v8::Local<v8::Value> raw_val = target.As<v8::Map>()->Get(raw_key, &is_found);
  if (!is_found) {
    info.GetReturnValue().SetUndefined();
    return;
  }
  v8::Local<v8::Value> mirrored;
  if (mirror->MirrorValue(main_context, raw_val).ToLocal(&mirrored)) {
    info.GetReturnValue().Set(mirrored);
  }
}

void MapHasCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  ScriptState* state = nullptr;
  SandboxWorldObjectMirror* mirror = nullptr;
  if (IsDestroyedOrMissingMirror(info, state, mirror)) {
    return;
  }
  v8::Local<v8::Context> main_context;
  v8::Local<v8::Object> target;
  v8::Local<v8::Value> raw_key;
  if (!UnwrapCollectionLookup(info, mirror, CollectionKind::kMap, main_context,
                              target, raw_key)) {
    info.GetReturnValue().Set(false);
    return;
  }
  bool is_found = false;
  target.As<v8::Map>()->Get(raw_key, &is_found);
  info.GetReturnValue().Set(is_found);
}

void SetHasCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  ScriptState* state = nullptr;
  SandboxWorldObjectMirror* mirror = nullptr;
  if (IsDestroyedOrMissingMirror(info, state, mirror)) {
    return;
  }
  v8::Local<v8::Context> main_context;
  v8::Local<v8::Object> target;
  v8::Local<v8::Value> raw_key;
  if (!UnwrapCollectionLookup(info, mirror, CollectionKind::kSet, main_context,
                              target, raw_key)) {
    info.GetReturnValue().Set(false);
    return;
  }
  // v8::Set::Has requires a context parameter per V8 API but performs pure
  // SameValueZero lookup with zero user JS execution.
  bool is_present = false;
  if (target.As<v8::Set>()->Has(main_context, raw_key).To(&is_present)) {
    info.GetReturnValue().Set(is_present);
  } else {
    info.GetReturnValue().Set(false);
  }
}

template <CollectionKind kKind>
void CollectionForEachCallback(
    const v8::FunctionCallbackInfo<v8::Value>& info) {
  constexpr bool kIsMap = (kKind == CollectionKind::kMap);
  ScriptState* state = nullptr;
  SandboxWorldObjectMirror* mirror = nullptr;
  if (IsDestroyedOrMissingMirror(info, state, mirror)) {
    return;
  }
  v8::Isolate* isolate = info.GetIsolate();
  v8::Local<v8::Context> ctx = state->GetContext();
  if (info.Length() < 1 || !info[0]->IsFunction()) {
    V8ThrowException::ThrowTypeError(
        isolate, kIsMap ? "Map.prototype.forEach callback is not a function."
                        : "Set.prototype.forEach callback is not a function.");
    return;
  }
  auto callback = info[0].As<v8::Function>();
  v8::Local<v8::Value> this_arg =
      info.Length() > 1 ? info[1] : v8::Undefined(isolate).As<v8::Value>();
  v8::Local<v8::Object> target;
  TargetKind unused_kind = TargetKind::kOpaque;
  if (!UnpackCell(info.Data(), target, unused_kind) ||
      !(kIsMap ? target->IsMap() : target->IsSet())) {
    return;
  }
  v8::Local<v8::Context> main_context =
      mirror->Context()->GetMainWorldContextIfInitialized();
  if (main_context.IsEmpty()) {
    return;
  }
  v8::Local<v8::Array> items = kIsMap ? target.As<v8::Map>()->AsArray()
                                      : target.As<v8::Set>()->AsArray();
  constexpr uint32_t kStep = kIsMap ? 2 : 1;
  uint32_t length = items->Length();
  for (uint32_t i = 0; i + (kStep - 1) < length; i += kStep) {
    v8::Local<v8::Value> raw_first;
    v8::Local<v8::Value> raw_second;
    if (!items->Get(ctx, i).ToLocal(&raw_first) ||
        (kIsMap && !items->Get(ctx, i + 1).ToLocal(&raw_second))) {
      return;
    }
    v8::Local<v8::Value> mirrored_k;
    v8::Local<v8::Value> mirrored_v;
    if (!mirror->MirrorValue(main_context, raw_first).ToLocal(&mirrored_k)) {
      return;
    }
    if constexpr (kIsMap) {
      if (!mirror->MirrorValue(main_context, raw_second).ToLocal(&mirrored_v)) {
        return;
      }
    } else {
      mirrored_v = mirrored_k;
    }
    v8::Local<v8::Value> argv[3] = {mirrored_v, mirrored_k, info.This()};
    if (callback->Call(ctx, this_arg, 3, argv).IsEmpty() ||
        !mirror->Context()->IsAlive()) {
      return;
    }
  }
}

template <LazyIterMode kMode>
void CollectionIteratorCallback(
    const v8::FunctionCallbackInfo<v8::Value>& info) {
  ScriptState* state = nullptr;
  SandboxWorldObjectMirror* mirror = nullptr;
  if (IsDestroyedOrMissingMirror(info, state, mirror)) {
    return;
  }
  v8::Isolate* isolate = info.GetIsolate();
  v8::Local<v8::Context> ctx = state->GetContext();
  v8::Local<v8::Object> target;
  TargetKind unused_kind = TargetKind::kOpaque;
  constexpr bool kIsMap = IsMapIterMode(kMode);
  const bool is_valid =
      UnpackCell(info.Data(), target, unused_kind) &&
      (kIsMap ? target->IsMap() : target->IsSet()) &&
      !mirror->Context()->GetMainWorldContextIfInitialized().IsEmpty();
  v8::Local<v8::Array> raw_items;
  if (is_valid) {
    if constexpr (kIsMap) {
      raw_items = target.As<v8::Map>()->AsArray();
    } else {
      raw_items = target.As<v8::Set>()->AsArray();
    }
  } else {
    raw_items = v8::Array::New(isolate, 0);
  }
  v8::Local<v8::Object> iter;
  if (CreateLazyIterator<kMode>(isolate, ctx, mirror, raw_items)
          .ToLocal(&iter)) {
    info.GetReturnValue().Set(iter);
  }
}

bool HandleMapStringGet(v8::Isolate* isolate,
                        v8::Local<v8::Context> ctx,
                        v8::Local<v8::Value> cell_val,
                        v8::Local<v8::Map> map,
                        const StringView& prop_name,
                        const v8::FunctionCallbackInfo<v8::Value>& info) {
  if (prop_name == "size") {
    info.GetReturnValue().Set(v8::Integer::NewFromUnsigned(
        isolate, base::checked_cast<uint32_t>(map->Size())));
    return true;
  }
  if (prop_name == "get") {
    SetCachedMethod(isolate, ctx, cell_val, "get", MapGetCallback, 1, info);
    return true;
  }
  if (prop_name == "has") {
    SetCachedMethod(isolate, ctx, cell_val, "has", MapHasCallback, 1, info);
    return true;
  }
  if (prop_name == "forEach") {
    SetCachedMethod(isolate, ctx, cell_val, "forEach",
                    CollectionForEachCallback<CollectionKind::kMap>, 1, info);
    return true;
  }
  if (prop_name == "entries") {
    SetCachedMethod(isolate, ctx, cell_val, "entries",
                    CollectionIteratorCallback<LazyIterMode::kMapEntries>, 0,
                    info);
    return true;
  }
  if (prop_name == "keys") {
    SetCachedMethod(isolate, ctx, cell_val, "keys",
                    CollectionIteratorCallback<LazyIterMode::kMapKeys>, 0,
                    info);
    return true;
  }
  if (prop_name == "values") {
    SetCachedMethod(isolate, ctx, cell_val, "values",
                    CollectionIteratorCallback<LazyIterMode::kMapValues>, 0,
                    info);
    return true;
  }
  return false;
}

bool HandleSetStringGet(v8::Isolate* isolate,
                        v8::Local<v8::Context> ctx,
                        v8::Local<v8::Value> cell_val,
                        v8::Local<v8::Set> set,
                        const StringView& prop_name,
                        const v8::FunctionCallbackInfo<v8::Value>& info) {
  if (prop_name == "size") {
    info.GetReturnValue().Set(v8::Integer::NewFromUnsigned(
        isolate, base::checked_cast<uint32_t>(set->Size())));
    return true;
  }
  if (prop_name == "has") {
    SetCachedMethod(isolate, ctx, cell_val, "has", SetHasCallback, 1, info);
    return true;
  }
  if (prop_name == "forEach") {
    SetCachedMethod(isolate, ctx, cell_val, "forEach",
                    CollectionForEachCallback<CollectionKind::kSet>, 1, info);
    return true;
  }
  if (prop_name == "values" || prop_name == "keys") {
    SetCachedMethod(isolate, ctx, cell_val, "values",
                    CollectionIteratorCallback<LazyIterMode::kSetValues>, 0,
                    info);
    return true;
  }
  if (prop_name == "entries") {
    SetCachedMethod(isolate, ctx, cell_val, "entries",
                    CollectionIteratorCallback<LazyIterMode::kSetEntries>, 0,
                    info);
    return true;
  }
  return false;
}

// --- Read-only Date, RegExp, Error, and URL handlers ---

bool IsAllowedReadOnlyDateMethod(const StringView& name) {
  return name == "getTime" || name == "valueOf" || name == "toISOString" ||
         name == "toUTCString" || name == "toJSON" || name == "toString" ||
         name == "toDateString" || name == "toTimeString" ||
         name == "toLocaleString" || name == "toLocaleDateString" ||
         name == "toLocaleTimeString" || name == "getFullYear" ||
         name == "getMonth" || name == "getDate" || name == "getDay" ||
         name == "getHours" || name == "getMinutes" || name == "getSeconds" ||
         name == "getMilliseconds" || name == "getUTCFullYear" ||
         name == "getUTCMonth" || name == "getUTCDate" || name == "getUTCDay" ||
         name == "getUTCHours" || name == "getUTCMinutes" ||
         name == "getUTCSeconds" || name == "getUTCMilliseconds" ||
         name == "getTimezoneOffset";
}

void DateToPrimitiveCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  ScriptState* state = nullptr;
  SandboxWorldObjectMirror* mirror = nullptr;
  if (IsDestroyedOrMissingMirror(info, state, mirror)) {
    return;
  }
  v8::Isolate* isolate = info.GetIsolate();
  v8::Local<v8::Context> ctx = state->GetContext();
  v8::Local<v8::Object> target;
  TargetKind kind = TargetKind::kOpaque;
  if (!UnpackCell(info.Data(), target, kind) || !target->IsDate()) {
    return;
  }
  double ms = target.As<v8::Date>()->ValueOf();
  v8::Local<v8::Value> copy_date;
  if (!v8::Date::New(ctx, ms).ToLocal(&copy_date) || !copy_date->IsObject()) {
    return;
  }
  v8::Local<v8::Value> method_val;
  if (!copy_date.As<v8::Object>()
           ->Get(ctx, v8::Symbol::GetToPrimitive(isolate))
           .ToLocal(&method_val) ||
      !method_val->IsFunction()) {
    return;
  }
  v8::Local<v8::Value> arg =
      info.Length() > 0 ? info[0] : v8::Undefined(isolate).As<v8::Value>();
  v8::Local<v8::Value> result;
  if (method_val.As<v8::Function>()
          ->Call(ctx, copy_date, 1, &arg)
          .ToLocal(&result)) {
    info.GetReturnValue().Set(result);
  }
}

// Forwarder for read-only Date.prototype methods: constructs a fresh sandbox
// v8::Date with the main-world Date's timestamp so main-world JS never executes
// and main-world Date state can never be mutated.
void DateMethodForwarderCallback(
    const v8::FunctionCallbackInfo<v8::Value>& info) {
  ScriptState* state = nullptr;
  SandboxWorldObjectMirror* mirror = nullptr;
  if (IsDestroyedOrMissingMirror(info, state, mirror)) {
    return;
  }
  v8::Local<v8::Context> ctx = state->GetContext();
  v8::Local<v8::Data> data = info.Data();
  if (data.IsEmpty() || !data->IsValue()) {
    return;
  }
  v8::Local<v8::Value> data_val = data.As<v8::Value>();
  if (!data_val->IsArray()) {
    return;
  }
  v8::Local<v8::Array> pair = data_val.As<v8::Array>();
  v8::Local<v8::Value> cell_val;
  v8::Local<v8::Value> name_val;
  if (!pair->Get(ctx, 0).ToLocal(&cell_val) ||
      !pair->Get(ctx, 1).ToLocal(&name_val) || !name_val->IsString()) {
    return;
  }
  v8::Local<v8::Object> target;
  TargetKind kind = TargetKind::kOpaque;
  if (!UnpackCell(cell_val, target, kind) || !target->IsDate()) {
    return;
  }
  double ms = target.As<v8::Date>()->ValueOf();
  v8::Local<v8::Value> copy_date;
  if (!v8::Date::New(ctx, ms).ToLocal(&copy_date) || !copy_date->IsObject()) {
    return;
  }
  v8::Local<v8::Value> method_val;
  if (!copy_date.As<v8::Object>()
           ->Get(ctx, name_val.As<v8::String>())
           .ToLocal(&method_val) ||
      !method_val->IsFunction()) {
    return;
  }
  Vector<v8::Local<v8::Value>> args;
  args.ReserveInitialCapacity(info.Length());
  for (int i = 0; i < info.Length(); ++i) {
    args.push_back(info[i]);
  }
  v8::Local<v8::Value> result;
  if (method_val.As<v8::Function>()
          ->Call(ctx, copy_date, static_cast<int>(args.size()), args.data())
          .ToLocal(&result)) {
    info.GetReturnValue().Set(result);
  }
}

// Reads the sandbox-local `lastIndex` cached on `cell_data`, seeding lazily
// from main-world `main_re.lastIndex` on first access so global/sticky RegExp
// iteration advances and terminates without mutating the main world.
double GetSandboxRegExpLastIndex(v8::Isolate* isolate,
                                 v8::Local<v8::Context> ctx,
                                 v8::Local<v8::Context> main_context,
                                 const SandboxWorldObjectMirror* mirror,
                                 v8::Local<v8::Data> cell_data,
                                 v8::Local<v8::Object> main_re) {
  v8::Local<v8::Object> cache;
  v8::Local<v8::String> key = V8AtomicString(isolate, "__lastIndex__");
  if (GetOrCreateCellCache(isolate, cell_data).ToLocal(&cache)) {
    bool has_own = false;
    v8::Local<v8::Value> existing;
    if (cache->HasOwnProperty(ctx, key).To(&has_own) && has_own &&
        cache->Get(ctx, key).ToLocal(&existing) && existing->IsNumber()) {
      return existing.As<v8::Number>()->Value();
    }
  }
  double initial = 0;
  if (!main_context.IsEmpty()) {
    v8::Local<v8::Value> raw_li;
    if (mirror->TryReadOwnDataProperty(isolate, main_context, main_re,
                                       V8AtomicString(isolate, "lastIndex"),
                                       raw_li) &&
        raw_li->IsNumber()) {
      initial = raw_li.As<v8::Number>()->Value();
    }
  }
  if (!cache.IsEmpty()) {
    cache->CreateDataProperty(ctx, key, v8::Number::New(isolate, initial))
        .FromMaybe(false);
  }
  return initial;
}

void SetSandboxRegExpLastIndex(v8::Isolate* isolate,
                               v8::Local<v8::Context> ctx,
                               v8::Local<v8::Data> cell_data,
                               double value) {
  v8::Local<v8::Object> cache;
  if (GetOrCreateCellCache(isolate, cell_data).ToLocal(&cache)) {
    cache
        ->CreateDataProperty(ctx, V8AtomicString(isolate, "__lastIndex__"),
                             v8::Number::New(isolate, value))
        .FromMaybe(false);
  }
}

v8::Local<v8::Value> GetWellKnownSymbolByName(v8::Isolate* isolate,
                                              v8::Local<v8::Context> ctx,
                                              const StringView& name) {
  v8::Local<v8::Value> sym_ctor;
  v8::Local<v8::Value> sym_val;
  if (ctx->Global()
          ->Get(ctx, V8AtomicString(isolate, "Symbol"))
          .ToLocal(&sym_ctor) &&
      sym_ctor->IsObject() &&
      sym_ctor.As<v8::Object>()
          ->Get(ctx, V8AtomicString(isolate, name))
          .ToLocal(&sym_val) &&
      sym_val->IsSymbol()) {
    return sym_val;
  }
  return v8::Local<v8::Value>();
}

void RegExpSymbolForwarderCallback(
    const v8::FunctionCallbackInfo<v8::Value>& info) {
  ScriptState* state = nullptr;
  SandboxWorldObjectMirror* mirror = nullptr;
  if (IsDestroyedOrMissingMirror(info, state, mirror)) {
    return;
  }
  v8::Isolate* isolate = info.GetIsolate();
  v8::Local<v8::Context> ctx = state->GetContext();
  v8::Local<v8::Data> data = info.Data();
  if (data.IsEmpty() || !data->IsValue()) {
    return;
  }
  v8::Local<v8::Value> data_val = data.As<v8::Value>();
  if (!data_val->IsArray()) {
    return;
  }
  v8::Local<v8::Array> pair = data_val.As<v8::Array>();
  v8::Local<v8::Value> cell_val;
  v8::Local<v8::Value> sym_val;
  if (!pair->Get(ctx, 0).ToLocal(&cell_val) ||
      !pair->Get(ctx, 1).ToLocal(&sym_val) || !sym_val->IsSymbol()) {
    return;
  }
  v8::Local<v8::Object> target;
  TargetKind kind = TargetKind::kOpaque;
  if (!UnpackCell(cell_val, target, kind) || !target->IsRegExp()) {
    return;
  }
  v8::Local<v8::RegExp> main_re = target.As<v8::RegExp>();
  v8::RegExp::Flags flags = main_re->GetFlags();
  v8::Local<v8::RegExp> copy_re;
  if (!v8::RegExp::New(ctx, main_re->GetSource(), flags).ToLocal(&copy_re)) {
    return;
  }
  v8::Local<v8::Context> main_context =
      mirror->Context()->GetMainWorldContextIfInitialized();
  double last_index = GetSandboxRegExpLastIndex(isolate, ctx, main_context,
                                                mirror, cell_val, main_re);
  copy_re
      ->Set(ctx, V8AtomicString(isolate, "lastIndex"),
            v8::Number::New(isolate, last_index))
      .FromMaybe(false);
  v8::Local<v8::Value> method_val;
  if (!copy_re->Get(ctx, sym_val.As<v8::Symbol>()).ToLocal(&method_val) ||
      !method_val->IsFunction()) {
    return;
  }
  Vector<v8::Local<v8::Value>> args;
  args.ReserveInitialCapacity(info.Length());
  for (int i = 0; i < info.Length(); ++i) {
    args.push_back(info[i]);
  }
  v8::Local<v8::Value> result;
  if (!method_val.As<v8::Function>()
           ->Call(ctx, copy_re, static_cast<int>(args.size()), args.data())
           .ToLocal(&result)) {
    return;
  }
  if (flags & (v8::RegExp::kGlobal | v8::RegExp::kSticky)) {
    v8::Local<v8::Value> updated_li;
    if (copy_re->Get(ctx, V8AtomicString(isolate, "lastIndex"))
            .ToLocal(&updated_li) &&
        updated_li->IsNumber()) {
      SetSandboxRegExpLastIndex(isolate, ctx, cell_val,
                                updated_li.As<v8::Number>()->Value());
    }
  }
  info.GetReturnValue().Set(result);
}

String FormatRegExpFlags(v8::RegExp::Flags flags) {
  StringBuilder sb;
  if (flags & v8::RegExp::kHasIndices) {
    sb.Append('d');
  }
  if (flags & v8::RegExp::kGlobal) {
    sb.Append('g');
  }
  if (flags & v8::RegExp::kIgnoreCase) {
    sb.Append('i');
  }
  if (flags & v8::RegExp::kMultiline) {
    sb.Append('m');
  }
  if (flags & v8::RegExp::kDotAll) {
    sb.Append('s');
  }
  if (flags & v8::RegExp::kUnicode) {
    sb.Append('u');
  }
  if (flags & v8::RegExp::kUnicodeSets) {
    sb.Append('v');
  }
  if (flags & v8::RegExp::kSticky) {
    sb.Append('y');
  }
  return sb.ToString();
}

void RegExpToStringCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  ScriptState* state = nullptr;
  SandboxWorldObjectMirror* mirror = nullptr;
  if (IsDestroyedOrMissingMirror(info, state, mirror)) {
    return;
  }
  v8::Isolate* isolate = info.GetIsolate();
  v8::Local<v8::Object> target;
  TargetKind kind = TargetKind::kOpaque;
  if (!UnpackCell(info.Data(), target, kind) || !target->IsRegExp()) {
    return;
  }
  v8::Local<v8::RegExp> re = target.As<v8::RegExp>();
  StringBuilder sb;
  sb.Append('/');
  sb.Append(ToCoreString(isolate, re->GetSource()));
  sb.Append('/');
  sb.Append(FormatRegExpFlags(re->GetFlags()));
  info.GetReturnValue().Set(V8String(isolate, sb.ToString()));
}

template <bool kIsTest>
void RegExpMatchCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  ScriptState* state = nullptr;
  SandboxWorldObjectMirror* mirror = nullptr;
  if (IsDestroyedOrMissingMirror(info, state, mirror)) {
    return;
  }
  v8::Isolate* isolate = info.GetIsolate();
  v8::Local<v8::Context> ctx = state->GetContext();
  v8::Local<v8::Object> target;
  TargetKind kind = TargetKind::kOpaque;
  if (!UnpackCell(info.Data(), target, kind) || !target->IsRegExp()) {
    return;
  }
  v8::Local<v8::RegExp> main_re = target.As<v8::RegExp>();
  v8::RegExp::Flags flags = main_re->GetFlags();
  // Run against a fresh sandbox RegExp copy seeded from sandbox-local
  // lastIndex so loops advance and terminate while main-world lastIndex and
  // global RegExp state are never mutated.
  v8::Local<v8::RegExp> copy_re;
  if (!v8::RegExp::New(ctx, main_re->GetSource(), flags).ToLocal(&copy_re)) {
    return;
  }
  v8::Local<v8::Context> main_context =
      mirror->Context()->GetMainWorldContextIfInitialized();
  double last_index = GetSandboxRegExpLastIndex(isolate, ctx, main_context,
                                                mirror, info.Data(), main_re);
  copy_re
      ->Set(ctx, V8AtomicString(isolate, "lastIndex"),
            v8::Number::New(isolate, last_index))
      .FromMaybe(false);
  v8::Local<v8::Value> input_val =
      info.Length() > 0 ? info[0] : v8::Undefined(isolate).As<v8::Value>();
  v8::Local<v8::String> subject;
  if (!input_val->ToString(ctx).ToLocal(&subject)) {
    return;
  }
  v8::Local<v8::Value> exec_result;
  if (!copy_re->Exec(ctx, subject).ToLocal(&exec_result)) {
    return;
  }
  if (flags & (v8::RegExp::kGlobal | v8::RegExp::kSticky)) {
    v8::Local<v8::Value> updated_li;
    if (copy_re->Get(ctx, V8AtomicString(isolate, "lastIndex"))
            .ToLocal(&updated_li) &&
        updated_li->IsNumber()) {
      SetSandboxRegExpLastIndex(isolate, ctx, info.Data(),
                                updated_li.As<v8::Number>()->Value());
    }
  }
  if constexpr (kIsTest) {
    info.GetReturnValue().Set(!exec_result->IsNull());
  } else {
    info.GetReturnValue().Set(exec_result);
  }
}

bool IsBuiltInErrorConstructorName(const StringView& name) {
  return name == "Error" || name == "TypeError" || name == "RangeError" ||
         name == "SyntaxError" || name == "ReferenceError" ||
         name == "URIError" || name == "EvalError" ||
         name == "AggregateError" || name == "DOMException";
}

String FormatErrorName(v8::Isolate* isolate,
                       v8::Local<v8::Context> main_context,
                       const SandboxWorldObjectMirror* mirror,
                       v8::Local<v8::Object> error_obj) {
  v8::Local<v8::Value> own_name;
  if (mirror->TryReadOwnDataProperty(isolate, main_context, error_obj,
                                     V8AtomicString(isolate, "name"),
                                     own_name) &&
      own_name->IsString()) {
    return ToCoreString(isolate, own_name.As<v8::String>());
  }
  v8::Local<v8::String> ctor_name = error_obj->GetConstructorName();
  if (!ctor_name.IsEmpty() && ctor_name->Length() > 0) {
    String name = ToCoreString(isolate, ctor_name);
    if (IsBuiltInErrorConstructorName(name)) {
      return name;
    }
  }
  return "Error";
}

String FormatErrorMessage(v8::Isolate* isolate,
                          v8::Local<v8::Context> main_context,
                          const SandboxWorldObjectMirror* mirror,
                          v8::Local<v8::Object> error_obj) {
  v8::Local<v8::Value> own_msg;
  if (mirror->TryReadOwnDataProperty(isolate, main_context, error_obj,
                                     V8AtomicString(isolate, "message"),
                                     own_msg) &&
      own_msg->IsString()) {
    return ToCoreString(isolate, own_msg.As<v8::String>());
  }
  return g_empty_string;
}

// Formats a main-world Error's internal V8 StackTrace without executing any
// user-defined Error.prepareStackTrace callback. Note:
// v8::Exception::GetStackTrace() returns frames only when V8 detailed stack
// trace capture is enabled (e.g. via inspector Runtime.enable /
// SetCaptureStackTraceForUncaughtExceptions); otherwise, errors without an
// already-materialized own `stack` string format as the header line only.
String FormatErrorStack(v8::Isolate* isolate,
                        v8::Local<v8::Context> main_context,
                        const SandboxWorldObjectMirror* mirror,
                        v8::Local<v8::Object> error_obj) {
  v8::Local<v8::Value> own_stack;
  if (mirror->TryReadOwnDataProperty(isolate, main_context, error_obj,
                                     V8AtomicString(isolate, "stack"),
                                     own_stack) &&
      own_stack->IsString()) {
    return ToCoreString(isolate, own_stack.As<v8::String>());
  }
  String name = FormatErrorName(isolate, main_context, mirror, error_obj);
  String message = FormatErrorMessage(isolate, main_context, mirror, error_obj);
  StringBuilder sb;
  sb.Append(name);
  if (!message.empty()) {
    sb.Append(": ");
    sb.Append(message);
  }
  v8::Local<v8::StackTrace> trace = v8::Exception::GetStackTrace(error_obj);
  if (!trace.IsEmpty()) {
    int frame_count = trace->GetFrameCount();
    for (int i = 0; i < frame_count; ++i) {
      v8::Local<v8::StackFrame> frame = trace->GetFrame(isolate, i);
      if (frame.IsEmpty()) {
        continue;
      }
      sb.Append("\n    at ");
      v8::Local<v8::String> fn_name = frame->GetFunctionName();
      bool has_fn = !fn_name.IsEmpty() && fn_name->Length() > 0;
      if (has_fn) {
        sb.Append(ToCoreString(isolate, fn_name));
        sb.Append(" (");
      }
      v8::Local<v8::String> script_name = frame->GetScriptNameOrSourceURL();
      if (!script_name.IsEmpty() && script_name->Length() > 0) {
        sb.Append(ToCoreString(isolate, script_name));
      } else {
        sb.Append("<anonymous>");
      }
      int line = frame->GetLineNumber();
      int col = frame->GetColumn();
      if (line != v8::Message::kNoLineNumberInfo) {
        sb.Append(':');
        sb.AppendNumber(line);
        if (col != v8::Message::kNoColumnInfo) {
          sb.Append(':');
          sb.AppendNumber(col);
        }
      }
      if (has_fn) {
        sb.Append(')');
      }
    }
  }
  return sb.ToString();
}

void ErrorToStringCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  ScriptState* state = nullptr;
  SandboxWorldObjectMirror* mirror = nullptr;
  if (IsDestroyedOrMissingMirror(info, state, mirror)) {
    return;
  }
  v8::Isolate* isolate = info.GetIsolate();
  v8::Local<v8::Object> target;
  TargetKind kind = TargetKind::kOpaque;
  if (!UnpackCell(info.Data(), target, kind)) {
    return;
  }
  v8::Local<v8::Context> main_context =
      mirror->Context()->GetMainWorldContextIfInitialized();
  if (main_context.IsEmpty()) {
    return;
  }
  String name = FormatErrorName(isolate, main_context, mirror, target);
  String message = FormatErrorMessage(isolate, main_context, mirror, target);
  if (message.empty()) {
    info.GetReturnValue().Set(V8String(isolate, name));
    return;
  }
  StringBuilder sb;
  sb.Append(name);
  sb.Append(": ");
  sb.Append(message);
  info.GetReturnValue().Set(V8String(isolate, sb.ToString()));
}

void URLToStringCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  ScriptState* state = nullptr;
  SandboxWorldObjectMirror* mirror = nullptr;
  if (IsDestroyedOrMissingMirror(info, state, mirror)) {
    return;
  }
  v8::Isolate* isolate = info.GetIsolate();
  v8::Local<v8::Object> target;
  TargetKind unused_kind = TargetKind::kOpaque;
  if (!UnpackCell(info.Data(), target, unused_kind)) {
    return;
  }
  if (URL* url = V8URL::ToWrappable(isolate, target)) {
    info.GetReturnValue().Set(V8String(isolate, url->href()));
  }
}

String TryGetURLStringProperty(URL* url, const StringView& prop_name) {
  if (prop_name == "href") {
    return url->href();
  }
  if (prop_name == "origin") {
    return url->origin();
  }
  if (prop_name == "protocol") {
    return url->protocol();
  }
  if (prop_name == "username") {
    return url->username();
  }
  if (prop_name == "password") {
    return url->password();
  }
  if (prop_name == "host") {
    return url->host();
  }
  if (prop_name == "hostname") {
    return url->hostname();
  }
  if (prop_name == "port") {
    return url->port();
  }
  if (prop_name == "pathname") {
    return url->pathname();
  }
  if (prop_name == "search") {
    return url->search();
  }
  if (prop_name == "hash") {
    return url->hash();
  }
  return String();
}

constexpr auto kURLOwnKeys = std::to_array<std::string_view>({
    "href",
    "origin",
    "protocol",
    "username",
    "password",
    "host",
    "hostname",
    "port",
    "pathname",
    "search",
    "searchParams",
    "hash",
});

void SearchParamsGetCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  v8::Isolate* isolate = info.GetIsolate();
  v8::Local<v8::Context> ctx = isolate->GetCurrentContext();
  if (info.Length() < 1 || !info.Data()->IsValue()) {
    info.GetReturnValue().SetNull();
    return;
  }
  v8::Local<v8::Value> data_val = info.Data().As<v8::Value>();
  if (!data_val->IsArray()) {
    info.GetReturnValue().SetNull();
    return;
  }
  v8::Local<v8::String> name;
  if (!info[0]->ToString(ctx).ToLocal(&name)) {
    return;
  }
  v8::Local<v8::Array> flat = data_val.As<v8::Array>();
  uint32_t len = flat->Length();
  for (uint32_t i = 0; i + 1 < len; i += 2) {
    v8::Local<v8::Value> param_key;
    v8::Local<v8::Value> param_value;
    if (flat->Get(ctx, i).ToLocal(&param_key) &&
        param_key->StrictEquals(name) &&
        flat->Get(ctx, i + 1).ToLocal(&param_value)) {
      info.GetReturnValue().Set(param_value);
      return;
    }
  }
  info.GetReturnValue().SetNull();
}

void SearchParamsGetAllCallback(
    const v8::FunctionCallbackInfo<v8::Value>& info) {
  v8::Isolate* isolate = info.GetIsolate();
  v8::Local<v8::Context> ctx = isolate->GetCurrentContext();
  v8::Local<v8::Array> out = v8::Array::New(isolate, 0);
  if (info.Length() < 1 || !info.Data()->IsValue()) {
    info.GetReturnValue().Set(out);
    return;
  }
  v8::Local<v8::Value> data_val = info.Data().As<v8::Value>();
  if (!data_val->IsArray()) {
    info.GetReturnValue().Set(out);
    return;
  }
  v8::Local<v8::String> name;
  if (!info[0]->ToString(ctx).ToLocal(&name)) {
    return;
  }
  v8::Local<v8::Array> flat = data_val.As<v8::Array>();
  uint32_t len = flat->Length();
  uint32_t idx = 0;
  for (uint32_t i = 0; i + 1 < len; i += 2) {
    v8::Local<v8::Value> param_key;
    v8::Local<v8::Value> param_value;
    if (flat->Get(ctx, i).ToLocal(&param_key) &&
        param_key->StrictEquals(name) &&
        flat->Get(ctx, i + 1).ToLocal(&param_value)) {
      if (!out->CreateDataProperty(ctx, idx++, param_value).FromMaybe(false)) {
        return;
      }
    }
  }
  info.GetReturnValue().Set(out);
}

void SearchParamsHasCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  v8::Isolate* isolate = info.GetIsolate();
  v8::Local<v8::Context> ctx = isolate->GetCurrentContext();
  if (info.Length() < 1 || !info.Data()->IsValue()) {
    info.GetReturnValue().Set(false);
    return;
  }
  v8::Local<v8::Value> data_val = info.Data().As<v8::Value>();
  if (!data_val->IsArray()) {
    info.GetReturnValue().Set(false);
    return;
  }
  v8::Local<v8::String> name;
  if (!info[0]->ToString(ctx).ToLocal(&name)) {
    return;
  }
  bool should_check_val = info.Length() >= 2 && !info[1]->IsUndefined();
  v8::Local<v8::String> expected_val;
  if (should_check_val && !info[1]->ToString(ctx).ToLocal(&expected_val)) {
    return;
  }
  v8::Local<v8::Array> flat = data_val.As<v8::Array>();
  uint32_t len = flat->Length();
  for (uint32_t i = 0; i + 1 < len; i += 2) {
    v8::Local<v8::Value> param_key;
    v8::Local<v8::Value> param_value;
    if (flat->Get(ctx, i).ToLocal(&param_key) &&
        param_key->StrictEquals(name)) {
      if (!should_check_val || (flat->Get(ctx, i + 1).ToLocal(&param_value) &&
                                param_value->StrictEquals(expected_val))) {
        info.GetReturnValue().Set(true);
        return;
      }
    }
  }
  info.GetReturnValue().Set(false);
}

void SearchParamsToStringCallback(
    const v8::FunctionCallbackInfo<v8::Value>& info) {
  if (!info.Data()->IsValue()) {
    return;
  }
  v8::Local<v8::Value> data_val = info.Data().As<v8::Value>();
  if (data_val->IsString()) {
    info.GetReturnValue().Set(data_val);
  }
}

template <LazyIterMode kMode>
void SearchParamsIteratorCallback(
    const v8::FunctionCallbackInfo<v8::Value>& info) {
  ScriptState* state = nullptr;
  SandboxWorldObjectMirror* mirror = nullptr;
  if (IsDestroyedOrMissingMirror(info, state, mirror)) {
    return;
  }
  v8::Isolate* isolate = info.GetIsolate();
  v8::Local<v8::Context> ctx = state->GetContext();
  v8::Local<v8::Array> flat;
  if (info.Data()->IsValue() && info.Data().As<v8::Value>()->IsArray()) {
    flat = info.Data().As<v8::Value>().As<v8::Array>();
  } else {
    flat = v8::Array::New(isolate, 0);
  }
  v8::Local<v8::Object> iter;
  if (CreateLazyIterator<kMode>(isolate, ctx, mirror, flat).ToLocal(&iter)) {
    info.GetReturnValue().Set(iter);
  }
}

// Builds a frozen read-only URLSearchParams-compatible snapshot directly from
// `url->Url().Query()` without mutating the main-world URL's lazy
// `search_params_`.
v8::MaybeLocal<v8::Object> CreateReadOnlySearchParams(
    v8::Isolate* isolate,
    v8::Local<v8::Context> ctx,
    const String& query) {
  auto* parsed = MakeGarbageCollected<URLSearchParams>(query);
  const Vector<std::pair<String, String>>& params = parsed->Params();
  v8::Local<v8::Array> flat =
      v8::Array::New(isolate, base::checked_cast<int>(params.size() * 2));
  uint32_t idx = 0;
  for (const auto& [key, value] : params) {
    if (!flat->CreateDataProperty(ctx, idx++, V8String(isolate, key))
             .FromMaybe(false) ||
        !flat->CreateDataProperty(ctx, idx++, V8String(isolate, value))
             .FromMaybe(false)) {
      return v8::MaybeLocal<v8::Object>();
    }
  }
  v8::Local<v8::Object> obj = v8::Object::New(isolate);
  auto AddFn = [&](const StringView& name, v8::FunctionCallback cb, int length,
                   v8::Local<v8::Value> data) -> bool {
    v8::Local<v8::Function> fn;
    v8::Local<v8::String> fn_name = V8AtomicString(isolate, name);
    if (!v8::Function::New(ctx, cb, data, length,
                           v8::ConstructorBehavior::kThrow)
             .ToLocal(&fn)) {
      return false;
    }
    fn->SetName(fn_name);
    return obj->CreateDataProperty(ctx, fn_name, fn).FromMaybe(false);
  };
  v8::Local<v8::Function> iter_fn;
  if (!obj->CreateDataProperty(
              ctx, V8AtomicString(isolate, "size"),
              v8::Integer::NewFromUnsigned(
                  isolate, base::checked_cast<uint32_t>(params.size())))
           .FromMaybe(false) ||
      !AddFn("get", SearchParamsGetCallback, 1, flat) ||
      !AddFn("getAll", SearchParamsGetAllCallback, 1, flat) ||
      !AddFn("has", SearchParamsHasCallback, 1, flat) ||
      !AddFn("toString", SearchParamsToStringCallback, 0,
             V8String(isolate, parsed->toString())) ||
      !AddFn("entries", SearchParamsIteratorCallback<LazyIterMode::kMapEntries>,
             0, flat) ||
      !AddFn("keys", SearchParamsIteratorCallback<LazyIterMode::kMapKeys>, 0,
             flat) ||
      !AddFn("values", SearchParamsIteratorCallback<LazyIterMode::kMapValues>,
             0, flat) ||
      !v8::Function::New(
           ctx, SearchParamsIteratorCallback<LazyIterMode::kMapEntries>, flat,
           0, v8::ConstructorBehavior::kThrow)
           .ToLocal(&iter_fn) ||
      !obj->CreateDataProperty(ctx, v8::Symbol::GetIterator(isolate), iter_fn)
           .FromMaybe(false) ||
      !obj->SetIntegrityLevel(ctx, v8::IntegrityLevel::kFrozen)
           .FromMaybe(false)) {
    return v8::MaybeLocal<v8::Object>();
  }
  return obj;
}

bool HandleRegExpStringGet(v8::Isolate* isolate,
                           v8::Local<v8::Context> ctx,
                           v8::Local<v8::Context> main_context,
                           SandboxWorldObjectMirror* mirror,
                           v8::Local<v8::Value> cell_val,
                           v8::Local<v8::RegExp> re,
                           const StringView& prop_name,
                           const v8::FunctionCallbackInfo<v8::Value>& info) {
  v8::RegExp::Flags flags = re->GetFlags();
  if (prop_name == "lastIndex") {
    double last_index = GetSandboxRegExpLastIndex(isolate, ctx, main_context,
                                                  mirror, cell_val, re);
    info.GetReturnValue().Set(v8::Number::New(isolate, last_index));
    return true;
  }
  if (prop_name == "source") {
    info.GetReturnValue().Set(re->GetSource());
    return true;
  }
  if (prop_name == "flags") {
    info.GetReturnValue().Set(V8String(isolate, FormatRegExpFlags(flags)));
    return true;
  }
  v8::RegExp::Flags flag_bit = v8::RegExp::kNone;
  if (prop_name == "global") {
    flag_bit = v8::RegExp::kGlobal;
  } else if (prop_name == "ignoreCase") {
    flag_bit = v8::RegExp::kIgnoreCase;
  } else if (prop_name == "multiline") {
    flag_bit = v8::RegExp::kMultiline;
  } else if (prop_name == "dotAll") {
    flag_bit = v8::RegExp::kDotAll;
  } else if (prop_name == "unicode") {
    flag_bit = v8::RegExp::kUnicode;
  } else if (prop_name == "unicodeSets") {
    flag_bit = v8::RegExp::kUnicodeSets;
  } else if (prop_name == "sticky") {
    flag_bit = v8::RegExp::kSticky;
  } else if (prop_name == "hasIndices") {
    flag_bit = v8::RegExp::kHasIndices;
  }
  if (flag_bit != v8::RegExp::kNone) {
    info.GetReturnValue().Set(static_cast<bool>(flags & flag_bit));
    return true;
  }
  if (prop_name == "toString") {
    SetCachedMethod(isolate, ctx, cell_val, "toString", RegExpToStringCallback,
                    0, info);
    return true;
  }
  if (prop_name == "test") {
    SetCachedMethod(isolate, ctx, cell_val, "test", RegExpMatchCallback<true>,
                    1, info);
    return true;
  }
  if (prop_name == "exec") {
    SetCachedMethod(isolate, ctx, cell_val, "exec", RegExpMatchCallback<false>,
                    1, info);
    return true;
  }
  return false;
}

bool HandleErrorStringGet(v8::Isolate* isolate,
                          v8::Local<v8::Context> ctx,
                          v8::Local<v8::Context> main_context,
                          SandboxWorldObjectMirror* mirror,
                          v8::Local<v8::Value> cell_val,
                          v8::Local<v8::Object> main_target,
                          const StringView& prop_name,
                          const v8::FunctionCallbackInfo<v8::Value>& info) {
  String formatted;
  if (prop_name == "stack") {
    formatted = FormatErrorStack(isolate, main_context, mirror, main_target);
  } else if (prop_name == "name") {
    formatted = FormatErrorName(isolate, main_context, mirror, main_target);
  } else if (prop_name == "message") {
    formatted = FormatErrorMessage(isolate, main_context, mirror, main_target);
  }
  if (!formatted.IsNull()) {
    info.GetReturnValue().Set(V8String(isolate, formatted));
    return true;
  }
  if (prop_name == "toString") {
    SetCachedMethod(isolate, ctx, cell_val, "toString", ErrorToStringCallback,
                    0, info);
    return true;
  }
  return false;
}

bool HandleURLStringGet(v8::Isolate* isolate,
                        v8::Local<v8::Context> ctx,
                        v8::Local<v8::Value> cell_val,
                        URL* url,
                        const StringView& prop_name,
                        const v8::FunctionCallbackInfo<v8::Value>& info) {
  if (String prop_val = TryGetURLStringProperty(url, prop_name);
      !prop_val.IsNull()) {
    info.GetReturnValue().Set(V8String(isolate, prop_val));
    return true;
  }
  if (prop_name == "searchParams") {
    v8::Local<v8::Object> search_params;
    if (CreateReadOnlySearchParams(isolate, ctx, url->Url().Query().ToString())
            .ToLocal(&search_params)) {
      info.GetReturnValue().Set(search_params);
    }
    return true;
  }
  if (prop_name == "toString" || prop_name == "toJSON") {
    SetCachedMethod(isolate, ctx, cell_val, "toString", URLToStringCallback, 0,
                    info);
    return true;
  }
  return false;
}

}  // namespace

void SetDescriptor(v8::Isolate* isolate,
                   v8::Local<v8::Context> ctx,
                   const v8::FunctionCallbackInfo<v8::Value>& info,
                   v8::Local<v8::Value> value,
                   PropertyDescriptorFlags flags) {
  v8::Local<v8::Object> desc = v8::Object::New(isolate);
  if (!desc->CreateDataProperty(ctx, V8AtomicString(isolate, "value"), value)
           .FromMaybe(false) ||
      !desc->CreateDataProperty(ctx, V8AtomicString(isolate, "writable"),
                                v8::Boolean::New(isolate, flags.writable))
           .FromMaybe(false) ||
      !desc->CreateDataProperty(ctx, V8AtomicString(isolate, "enumerable"),
                                v8::Boolean::New(isolate, flags.enumerable))
           .FromMaybe(false) ||
      !desc->CreateDataProperty(ctx, V8AtomicString(isolate, "configurable"),
                                v8::Boolean::New(isolate, flags.configurable))
           .FromMaybe(false)) {
    return;
  }
  info.GetReturnValue().Set(desc);
}

bool IsDestroyedOrMissingMirror(const v8::FunctionCallbackInfo<v8::Value>& info,
                                ScriptState*& out_state,
                                SandboxWorldObjectMirror*& out_mirror) {
  out_state = ScriptState::ForCurrentRealm(info);
  SandboxWorldContext* context = SandboxWorldContext::From(out_state);
  if (!context || !context->IsAlive() || !context->ObjectMirror()) {
    V8ThrowException::ThrowTypeError(
        info.GetIsolate(), SandboxWorldContext::kDestroyedWorldMessage);
    return true;
  }
  out_mirror = context->ObjectMirror();
  return false;
}

bool UnpackCellObject(v8::Local<v8::Data> data,
                      v8::Local<v8::Object>& out_cell) {
  if (data.IsEmpty() || !data->IsValue()) {
    return false;
  }
  v8::Local<v8::Value> value = data.As<v8::Value>();
  if (!value->IsObject()) {
    return false;
  }
  v8::Local<v8::Object> cell = value.As<v8::Object>();
  if (cell->InternalFieldCount() < kCellInternalFieldCount) {
    return false;
  }
  out_cell = cell;
  return true;
}

bool UnpackCell(v8::Local<v8::Data> data,
                v8::Local<v8::Object>& out_target,
                TargetKind& out_kind) {
  v8::Local<v8::Object> cell;
  if (!UnpackCellObject(data, cell)) {
    return false;
  }
  v8::Local<v8::Data> kind_data = cell->GetInternalField(kCellKindIndex);
  if (kind_data.IsEmpty() || !kind_data->IsValue()) {
    return false;
  }
  v8::Local<v8::Value> kind_val = kind_data.As<v8::Value>();
  if (!kind_val->IsInt32()) {
    return false;
  }
  int32_t raw_kind = kind_val.As<v8::Int32>()->Value();
  if (raw_kind < static_cast<int32_t>(TargetKind::kObject) ||
      raw_kind > static_cast<int32_t>(TargetKind::kUrl)) {
    return false;
  }
  out_kind = static_cast<TargetKind>(raw_kind);
  v8::Local<v8::Data> target_data = cell->GetInternalField(kCellTargetIndex);
  if (target_data.IsEmpty() || !target_data->IsValue()) {
    return false;
  }
  v8::Local<v8::Value> target_val = target_data.As<v8::Value>();
  if (!target_val->IsObject()) {
    return false;
  }
  out_target = target_val.As<v8::Object>();
  return true;
}

bool HandleBuiltinSymbolGetTrap(
    v8::Isolate* isolate,
    v8::Local<v8::Context> ctx,
    v8::Local<v8::Symbol> sym,
    v8::Local<v8::Value> cell_val,
    v8::Local<v8::Object> main_target,
    TargetKind kind,
    const v8::FunctionCallbackInfo<v8::Value>& info) {
  switch (kind) {
    case TargetKind::kMap:
      if (!main_target->IsMap()) {
        return false;
      }
      if (sym->StrictEquals(v8::Symbol::GetToStringTag(isolate))) {
        info.GetReturnValue().Set(V8AtomicString(isolate, "Map"));
        return true;
      }
      if (sym->StrictEquals(v8::Symbol::GetIterator(isolate))) {
        SetCachedMethod(isolate, ctx, cell_val, "entries",
                        CollectionIteratorCallback<LazyIterMode::kMapEntries>,
                        0, info);
        return true;
      }
      return false;
    case TargetKind::kSet:
      if (!main_target->IsSet()) {
        return false;
      }
      if (sym->StrictEquals(v8::Symbol::GetToStringTag(isolate))) {
        info.GetReturnValue().Set(V8AtomicString(isolate, "Set"));
        return true;
      }
      if (sym->StrictEquals(v8::Symbol::GetIterator(isolate))) {
        SetCachedMethod(isolate, ctx, cell_val, "values",
                        CollectionIteratorCallback<LazyIterMode::kSetValues>, 0,
                        info);
        return true;
      }
      return false;
    case TargetKind::kDate:
      if (main_target->IsDate() &&
          sym->StrictEquals(v8::Symbol::GetToPrimitive(isolate))) {
        SetCachedMethod(isolate, ctx, cell_val, "@@toPrimitive",
                        DateToPrimitiveCallback, 1, info);
        return true;
      }
      return false;
    case TargetKind::kRegExp:
      if (!main_target->IsRegExp()) {
        return false;
      }
      if (sym->StrictEquals(v8::Symbol::GetMatch(isolate))) {
        SetNamedForwarder(isolate, ctx, cell_val, "@@match", sym,
                          RegExpSymbolForwarderCallback, 1, info);
        return true;
      }
      if (sym->StrictEquals(v8::Symbol::GetReplace(isolate))) {
        SetNamedForwarder(isolate, ctx, cell_val, "@@replace", sym,
                          RegExpSymbolForwarderCallback, 2, info);
        return true;
      }
      if (sym->StrictEquals(v8::Symbol::GetSearch(isolate))) {
        SetNamedForwarder(isolate, ctx, cell_val, "@@search", sym,
                          RegExpSymbolForwarderCallback, 1, info);
        return true;
      }
      if (sym->StrictEquals(v8::Symbol::GetSplit(isolate))) {
        SetNamedForwarder(isolate, ctx, cell_val, "@@split", sym,
                          RegExpSymbolForwarderCallback, 2, info);
        return true;
      }
      if (v8::Local<v8::Value> match_all =
              GetWellKnownSymbolByName(isolate, ctx, "matchAll");
          !match_all.IsEmpty() && sym->StrictEquals(match_all)) {
        SetNamedForwarder(isolate, ctx, cell_val, "@@matchAll", sym,
                          RegExpSymbolForwarderCallback, 1, info);
        return true;
      }
      return false;
    case TargetKind::kError:
    case TargetKind::kUrl:
    case TargetKind::kObject:
    case TargetKind::kArray:
    case TargetKind::kFunction:
    case TargetKind::kOpaque:
      return false;
  }
}

bool HandleBuiltinStringGetTrap(
    ScriptState* state,
    SandboxWorldObjectMirror* mirror,
    v8::Local<v8::Context> main_context,
    v8::Local<v8::Value> cell_val,
    v8::Local<v8::Object> main_target,
    TargetKind kind,
    const StringView& prop_name,
    const v8::FunctionCallbackInfo<v8::Value>& info) {
  v8::Isolate* isolate = state->GetIsolate();
  v8::Local<v8::Context> ctx = state->GetContext();
  switch (kind) {
    case TargetKind::kMap:
      return main_target->IsMap() &&
             HandleMapStringGet(isolate, ctx, cell_val,
                                main_target.As<v8::Map>(), prop_name, info);
    case TargetKind::kSet:
      return main_target->IsSet() &&
             HandleSetStringGet(isolate, ctx, cell_val,
                                main_target.As<v8::Set>(), prop_name, info);
    case TargetKind::kDate:
      if (main_target->IsDate() && IsAllowedReadOnlyDateMethod(prop_name)) {
        SetNamedForwarder(isolate, ctx, cell_val, prop_name,
                          V8String(isolate, prop_name),
                          DateMethodForwarderCallback, 0, info);
        return true;
      }
      return false;
    case TargetKind::kRegExp:
      return main_target->IsRegExp() &&
             HandleRegExpStringGet(isolate, ctx, main_context, mirror, cell_val,
                                   main_target.As<v8::RegExp>(), prop_name,
                                   info);
    case TargetKind::kError:
      return HandleErrorStringGet(isolate, ctx, main_context, mirror, cell_val,
                                  main_target, prop_name, info);
    case TargetKind::kUrl:
      if (URL* url = V8URL::ToWrappable(isolate, main_target)) {
        return HandleURLStringGet(isolate, ctx, cell_val, url, prop_name, info);
      }
      return false;
    case TargetKind::kObject:
    case TargetKind::kArray:
    case TargetKind::kFunction:
    case TargetKind::kOpaque:
      return false;
  }
}

bool HandleBuiltinHasTrap(TargetKind kind,
                          const StringView& prop_name,
                          const v8::FunctionCallbackInfo<v8::Value>& info) {
  bool is_matched = false;
  switch (kind) {
    case TargetKind::kMap:
      is_matched = prop_name == "size" || prop_name == "get" ||
                   prop_name == "has" || prop_name == "forEach" ||
                   prop_name == "entries" || prop_name == "keys" ||
                   prop_name == "values";
      break;
    case TargetKind::kSet:
      is_matched = prop_name == "size" || prop_name == "has" ||
                   prop_name == "forEach" || prop_name == "entries" ||
                   prop_name == "keys" || prop_name == "values";
      break;
    case TargetKind::kDate:
      is_matched = IsAllowedReadOnlyDateMethod(prop_name);
      break;
    case TargetKind::kRegExp:
      is_matched = prop_name == "source" || prop_name == "flags" ||
                   prop_name == "global" || prop_name == "ignoreCase" ||
                   prop_name == "multiline" || prop_name == "dotAll" ||
                   prop_name == "unicode" || prop_name == "unicodeSets" ||
                   prop_name == "sticky" || prop_name == "hasIndices" ||
                   prop_name == "lastIndex" || prop_name == "toString" ||
                   prop_name == "test" || prop_name == "exec";
      break;
    case TargetKind::kError:
      is_matched =
          prop_name == "stack" || prop_name == "name" || prop_name == "message";
      break;
    case TargetKind::kUrl:
      if (prop_name == "toString" || prop_name == "toJSON") {
        is_matched = true;
      } else {
        for (std::string_view key : kURLOwnKeys) {
          if (prop_name == StringView(base::as_byte_span(key))) {
            is_matched = true;
            break;
          }
        }
      }
      break;
    case TargetKind::kObject:
    case TargetKind::kArray:
    case TargetKind::kFunction:
    case TargetKind::kOpaque:
      return false;
  }
  if (is_matched) {
    info.GetReturnValue().Set(true);
    return true;
  }
  return false;
}

bool HandleBuiltinOwnKeysTrap(v8::Isolate* isolate,
                              v8::Local<v8::Context> ctx,
                              v8::Local<v8::Context> main_context,
                              SandboxWorldObjectMirror* mirror,
                              v8::Local<v8::Object> main_target,
                              TargetKind kind,
                              v8::Local<v8::Array> result,
                              const v8::FunctionCallbackInfo<v8::Value>& info) {
  if (kind != TargetKind::kUrl) {
    return false;
  }
  uint32_t idx = 0;
  HashSet<String> seen;
  for (std::string_view key : kURLOwnKeys) {
    String key_str = String::FromUtf8(base::as_byte_span(key));
    seen.insert(key_str);
    if (!result
             ->CreateDataProperty(ctx, idx++, V8AtomicString(isolate, key_str))
             .FromMaybe(false)) {
      return true;
    }
  }
  Vector<String> expandos;
  if (!mirror->EnumerateOwnDataPropertyNames(isolate, main_context, main_target,
                                             expandos)) {
    return true;
  }
  for (const String& name : expandos) {
    if (seen.insert(name).is_new_entry) {
      if (!result->CreateDataProperty(ctx, idx++, V8String(isolate, name))
               .FromMaybe(false)) {
        return true;
      }
    }
  }
  info.GetReturnValue().Set(result);
  return true;
}

bool HandleBuiltinGetOwnPropertyDescriptorTrap(
    v8::Isolate* isolate,
    v8::Local<v8::Context> ctx,
    v8::Local<v8::Context> main_context,
    SandboxWorldObjectMirror* mirror,
    v8::Local<v8::Value> cell_val,
    v8::Local<v8::Object> main_target,
    TargetKind kind,
    const StringView& prop_name,
    const v8::FunctionCallbackInfo<v8::Value>& info) {
  switch (kind) {
    case TargetKind::kRegExp:
      if (prop_name == "lastIndex") {
        double last_index = GetSandboxRegExpLastIndex(
            isolate, ctx, main_context, mirror, cell_val, main_target);
        // RegExp.lastIndex is non-configurable writable on proxy_target.
        SetDescriptor(
            isolate, ctx, info, v8::Number::New(isolate, last_index),
            PropertyDescriptorFlags{
                .writable = true, .enumerable = false, .configurable = false});
        return true;
      }
      return false;
    case TargetKind::kUrl:
      if (URL* url = V8URL::ToWrappable(isolate, main_target)) {
        if (prop_name == "searchParams") {
          v8::Local<v8::Object> search_params;
          if (CreateReadOnlySearchParams(isolate, ctx,
                                         url->Url().Query().ToString())
                  .ToLocal(&search_params)) {
            SetDescriptor(isolate, ctx, info, search_params,
                          PropertyDescriptorFlags{.writable = false,
                                                  .enumerable = true,
                                                  .configurable = true});
          }
          return true;
        }
        if (String val = TryGetURLStringProperty(url, prop_name);
            !val.IsNull()) {
          SetDescriptor(
              isolate, ctx, info, V8String(isolate, val),
              PropertyDescriptorFlags{
                  .writable = false, .enumerable = true, .configurable = true});
          return true;
        }
      }
      return false;
    case TargetKind::kObject:
    case TargetKind::kArray:
    case TargetKind::kFunction:
    case TargetKind::kOpaque:
    case TargetKind::kMap:
    case TargetKind::kSet:
    case TargetKind::kDate:
    case TargetKind::kError:
      return false;
  }
}

}  // namespace blink::sandbox_world_object_mirror_internal
