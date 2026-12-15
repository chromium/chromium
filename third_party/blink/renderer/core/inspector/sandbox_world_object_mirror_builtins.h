// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_INSPECTOR_SANDBOX_WORLD_OBJECT_MIRROR_BUILTINS_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_INSPECTOR_SANDBOX_WORLD_OBJECT_MIRROR_BUILTINS_H_

#include <cstdint>

#include "v8/include/v8-function-callback.h"
#include "v8/include/v8-local-handle.h"
#include "v8/include/v8-object.h"
#include "v8/include/v8-primitive.h"

namespace blink {

class SandboxWorldObjectMirror;
class ScriptState;

namespace sandbox_world_object_mirror_internal {

inline constexpr int kCellTargetIndex = 0;
inline constexpr int kCellKindIndex = 1;
inline constexpr int kCellInternalFieldCount = 2;

enum class TargetKind : int32_t {
  kObject = 0,
  kArray = 1,
  kFunction = 2,
  kOpaque = 3,
};

bool IsDestroyedOrMissingMirror(const v8::FunctionCallbackInfo<v8::Value>& info,
                                ScriptState*& out_state,
                                SandboxWorldObjectMirror*& out_mirror);

bool UnpackCellObject(v8::Local<v8::Data> data,
                      v8::Local<v8::Object>& out_cell);

bool UnpackCell(v8::Local<v8::Data> data,
                v8::Local<v8::Object>& out_target,
                TargetKind& out_kind);

}  // namespace sandbox_world_object_mirror_internal
}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_INSPECTOR_SANDBOX_WORLD_OBJECT_MIRROR_BUILTINS_H_
