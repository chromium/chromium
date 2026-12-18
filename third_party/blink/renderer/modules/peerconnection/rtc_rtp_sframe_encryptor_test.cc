// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/peerconnection/rtc_rtp_sframe_encryptor.h"

#include <cstdint>

#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/web_crypto_key.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_bigint_unsignedlonglongenforcerange.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_rtp_sframe_encryptor_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_sframe_cipher_suite.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/modules/crypto/crypto_key.h"
#include "third_party/blink/renderer/modules/peerconnection/mock_peer_connection_dependency_factory.h"
#include "third_party/blink/renderer/modules/peerconnection/mock_peer_connection_impl.h"
#include "third_party/blink/renderer/modules/peerconnection/peer_connection_dependency_factory.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/supplementable.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/webrtc/api/make_ref_counted.h"
#include "third_party/webrtc/api/rtc_error.h"
#include "third_party/webrtc/api/scoped_refptr.h"
#include "third_party/webrtc/api/sframe/sframe_encryptor_interface.h"
#include "third_party/webrtc/api/sframe/sframe_types.h"

namespace blink {
namespace {

using ::testing::StrictMock;

class MockSframeEncryptorFactory : public MockPeerConnectionDependencyFactory {
 public:
  MOCK_METHOD(webrtc::RTCErrorOr<
                  webrtc::scoped_refptr<webrtc::SframeEncryptorInterface>>,
              CreateSframeEncryptor,
              (webrtc::SframeCipherSuite),
              (override));
};

webrtc::RTCErrorOr<webrtc::scoped_refptr<webrtc::SframeEncryptorInterface>>
CreateFakeEncryptor() {
  return webrtc::scoped_refptr<webrtc::SframeEncryptorInterface>(
      webrtc::make_ref_counted<FakeSframeEncryptor>());
}

class RTCRtpSFrameEncryptorTest : public testing::Test {
 protected:
  // Makes `scope` use a mock factory instead of creating WebRTC threads.
  StrictMock<MockSframeEncryptorFactory>* ProvideMockFactory(
      V8TestingScope& scope) {
    auto* factory =
        MakeGarbageCollected<StrictMock<MockSframeEncryptorFactory>>();
    Supplement<ExecutionContext>::ProvideTo<PeerConnectionDependencyFactory>(
        *scope.GetExecutionContext(), factory);

    return factory;
  }

  RTCRtpSFrameEncryptor* CreateEncryptor(V8TestingScope& scope,
                                         V8SFrameCipherSuite::Enum cipher_suite,
                                         ExceptionState& exception_state) {
    RTCRtpSFrameEncryptorOptions* options =
        RTCRtpSFrameEncryptorOptions::Create();
    options->setCipherSuite(cipher_suite);

    return RTCRtpSFrameEncryptor::Create(scope.GetExecutionContext(), options,
                                         exception_state);
  }

  test::TaskEnvironment task_environment_;
};

TEST_F(RTCRtpSFrameEncryptorTest, CreatesWebrtcEncryptorWithCipherSuite) {
  V8TestingScope scope;
  StrictMock<MockSframeEncryptorFactory>* factory = ProvideMockFactory(scope);

  EXPECT_CALL(*factory, CreateSframeEncryptor(
                            webrtc::SframeCipherSuite::kAes256GcmSha512_128))
      .WillOnce(CreateFakeEncryptor);

  DummyExceptionStateForTesting exception_state;
  EXPECT_TRUE(CreateEncryptor(
      scope, V8SFrameCipherSuite::Enum::kAes256GcmSha512128, exception_state));
  EXPECT_FALSE(exception_state.HadException());
}

TEST_F(RTCRtpSFrameEncryptorTest, ThrowsWhenWebrtcEncryptorCreationFails) {
  V8TestingScope scope;
  StrictMock<MockSframeEncryptorFactory>* factory = ProvideMockFactory(scope);

  EXPECT_CALL(*factory, CreateSframeEncryptor).WillOnce([] {
    return webrtc::RTCError::InternalError("Encryptor creation failed");
  });

  DummyExceptionStateForTesting exception_state;
  EXPECT_FALSE(CreateEncryptor(
      scope, V8SFrameCipherSuite::Enum::kAes128GcmSha256128, exception_state));

  EXPECT_EQ(exception_state.CodeAs<DOMExceptionCode>(),
            DOMExceptionCode::kOperationError);
  EXPECT_EQ(exception_state.Message(), "Encryptor creation failed");
}

TEST_F(RTCRtpSFrameEncryptorTest, ThrowsWhenContextIsDestroyed) {
  V8TestingScope scope;
  // The StrictMock fails the test if the factory is called.
  ProvideMockFactory(scope);
  scope.GetExecutionContext()->NotifyContextDestroyed();

  DummyExceptionStateForTesting exception_state;
  EXPECT_FALSE(CreateEncryptor(
      scope, V8SFrameCipherSuite::Enum::kAes128GcmSha256128, exception_state));

  EXPECT_EQ(exception_state.CodeAs<DOMExceptionCode>(),
            DOMExceptionCode::kInvalidStateError);
}

TEST_F(RTCRtpSFrameEncryptorTest, SetEncryptionKeyIsNotSupported) {
  V8TestingScope scope;
  StrictMock<MockSframeEncryptorFactory>* factory = ProvideMockFactory(scope);

  EXPECT_CALL(*factory, CreateSframeEncryptor).WillOnce(CreateFakeEncryptor);

  RTCRtpSFrameEncryptor* encryptor =
      CreateEncryptor(scope, V8SFrameCipherSuite::Enum::kAes128GcmSha256128,
                      scope.GetExceptionState());
  ASSERT_TRUE(encryptor);

  CryptoKey* key = MakeGarbageCollected<CryptoKey>(WebCryptoKey::CreateNull());
  V8UnionBigintOrUnsignedLongLongEnforceRange* key_id =
      MakeGarbageCollected<V8UnionBigintOrUnsignedLongLongEnforceRange>(
          uint64_t{1});

  ScriptState* script_state = scope.GetScriptState();
  ScriptPromiseTester tester(
      script_state, encryptor->setEncryptionKey(script_state, key, key_id));
  tester.WaitUntilSettled();

  EXPECT_TRUE(tester.IsRejected());
  EXPECT_TRUE(tester.ValueAsString().contains("NotSupportedError"));
}

}  // namespace
}  // namespace blink
