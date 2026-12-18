// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/peerconnection/sframe_conversions.h"

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_sframe_cipher_suite.h"
#include "third_party/webrtc/api/sframe/sframe_types.h"

namespace blink {
namespace {

TEST(SframeConversionsTest, ToWebrtcCipherSuite) {
  struct CipherSuiteMapping {
    V8SFrameCipherSuite::Enum blink_suite;
    webrtc::SframeCipherSuite webrtc_suite;
  };

  constexpr CipherSuiteMapping kCipherSuites[] = {
      {V8SFrameCipherSuite::Enum::kAes128CtrHmacSha25680,
       webrtc::SframeCipherSuite::kAes128CtrHmacSha256_80},
      {V8SFrameCipherSuite::Enum::kAes128CtrHmacSha25664,
       webrtc::SframeCipherSuite::kAes128CtrHmacSha256_64},
      {V8SFrameCipherSuite::Enum::kAes128CtrHmacSha25632,
       webrtc::SframeCipherSuite::kAes128CtrHmacSha256_32},
      {V8SFrameCipherSuite::Enum::kAes128GcmSha256128,
       webrtc::SframeCipherSuite::kAes128GcmSha256_128},
      {V8SFrameCipherSuite::Enum::kAes256GcmSha512128,
       webrtc::SframeCipherSuite::kAes256GcmSha512_128},
      {V8SFrameCipherSuite::Enum::kAes256CtrHmacSha51280,
       webrtc::SframeCipherSuite::kAes256CtrHmacSha512_80},
      {V8SFrameCipherSuite::Enum::kAes256CtrHmacSha51264,
       webrtc::SframeCipherSuite::kAes256CtrHmacSha512_64},
      {V8SFrameCipherSuite::Enum::kAes256CtrHmacSha51232,
       webrtc::SframeCipherSuite::kAes256CtrHmacSha512_32},
  };

  for (const CipherSuiteMapping& mapping : kCipherSuites) {
    EXPECT_EQ(ToWebrtcCipherSuite(mapping.blink_suite), mapping.webrtc_suite);
  }
}

}  // namespace
}  // namespace blink
