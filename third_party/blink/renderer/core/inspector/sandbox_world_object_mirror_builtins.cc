// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/inspector/sandbox_world_object_mirror_builtins.h"

#include "third_party/blink/renderer/core/inspector/sandbox_world_context.h"
#include "third_party/blink/renderer/core/inspector/sandbox_world_object_mirror.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_throw_exception.h"

namespace blink::sandbox_world_object_mirror_internal {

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
      raw_kind > static_cast<int32_t>(TargetKind::kOpaque)) {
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

}  // namespace blink::sandbox_world_object_mirror_internal
