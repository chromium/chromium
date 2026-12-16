// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/inspector/sandbox_world_object_mirror_util.h"

#include "base/numerics/safe_conversions.h"
#include "third_party/blink/renderer/core/inspector/sandbox_world_context.h"
#include "third_party/blink/renderer/core/inspector/sandbox_world_object_mirror.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/bindings/v8_throw_exception.h"
#include "third_party/blink/renderer/platform/wtf/text/string_view.h"
#include "v8/include/v8-container.h"
#include "v8/include/v8-context.h"
#include "v8/include/v8-function.h"
#include "v8/include/v8-isolate.h"
#include "v8/include/v8-object.h"
#include "v8/include/v8-primitive.h"

namespace blink::sandbox_world_object_mirror_internal {

namespace {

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
  v8::Local<v8::Object> cell;
  if (!UnpackCellObject(cell_data, cell)) {
    return v8::MaybeLocal<v8::Function>();
  }
  v8::Local<v8::Object> cache;
  v8::Local<v8::Data> methods_data = cell->GetInternalField(kCellMethodsIndex);
  if (!methods_data.IsEmpty() && methods_data->IsValue() &&
      methods_data.As<v8::Value>()->IsObject()) {
    cache = methods_data.As<v8::Value>().As<v8::Object>();
  } else {
    cache = v8::Object::New(isolate);
    cell->SetInternalField(kCellMethodsIndex, cache);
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

}  // namespace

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
      raw_kind > static_cast<int32_t>(TargetKind::kSet)) {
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
  if (sym->StrictEquals(v8::Symbol::GetToStringTag(isolate))) {
    switch (kind) {
      case TargetKind::kMap:
        if (main_target->IsMap()) {
          info.GetReturnValue().Set(V8AtomicString(isolate, "Map"));
          return true;
        }
        return false;
      case TargetKind::kSet:
        if (main_target->IsSet()) {
          info.GetReturnValue().Set(V8AtomicString(isolate, "Set"));
          return true;
        }
        return false;
      case TargetKind::kObject:
      case TargetKind::kArray:
      case TargetKind::kFunction:
      case TargetKind::kOpaque:
        return false;
    }
  }
  if (sym->StrictEquals(v8::Symbol::GetIterator(isolate))) {
    switch (kind) {
      case TargetKind::kMap:
        if (main_target->IsMap()) {
          SetCachedMethod(isolate, ctx, cell_val, "entries",
                          CollectionIteratorCallback<LazyIterMode::kMapEntries>,
                          0, info);
          return true;
        }
        return false;
      case TargetKind::kSet:
        if (main_target->IsSet()) {
          SetCachedMethod(isolate, ctx, cell_val, "values",
                          CollectionIteratorCallback<LazyIterMode::kSetValues>,
                          0, info);
          return true;
        }
        return false;
      case TargetKind::kObject:
      case TargetKind::kArray:
      case TargetKind::kFunction:
      case TargetKind::kOpaque:
        return false;
    }
  }
  return false;
}

bool HandleBuiltinStringGetTrap(
    ScriptState* state,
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
  switch (kind) {
    case TargetKind::kMap:
      if (prop_name == "size" || prop_name == "get" || prop_name == "has" ||
          prop_name == "forEach" || prop_name == "entries" ||
          prop_name == "keys" || prop_name == "values") {
        info.GetReturnValue().Set(true);
        return true;
      }
      return false;
    case TargetKind::kSet:
      if (prop_name == "size" || prop_name == "has" || prop_name == "forEach" ||
          prop_name == "entries" || prop_name == "keys" ||
          prop_name == "values") {
        info.GetReturnValue().Set(true);
        return true;
      }
      return false;
    case TargetKind::kObject:
    case TargetKind::kArray:
    case TargetKind::kFunction:
    case TargetKind::kOpaque:
      return false;
  }
}

}  // namespace blink::sandbox_world_object_mirror_internal
