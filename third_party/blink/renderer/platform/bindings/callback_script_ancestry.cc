// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/bindings/callback_script_ancestry.h"

#include "base/check.h"
#include "v8/include/v8-function.h"
#include "v8/include/v8-script.h"

namespace blink {

CallbackScriptAncestry::CaptureFunction
    CallbackScriptAncestry::capture_function_ = nullptr;

// static
bool CallbackScriptAncestry::NeedsCaptureSlow(
    v8::Local<v8::Function> function) {
  v8::Local<v8::Value> current = function->GetBoundFunction();
  while (!current.IsEmpty() && current->IsFunction()) {
    v8::Local<v8::Function> bound = current.As<v8::Function>();
    if (bound->ScriptId() != v8::UnboundScript::kNoScriptId) {
      return false;
    }
    current = bound->GetBoundFunction();
  }
  return true;
}

// static
ScriptAncestryData CallbackScriptAncestry::MaybeCaptureSlow(
    v8::Local<v8::Function> function,
    ScriptState& incumbent_script_state) {
  if (!capture_function_) {
    return ScriptAncestryData();
  }
  if (!NeedsCaptureSlow(function)) {
    return ScriptAncestryData();
  }
  return (*capture_function_)(incumbent_script_state);
}

// static
ScriptAncestryData CallbackScriptAncestry::Capture(
    ScriptState& incumbent_script_state) {
  if (!capture_function_) {
    return ScriptAncestryData();
  }
  return (*capture_function_)(incumbent_script_state);
}

// static
void CallbackScriptAncestry::SetCaptureFunction(
    CaptureFunction capture_function) {
  CHECK(!capture_function_);
  CHECK(capture_function);
  capture_function_ = capture_function;
}

}  // namespace blink
