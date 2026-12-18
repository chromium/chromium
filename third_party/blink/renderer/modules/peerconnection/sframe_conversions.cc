// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/peerconnection/sframe_conversions.h"

#include "third_party/blink/renderer/bindings/modules/v8/v8_sframe_cipher_suite.h"
#include "third_party/webrtc/api/sframe/sframe_types.h"

namespace blink {

webrtc::SframeCipherSuite ToWebrtcCipherSuite(
    V8SFrameCipherSuite::Enum cipher_suite) {
  switch (cipher_suite) {
    case V8SFrameCipherSuite::Enum::kAes128CtrHmacSha25680:
      return webrtc::SframeCipherSuite::kAes128CtrHmacSha256_80;
    case V8SFrameCipherSuite::Enum::kAes128CtrHmacSha25664:
      return webrtc::SframeCipherSuite::kAes128CtrHmacSha256_64;
    case V8SFrameCipherSuite::Enum::kAes128CtrHmacSha25632:
      return webrtc::SframeCipherSuite::kAes128CtrHmacSha256_32;
    case V8SFrameCipherSuite::Enum::kAes128GcmSha256128:
      return webrtc::SframeCipherSuite::kAes128GcmSha256_128;
    case V8SFrameCipherSuite::Enum::kAes256GcmSha512128:
      return webrtc::SframeCipherSuite::kAes256GcmSha512_128;
    case V8SFrameCipherSuite::Enum::kAes256CtrHmacSha51280:
      return webrtc::SframeCipherSuite::kAes256CtrHmacSha512_80;
    case V8SFrameCipherSuite::Enum::kAes256CtrHmacSha51264:
      return webrtc::SframeCipherSuite::kAes256CtrHmacSha512_64;
    case V8SFrameCipherSuite::Enum::kAes256CtrHmacSha51232:
      return webrtc::SframeCipherSuite::kAes256CtrHmacSha512_32;
  }
}

}  // namespace blink
