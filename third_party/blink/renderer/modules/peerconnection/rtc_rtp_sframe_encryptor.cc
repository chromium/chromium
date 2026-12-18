// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/peerconnection/rtc_rtp_sframe_encryptor.h"

#include <utility>

#include "base/check.h"
#include "third_party/blink/renderer/bindings/core/v8/idl_types.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_rtp_sframe_encryptor_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_sframe_cipher_suite.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/modules/peerconnection/peer_connection_dependency_factory.h"
#include "third_party/blink/renderer/modules/peerconnection/rtc_error_util.h"
#include "third_party/blink/renderer/modules/peerconnection/sframe_conversions.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/visitor.h"
#include "third_party/webrtc/api/rtc_error.h"
#include "third_party/webrtc/api/scoped_refptr.h"
#include "third_party/webrtc/api/sframe/sframe_encryptor_interface.h"

namespace blink {

// static
RTCRtpSFrameEncryptor* RTCRtpSFrameEncryptor::Create(
    ExecutionContext* execution_context,
    const RTCRtpSFrameEncryptorOptions* options,
    ExceptionState& exception_state) {
  if (execution_context->IsContextDestroyed()) {
    exception_state.ThrowDOMException(DOMExceptionCode::kInvalidStateError,
                                      "The execution context is destroyed.");
    return nullptr;
  }

  webrtc::RTCErrorOr<webrtc::scoped_refptr<webrtc::SframeEncryptorInterface>>
      encryptor = PeerConnectionDependencyFactory::From(*execution_context)
                      .CreateSframeEncryptor(
                          ToWebrtcCipherSuite(options->cipherSuite().AsEnum()));
  if (!encryptor.ok()) {
    ThrowExceptionFromRTCError(encryptor.error(), exception_state);
    return nullptr;
  }

  return MakeGarbageCollected<RTCRtpSFrameEncryptor>(PassKey(), options,
                                                     encryptor.MoveValue());
}

RTCRtpSFrameEncryptor::RTCRtpSFrameEncryptor(
    PassKey,
    const RTCRtpSFrameEncryptorOptions* options,
    webrtc::scoped_refptr<webrtc::SframeEncryptorInterface> encryptor)
    : type_(options->type()), encryptor_(std::move(encryptor)) {
  CHECK(encryptor_);
}

RTCRtpSFrameEncryptor::~RTCRtpSFrameEncryptor() = default;

ScriptPromise<IDLUndefined> RTCRtpSFrameEncryptor::setEncryptionKey(
    ScriptState* script_state,
    CryptoKey* key,
    const V8UnionBigintOrUnsignedLongLongEnforceRange* key_id) {
  ScriptPromiseResolver<IDLUndefined>* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(script_state);
  ScriptPromise<IDLUndefined> promise = resolver->Promise();

  // TODO(crbug.com/510487701): Set the key of the WebRTC encryptor.
  resolver->RejectWithDOMException(DOMExceptionCode::kNotSupportedError,
                                   "setEncryptionKey() is not supported yet.");

  return promise;
}

void RTCRtpSFrameEncryptor::Trace(Visitor* visitor) const {
  ScriptWrappable::Trace(visitor);
}

}  // namespace blink
