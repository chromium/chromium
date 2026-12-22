// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_INSPECTOR_SANDBOX_WORLD_OBJECT_MIRROR_UTIL_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_INSPECTOR_SANDBOX_WORLD_OBJECT_MIRROR_UTIL_H_

#include <cstddef>
#include <cstdint>

#include "third_party/blink/renderer/platform/wtf/text/string_view.h"
#include "v8/include/v8-forward.h"
#include "v8/include/v8-function-callback.h"
#include "v8/include/v8-local-handle.h"
#include "v8/include/v8-object.h"

namespace blink {

class SandboxWorldObjectMirror;
class ScriptState;

namespace sandbox_world_object_mirror_internal {

inline constexpr int kCellTargetIndex = 0;
inline constexpr int kCellKindIndex = 1;
inline constexpr int kCellMethodsIndex = 2;
inline constexpr int kCellInternalFieldCount = 3;

// Classification of the mirrored main-world object stored in a proxy cell.
// Drives sandbox proxy target allocation, prototype fallback filtering, and
// read-only built-in trap dispatch.
enum class TargetKind : int32_t {
  // Plain JS object (or unspecialized object) exposing own data properties.
  kObject = 0,
  // Main-world Array exposing `length`, indices, and sandbox Array.prototype.
  kArray = 1,
  // Non-callable main-world JS function exposing `name` and own data fields.
  kFunction = 2,
  // Blocked, cross-realm, revoked, or unsupported object; surfaces empty.
  kOpaque = 3,
  // Main-world Map backed by read-only allow-listed Map methods and iterators.
  kMap = 4,
  // Main-world Set backed by read-only allow-listed Set methods and iterators.
  kSet = 5,
  // Read-only JS Date instance (forwards non-mutating reads via a fresh copy).
  kDate = 6,
  // Read-only JS RegExp instance with sandbox-local lastIndex tracking.
  kRegExp = 7,
  // Read-only native JS Error instance (formats stack without JS callbacks).
  kError = 8,
  // Read-only Blink URL wrapper exempted from the default opaque-wrapper rule.
  kUrl = 9,
  // Read-only JS ArrayBuffer or SharedArrayBuffer (slice() copies out an
  // isolated sandbox-owned ArrayBuffer).
  kArrayBuffer = 10,
  // Read-only JS TypedArray view (indexed reads and lazy iteration; slice()
  // copies out an isolated sandbox-owned TypedArray).
  kTypedArray = 11,
  // Read-only JS DataView (bounds-checked get* readers only).
  kDataView = 12,
  // Read-only computed CSS style declaration backed by a cached
  // CSSComputedStyleDeclaration without creating a Blink V8 wrapper.
  kComputedStyle = 13,
  // Read-only Blink URLSearchParams wrapper exempted from the default
  // opaque-wrapper rule.
  kUrlSearchParams = 14,
};

struct PropertyDescriptorFlags {
  bool writable = false;
  bool enumerable = false;
  bool configurable = false;
};

bool IsBuiltinBinaryBufferOrView(v8::Local<v8::Object> obj);

bool IsDestroyedOrMissingMirror(const v8::FunctionCallbackInfo<v8::Value>& info,
                                ScriptState*& out_state,
                                SandboxWorldObjectMirror*& out_mirror);

bool UnpackCellObject(v8::Local<v8::Data> data,
                      v8::Local<v8::Object>& out_cell);

bool UnpackCell(v8::Local<v8::Data> data,
                v8::Local<v8::Object>& out_target,
                TargetKind& out_kind);

v8::Local<v8::TypedArray> NewSandboxTypedArrayMatching(
    v8::Local<v8::TypedArray> main_ta,
    v8::Local<v8::ArrayBuffer> buf,
    size_t length);

// Trap dispatch helpers for read-only built-in, collection, and computed-style
// mirrored proxies (`Map`, `Set`, `Date`, `RegExp`, `Error`, `ArrayBuffer`,
// `TypedArray`, `DataView`, `URL`, and `CSSComputedStyleDeclaration`).
// `HandleComputedStyle*Trap` helpers always handle the trap and return void;
// `HandleBuiltin*Trap` helpers return true when they set
// `info.GetReturnValue()` and handled the trap.

void HandleComputedStyleGetTrap(
    ScriptState* state,
    SandboxWorldObjectMirror* mirror,
    v8::Local<v8::Object> proxy_target,
    v8::Local<v8::Value> prop,
    v8::Local<v8::Value> cell_val,
    v8::Local<v8::Object> cell_target,
    const v8::FunctionCallbackInfo<v8::Value>& info);

bool HandleBuiltinSymbolGetTrap(
    v8::Isolate* isolate,
    v8::Local<v8::Context> ctx,
    v8::Local<v8::Symbol> sym,
    v8::Local<v8::Value> cell_val,
    v8::Local<v8::Object> main_target,
    TargetKind kind,
    const v8::FunctionCallbackInfo<v8::Value>& info);

bool HandleBuiltinStringGetTrap(
    ScriptState* state,
    SandboxWorldObjectMirror* mirror,
    v8::Local<v8::Context> main_context,
    v8::Local<v8::Value> cell_val,
    v8::Local<v8::Object> main_target,
    TargetKind kind,
    const StringView& prop_name,
    const v8::FunctionCallbackInfo<v8::Value>& info);

void HandleComputedStyleHasTrap(
    v8::Isolate* isolate,
    v8::Local<v8::Context> ctx,
    SandboxWorldObjectMirror* mirror,
    v8::Local<v8::Object> proxy_target,
    v8::Local<v8::Value> prop,
    v8::Local<v8::Object> cell_target,
    const v8::FunctionCallbackInfo<v8::Value>& info);

bool HandleBuiltinHasTrap(v8::Local<v8::Object> main_target,
                          TargetKind kind,
                          const StringView& prop_name,
                          const v8::FunctionCallbackInfo<v8::Value>& info);

void SetDescriptor(v8::Isolate* isolate,
                   v8::Local<v8::Context> ctx,
                   const v8::FunctionCallbackInfo<v8::Value>& info,
                   v8::Local<v8::Value> value,
                   PropertyDescriptorFlags flags);

void HandleComputedStyleOwnKeysTrap(
    v8::Isolate* isolate,
    v8::Local<v8::Context> ctx,
    SandboxWorldObjectMirror* mirror,
    v8::Local<v8::Object> cell_target,
    v8::Local<v8::Array> result,
    const v8::FunctionCallbackInfo<v8::Value>& info);

bool HandleBuiltinOwnKeysTrap(v8::Isolate* isolate,
                              v8::Local<v8::Context> ctx,
                              v8::Local<v8::Context> main_context,
                              SandboxWorldObjectMirror* mirror,
                              v8::Local<v8::Object> main_target,
                              TargetKind kind,
                              v8::Local<v8::Array> result,
                              const v8::FunctionCallbackInfo<v8::Value>& info);

void HandleComputedStyleGetOwnPropertyDescriptorTrap(
    v8::Isolate* isolate,
    v8::Local<v8::Context> ctx,
    SandboxWorldObjectMirror* mirror,
    v8::Local<v8::Object> cell_target,
    const StringView& prop_name,
    const v8::FunctionCallbackInfo<v8::Value>& info);

// Handles getOwnPropertyDescriptor for read-only built-in proxies (`kRegExp`
// `lastIndex`, `kTypedArray` indices, and `kUrl` properties). `ctx` is the
// sandbox context, `main_context` is the main-world context, and `prop_name` is
// the requested property name. Returns true when the trap was handled.
bool HandleBuiltinGetOwnPropertyDescriptorTrap(
    v8::Isolate* isolate,
    v8::Local<v8::Context> ctx,
    v8::Local<v8::Context> main_context,
    SandboxWorldObjectMirror* mirror,
    v8::Local<v8::Value> cell_val,
    v8::Local<v8::Object> main_target,
    TargetKind kind,
    const StringView& prop_name,
    const v8::FunctionCallbackInfo<v8::Value>& info);

}  // namespace sandbox_world_object_mirror_internal
}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_INSPECTOR_SANDBOX_WORLD_OBJECT_MIRROR_UTIL_H_
