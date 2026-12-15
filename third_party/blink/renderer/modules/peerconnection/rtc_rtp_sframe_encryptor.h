// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_PEERCONNECTION_RTC_RTP_SFRAME_ENCRYPTOR_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_PEERCONNECTION_RTC_RTP_SFRAME_ENCRYPTOR_H_

#include "base/types/pass_key.h"
#include "third_party/blink/renderer/bindings/core/v8/idl_types.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_sframe_cipher_suite.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_sframe_type.h"
#include "third_party/blink/renderer/modules/modules_export.h"
#include "third_party/blink/renderer/platform/bindings/script_wrappable.h"

namespace blink {

class CryptoKey;
class RTCRtpSFrameEncryptorOptions;
class ScriptState;
class V8UnionBigintOrUnsignedLongLongEnforceRange;

// Manages Sframe encryption keys for an RTCRtpSender, using the configured
// cipher suite and encryption mode.
class MODULES_EXPORT RTCRtpSFrameEncryptor final : public ScriptWrappable {
  DEFINE_WRAPPERTYPEINFO();

 public:
  using PassKey = base::PassKey<RTCRtpSFrameEncryptor>;

  static RTCRtpSFrameEncryptor* Create(
      const RTCRtpSFrameEncryptorOptions* options);

  RTCRtpSFrameEncryptor(PassKey, const RTCRtpSFrameEncryptorOptions* options);
  ~RTCRtpSFrameEncryptor() override;

  // SFrameEncryptorManager mixin.
  // TODO(crbug.com/510487701): Create the WebRTC encryptor and set the key.
  ScriptPromise<IDLUndefined> setEncryptionKey(
      ScriptState* script_state,
      CryptoKey* key,
      const V8UnionBigintOrUnsignedLongLongEnforceRange* key_id);

  void Trace(Visitor*) const override;

 private:
  const V8SFrameCipherSuite cipher_suite_;
  const V8SFrameType type_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_PEERCONNECTION_RTC_RTP_SFRAME_ENCRYPTOR_H_
