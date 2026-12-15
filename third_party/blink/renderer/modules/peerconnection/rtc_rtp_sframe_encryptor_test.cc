// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/peerconnection/rtc_rtp_sframe_encryptor.h"

#include <cstdint>

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/web_crypto_key.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_bigint_unsignedlonglongenforcerange.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_rtp_sframe_encryptor_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_sframe_cipher_suite.h"
#include "third_party/blink/renderer/modules/crypto/crypto_key.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"

namespace blink {
namespace {

RTCRtpSFrameEncryptor* CreateEncryptor(V8SFrameCipherSuite::Enum cipher_suite) {
  RTCRtpSFrameEncryptorOptions* options =
      RTCRtpSFrameEncryptorOptions::Create();
  options->setCipherSuite(cipher_suite);
  return RTCRtpSFrameEncryptor::Create(options);
}

TEST(RTCRtpSFrameEncryptorTest, SetEncryptionKeyIsNotSupported) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();

  RTCRtpSFrameEncryptor* encryptor =
      CreateEncryptor(V8SFrameCipherSuite::Enum::kAes128GcmSha256128);
  CryptoKey* key = MakeGarbageCollected<CryptoKey>(WebCryptoKey::CreateNull());
  V8UnionBigintOrUnsignedLongLongEnforceRange* key_id =
      MakeGarbageCollected<V8UnionBigintOrUnsignedLongLongEnforceRange>(
          uint64_t{1});

  ScriptPromiseTester tester(
      script_state, encryptor->setEncryptionKey(script_state, key, key_id));
  tester.WaitUntilSettled();

  EXPECT_TRUE(tester.IsRejected());
  EXPECT_TRUE(tester.ValueAsString().contains("NotSupportedError"));
}

}  // namespace
}  // namespace blink
