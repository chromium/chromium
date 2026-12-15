// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/peerconnection/rtc_rtp_sframe_encryptor.h"

#include "third_party/blink/renderer/bindings/core/v8/idl_types.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_rtp_sframe_encryptor_options.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/visitor.h"

namespace blink {

// static
RTCRtpSFrameEncryptor* RTCRtpSFrameEncryptor::Create(
    const RTCRtpSFrameEncryptorOptions* options) {
  return MakeGarbageCollected<RTCRtpSFrameEncryptor>(PassKey(), options);
}

RTCRtpSFrameEncryptor::RTCRtpSFrameEncryptor(
    PassKey,
    const RTCRtpSFrameEncryptorOptions* options)
    : cipher_suite_(options->cipherSuite()), type_(options->type()) {}

RTCRtpSFrameEncryptor::~RTCRtpSFrameEncryptor() = default;

ScriptPromise<IDLUndefined> RTCRtpSFrameEncryptor::setEncryptionKey(
    ScriptState* script_state,
    CryptoKey* key,
    const V8UnionBigintOrUnsignedLongLongEnforceRange* key_id) {
  ScriptPromiseResolver<IDLUndefined>* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(script_state);
  ScriptPromise<IDLUndefined> promise = resolver->Promise();
  // TODO(crbug.com/510487701): Create the WebRTC encryptor and set the key.
  resolver->RejectWithDOMException(DOMExceptionCode::kNotSupportedError,
                                   "setEncryptionKey() is not supported yet.");
  return promise;
}

void RTCRtpSFrameEncryptor::Trace(Visitor* visitor) const {
  ScriptWrappable::Trace(visitor);
}

}  // namespace blink
