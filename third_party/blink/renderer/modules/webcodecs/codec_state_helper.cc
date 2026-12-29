// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/webcodecs/codec_state_helper.h"

#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"

namespace blink {

bool ThrowIfContextInvalid(ScriptState* script_state,
                           ExceptionState& exception_state) {
  ExecutionContext* context = script_state && script_state->ContextIsValid()
                                  ? ExecutionContext::From(script_state)
                                  : nullptr;
  if (context && !context->IsContextDestroyed()) {
    return false;
  }

  exception_state.ThrowDOMException(DOMExceptionCode::kOperationError,
                                    "Invalid context.");
  return true;
}

// static
bool ThrowIfCodecStateClosed(V8CodecState state,
                             String operation,
                             ExceptionState& exception_state) {
  if (state.AsEnum() != V8CodecState::Enum::kClosed)
    return false;

  exception_state.ThrowDOMException(
      DOMExceptionCode::kInvalidStateError,
      StrCat({"Cannot call '", operation, "' on a closed codec."}));
  return true;
}

// static
bool ThrowIfCodecStateUnconfigured(V8CodecState state,
                                   String operation,
                                   ExceptionState& exception_state) {
  if (state.AsEnum() != V8CodecState::Enum::kUnconfigured)
    return false;

  exception_state.ThrowDOMException(
      DOMExceptionCode::kInvalidStateError,
      StrCat({"Cannot call '", operation, "' on an unconfigured codec."}));
  return true;
}

}  // namespace blink
