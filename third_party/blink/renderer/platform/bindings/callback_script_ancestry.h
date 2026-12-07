// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_PLATFORM_BINDINGS_CALLBACK_SCRIPT_ANCESTRY_H_
#define THIRD_PARTY_BLINK_RENDERER_PLATFORM_BINDINGS_CALLBACK_SCRIPT_ANCESTRY_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "base/types/strong_alias.h"
#include "third_party/blink/renderer/platform/platform_export.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/hash_functions.h"
#include "third_party/blink/renderer/platform/wtf/hash_traits.h"
#include "v8/include/v8-function.h"
#include "v8/include/v8-object.h"
#include "v8/include/v8-script.h"

namespace blink {

class ScriptState;

using V8ScriptId = base::StrongAlias<class V8ScriptIdTag, int>;

template <>
struct HashTraits<V8ScriptId> : GenericHashTraits<V8ScriptId> {
  static uint32_t GetHash(const V8ScriptId& value) {
    return blink::HashInt(value.value());
  }
  static constexpr bool kEmptyValueIsZero = true;
  static V8ScriptId EmptyValue() { return V8ScriptId(0); }
  static void ConstructDeletedValue(V8ScriptId& slot) { slot = V8ScriptId(-1); }
  static bool IsDeletedValue(const V8ScriptId& value) {
    return value == V8ScriptId(-1);
  }
};

enum class ScriptAncestryTrackerType : uint8_t {
  kAd = 0,
  kExtension = 1,
  kMaxValue = kExtension,
};

// Value type storing per-tracker marked script provenance captured across an
// async boundary (either an `AsyncTaskContext` or a non-user-JS WebIDL
// callback).
class PLATFORM_EXPORT ScriptAncestryData {
 public:
  void SetMarkedScript(ScriptAncestryTrackerType type, V8ScriptId script_id) {
    marked_scripts_.at(static_cast<size_t>(type)) = script_id;
  }

  std::optional<V8ScriptId> GetMarkedScript(
      ScriptAncestryTrackerType type) const {
    return marked_scripts_.at(static_cast<size_t>(type));
  }

  bool HasAnyMarkedScript() const {
    for (const auto& script_id : marked_scripts_) {
      if (script_id.has_value()) {
        return true;
      }
    }
    return false;
  }

 private:
  static constexpr size_t kNumTrackerTypes =
      static_cast<size_t>(ScriptAncestryTrackerType::kMaxValue) + 1;
  std::array<std::optional<V8ScriptId>, kNumTrackerTypes> marked_scripts_;
};

// Platform-layer helper for capturing script ancestry when a WebIDL callback is
// constructed from a non-user-JS callable (e.g., native builtins, bound native
// functions, callable Proxies, or non-callable callback interface objects).
//
// Ordinary user JavaScript functions already appear on the V8 synchronous call
// stack when invoked and therefore do not need ancestry captured here.
//
// Uses a static trampoline registered by core/ (via `SetCaptureFunction`) to
// avoid platform/ depending on core/ad_tracker/.
class PLATFORM_EXPORT CallbackScriptAncestry {
  STATIC_ONLY(CallbackScriptAncestry);

 public:
  // Returns true if `callback_object` may execute without a user JavaScript
  // frame on top of the V8 synchronous stack (e.g., native builtin, bound
  // native function, callable Proxy, or non-callable callback interface
  // object).
  static bool NeedsCapture(v8::Local<v8::Object> callback_object) {
    if (!callback_object->IsFunction()) {
      return true;
    }
    v8::Local<v8::Function> fn = callback_object.As<v8::Function>();
    if (fn->ScriptId() != v8::UnboundScript::kNoScriptId) {
      return false;
    }
    return NeedsCaptureSlow(fn);
  }

  // Fast-path checks whether `callback_object` is a normal user JS function.
  // If not (e.g., bound function, native builtin, callable Proxy, or
  // non-callable callback interface object), unwraps bound functions and, if
  // needed, invokes the registered core/ capture hook. Returns an empty
  // `ScriptAncestryData` on the fast path or if no marked script is active.
  static ScriptAncestryData MaybeCapture(v8::Local<v8::Object> callback_object,
                                         ScriptState& incumbent_script_state) {
    if (!callback_object->IsFunction()) {
      return Capture(incumbent_script_state);
    }
    v8::Local<v8::Function> fn = callback_object.As<v8::Function>();
    if (fn->ScriptId() != v8::UnboundScript::kNoScriptId) {
      return ScriptAncestryData();
    }
    return MaybeCaptureSlow(fn, incumbent_script_state);
  }

  using CaptureFunction =
      ScriptAncestryData (*)(ScriptState& incumbent_script_state);
  static void SetCaptureFunction(CaptureFunction capture_function);

 private:
  static bool NeedsCaptureSlow(v8::Local<v8::Function> function);
  static ScriptAncestryData MaybeCaptureSlow(
      v8::Local<v8::Function> function,
      ScriptState& incumbent_script_state);
  static ScriptAncestryData Capture(ScriptState& incumbent_script_state);

  // Trampoline registered once during core/ initialization (via
  // `ScriptInitiationMonitor::Init()`) to capture marked script ancestry from
  // the current stack without introducing a platform/ -> core/ dependency.
  static CaptureFunction capture_function_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_PLATFORM_BINDINGS_CALLBACK_SCRIPT_ANCESTRY_H_
