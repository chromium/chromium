// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/peerconnection/rtc_rtp_sender.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/scheduler/test/renderer_scheduler_test_support.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/renderer/bindings/core/v8/idl_types.h"
#include "third_party/blink/renderer/bindings/core/v8/native_value_traits_impl.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/to_v8_traits.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_exception.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_configuration.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_encoding_complexity.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_encoding_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_rtp_encoding_parameters.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_rtp_send_parameters.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_rtp_transceiver_direction.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_rtp_transceiver_init.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_set_parameter_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_mediastreamtrack_string.h"
#include "third_party/blink/renderer/core/workers/custom_event_message.h"
#include "third_party/blink/renderer/modules/mediastream/media_stream.h"
#include "third_party/blink/renderer/modules/peerconnection/fake_rtc_rtp_transceiver_impl.h"
#include "third_party/blink/renderer/modules/peerconnection/mock_rtc_peer_connection_handler_platform.h"
#include "third_party/blink/renderer/modules/peerconnection/rtc_peer_connection.h"
#include "third_party/blink/renderer/modules/peerconnection/rtc_peer_connection_handler.h"
#include "third_party/blink/renderer/modules/peerconnection/rtc_rtp_receiver.h"
#include "third_party/blink/renderer/modules/peerconnection/rtc_rtp_script_transform.h"
#include "third_party/blink/renderer/modules/peerconnection/rtc_rtp_script_transformer.h"
#include "third_party/blink/renderer/modules/peerconnection/rtc_rtp_sender_encoded_source.h"
#include "third_party/blink/renderer/modules/peerconnection/rtc_rtp_transceiver.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/cross_thread_handle.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/peerconnection/rtc_encoded_audio_stream_transformer.h"
#include "third_party/blink/renderer/platform/peerconnection/rtc_encoded_video_stream_transformer.h"
#include "third_party/blink/renderer/platform/peerconnection/rtc_rtp_sender_platform.h"
#include "third_party/blink/renderer/platform/peerconnection/rtc_stats.h"
#include "third_party/blink/renderer/platform/peerconnection/rtc_void_request.h"
#include "third_party/blink/renderer/platform/peerconnection/sframe_encryptor_adapter.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "third_party/webrtc/api/dtls_transport_interface.h"
#include "third_party/webrtc/api/encoded_audio_frame_injector_interface.h"
#include "third_party/webrtc/api/encoded_video_frame_injector_interface.h"
#include "third_party/webrtc/api/frame_transformer_interface.h"
#include "third_party/webrtc/api/make_ref_counted.h"
#include "third_party/webrtc/api/rtc_error.h"
#include "third_party/webrtc/api/rtp_parameters.h"
#include "third_party/webrtc/api/scoped_refptr.h"
#include "third_party/webrtc/api/sframe/sframe_encryptor_interface.h"

namespace blink {

namespace {

class FakeRTCRtpSenderPlatform : public RTCRtpSenderPlatform {
 public:
  FakeRTCRtpSenderPlatform()
      : audio_transformer_(std::make_unique<RTCEncodedAudioStreamTransformer>(
            blink::scheduler::GetSingleThreadTaskRunnerForTesting())),
        video_transformer_(std::make_unique<RTCEncodedVideoStreamTransformer>(
            blink::scheduler::GetSingleThreadTaskRunnerForTesting(),
            /*metronome=*/nullptr)) {}
  FakeRTCRtpSenderPlatform(
      RTCEncodedAudioStreamTransformer* external_audio_transformer,
      RTCEncodedVideoStreamTransformer* external_video_transformer)
      : external_audio_transformer_(external_audio_transformer),
        external_video_transformer_(external_video_transformer) {}
  ~FakeRTCRtpSenderPlatform() override = default;

  std::unique_ptr<RTCRtpSenderPlatform> ShallowCopy() const override {
    return nullptr;
  }

  uintptr_t Id() const override { return 1; }
  webrtc::scoped_refptr<webrtc::DtlsTransportInterface> DtlsTransport()
      override {
    return nullptr;
  }
  webrtc::DtlsTransportInformation DtlsTransportInformation() override {
    return webrtc::DtlsTransportInformation(webrtc::DtlsTransportState::kNew);
  }
  MediaStreamComponent* Track() const override { return nullptr; }
  Vector<String> StreamIds() const override { return {}; }
  void ReplaceTrack(MediaStreamComponent*, RTCVoidRequest*) override {}
  std::unique_ptr<RtcDtmfSenderHandler> GetDtmfSender() const override {
    return nullptr;
  }

  std::unique_ptr<webrtc::RtpParameters> GetParameters() const override {
    auto parameters = std::make_unique<webrtc::RtpParameters>();
    parameters->transaction_id = "1234";
    return parameters;
  }

  void SetParameters(Vector<webrtc::RtpEncodingParameters>,
                     std::optional<webrtc::DegradationPreference>,
                     RTCVoidRequest* request) override {
    set_parameters_called_ = true;
    request->RequestSucceeded();
  }

  void GetStats(RTCStatsReportCallback) override {}
  void SetStreams(const Vector<String>& stream_ids) override {}
  RTCEncodedAudioStreamTransformer* GetEncodedAudioStreamTransformer()
      const override {
    return external_audio_transformer_ ? external_audio_transformer_.get()
                                       : audio_transformer_.get();
  }
  RTCEncodedVideoStreamTransformer* GetEncodedVideoStreamTransformer()
      const override {
    return external_video_transformer_ ? external_video_transformer_.get()
                                       : video_transformer_.get();
  }

  scoped_refptr<webrtc::EncodedVideoFrameInjectorInterface>
  CreateEncodedVideoFrameInjector(
      webrtc::KeyFrameCallback keyframe_callback,
      webrtc::BitrateInfoCallback bitrate_callback) override {
    return nullptr;
  }

  scoped_refptr<webrtc::EncodedAudioFrameInjectorInterface>
  CreateEncodedAudioFrameInjector(
      webrtc::TargetBitrateCallback bitrate_callback) override {
    return nullptr;
  }

  webrtc::RTCErrorOr<std::unique_ptr<SframeEncryptorAdapter>>
  CreateSframeEncryptor(const webrtc::SframeEncryptorInit& init) override {
    return webrtc::RTCError::UnsupportedOperation();
  }

  webrtc::RTCError SetSframeEncryptor(
      webrtc::SframeMode mode,
      webrtc::scoped_refptr<webrtc::SframeMediaEncryptorInterface> encryptor)
      override {
    return webrtc::RTCError::UnsupportedOperation();
  }

  void GenerateKeyFrame(
      const String& rid,
      CrossThreadOnceFunction<void(Vector<String>)> on_layers_selected,
      CrossThreadOnceFunction<void(webrtc::RTCError)> on_encoder_error)
      override {
    ++generate_keyframe_call_count_;
    last_generate_keyframe_rid_ = rid;
    std::unique_ptr<webrtc::RtpParameters> params = GetParameters();
    Vector<String> active_rids;
    if (params) {
      for (const auto& encoding : params->encodings) {
        if (!encoding.active) {
          continue;
        }
        String encoding_rid = String::FromUtf8(encoding.rid);
        if ((rid.IsNull() || encoding_rid == rid) &&
            !active_rids.Contains(encoding_rid)) {
          active_rids.push_back(std::move(encoding_rid));
        }
      }
    }
    std::move(on_layers_selected).Run(std::move(active_rids));
  }

  bool set_parameters_called_ = false;
  int generate_keyframe_call_count_ = 0;
  String last_generate_keyframe_rid_;

 private:
  std::unique_ptr<RTCEncodedAudioStreamTransformer> audio_transformer_;
  std::unique_ptr<RTCEncodedVideoStreamTransformer> video_transformer_;
  raw_ptr<RTCEncodedAudioStreamTransformer> external_audio_transformer_ =
      nullptr;
  raw_ptr<RTCEncodedVideoStreamTransformer> external_video_transformer_ =
      nullptr;
};

// Simulates a native layer that successfully returns an active encoding.
// It also tracks the encodings passed to SetParameters to verify mutations.
class EncodingsFakeRTCRtpSenderPlatform : public FakeRTCRtpSenderPlatform {
 public:
  std::unique_ptr<webrtc::RtpParameters> GetParameters() const override {
    auto parameters = std::make_unique<webrtc::RtpParameters>();
    parameters->transaction_id = "1234";
    if (last_encodings_.empty()) {
      // Add one encoding to test size matching and key_frame mapping.
      parameters->encodings.emplace_back();
    } else {
      for (const auto& encoding : last_encodings_) {
        parameters->encodings.push_back(encoding);
      }
    }
    return parameters;
  }

  void SetParameters(
      Vector<webrtc::RtpEncodingParameters> encodings,
      std::optional<webrtc::DegradationPreference> degradation_preference,
      RTCVoidRequest* request) override {
    set_parameters_called_ = true;
    last_encodings_ = encodings;
    request->RequestSucceeded();
  }

  Vector<webrtc::RtpEncodingParameters> last_encodings_;
};

// Simulates a failure at the lower WebRTC native layer.
class RejectingFakeRTCRtpSenderPlatform : public FakeRTCRtpSenderPlatform {
 public:
  void SetParameters(Vector<webrtc::RtpEncodingParameters>,
                     std::optional<webrtc::DegradationPreference>,
                     RTCVoidRequest* request) override {
    set_parameters_called_ = true;
    request->RequestFailed(webrtc::RTCError(
        webrtc::RTCErrorType::UNSUPPORTED_PARAMETER, "Native layer rejected"));
  }
};

// Captures in-flight ReplaceTrack requests so tests can settle them manually.
class PendingReplaceTrackFakeRTCRtpSenderPlatform
    : public FakeRTCRtpSenderPlatform {
 public:
  void ReplaceTrack(MediaStreamComponent*, RTCVoidRequest* request) override {
    pending_replace_track_requests_.push_back(request);
  }

  Vector<Persistent<RTCVoidRequest>> TakePendingRequests() {
    return std::move(pending_replace_track_requests_);
  }

 private:
  Vector<Persistent<RTCVoidRequest>> pending_replace_track_requests_;
};

class MockTransformedFrameCallback : public webrtc::TransformedFrameCallback {
 public:
  MOCK_METHOD(void,
              OnTransformedFrame,
              (std::unique_ptr<webrtc::TransformableFrameInterface>),
              (override));
  MOCK_METHOD(void, StartShortCircuiting, (), (override));
  MOCK_METHOD(void, StopShortCircuiting, (), (override));
};

class RTCRtpSenderTest : public testing::Test {
 public:
  RTCRtpSenderTest() = default;

  RTCPeerConnection* CreatePC(V8TestingScope& scope) {
    RTCPeerConnection::SetRtcPeerConnectionHandlerFactoryForTesting(
        base::BindRepeating([]() -> std::unique_ptr<RTCPeerConnectionHandler> {
          return std::make_unique<MockRTCPeerConnectionHandlerPlatform>();
        }));
    return RTCPeerConnection::Create(scope.GetExecutionContext(),
                                     RTCConfiguration::Create(),
                                     scope.GetExceptionState());
  }

  RTCRtpSender* CreateSender(
      RTCPeerConnection* pc,
      std::unique_ptr<RTCRtpSenderPlatform> platform = nullptr,
      String kind = "video") {
    if (!platform) {
      platform = std::make_unique<FakeRTCRtpSenderPlatform>();
    }
    return MakeGarbageCollected<RTCRtpSender>(
        pc, std::move(platform), std::move(kind), nullptr, MediaStreamVector(),
        false, blink::scheduler::GetSingleThreadTaskRunnerForTesting());
  }

  struct ReplaceTrackSettlement {
    bool succeed_fulfilled = false;
    bool succeed_rejected = false;
    bool fail_fulfilled = false;
    bool fail_rejected = false;
  };

  // Starts two replaceTrack() calls, closes the peer connection while both are
  // in flight, settles one with success and the other with failure, and returns
  // the resulting promise states.
  std::optional<ReplaceTrackSettlement>
  RunReplaceTrackAndClosePeerConnection() {
    V8TestingScope scope;
    RTCPeerConnection* pc = CreatePC(scope);
    EXPECT_TRUE(pc);
    if (!pc) {
      return std::nullopt;
    }

    auto platform =
        std::make_unique<PendingReplaceTrackFakeRTCRtpSenderPlatform>();
    PendingReplaceTrackFakeRTCRtpSenderPlatform* platform_ptr = platform.get();
    RTCRtpSender* sender = CreateSender(pc, std::move(platform));

    ScriptPromise<IDLUndefined> succeed_promise = sender->replaceTrack(
        scope.GetScriptState(), nullptr, scope.GetExceptionState());
    ScriptPromise<IDLUndefined> fail_promise = sender->replaceTrack(
        scope.GetScriptState(), nullptr, scope.GetExceptionState());
    Vector<Persistent<RTCVoidRequest>> requests =
        platform_ptr->TakePendingRequests();
    EXPECT_EQ(requests.size(), 2u);
    if (requests.size() != 2u) {
      return std::nullopt;
    }

    ScriptPromiseTester succeed_tester(scope.GetScriptState(), succeed_promise);
    ScriptPromiseTester fail_tester(scope.GetScriptState(), fail_promise);

    pc->close();
    requests[0]->RequestSucceeded();
    requests[1]->RequestFailed(
        webrtc::RTCError(webrtc::RTCErrorType::INVALID_STATE, "Closed"));
    scope.PerformMicrotaskCheckpoint();

    return ReplaceTrackSettlement{
        .succeed_fulfilled = succeed_tester.IsFulfilled(),
        .succeed_rejected = succeed_tester.IsRejected(),
        .fail_fulfilled = fail_tester.IsFulfilled(),
        .fail_rejected = fail_tester.IsRejected(),
    };
  }

 protected:
  test::TaskEnvironment task_environment_;
};

}  // namespace

TEST_F(RTCRtpSenderTest, SetParametersSucceeds) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);

  auto platform = std::make_unique<FakeRTCRtpSenderPlatform>();
  auto* platform_ptr = platform.get();
  auto* sender = CreateSender(pc, std::move(platform));

  auto* parameters = sender->getParameters();

  auto* options = RTCSetParameterOptions::Create();
  auto promise = sender->setParameters(scope.GetScriptState(), parameters,
                                       options, scope.GetExceptionState());

  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());

  // Verify native layer was called.
  EXPECT_TRUE(platform_ptr->set_parameters_called_);
}

TEST_F(RTCRtpSenderTest, SetParametersWithoutGetParametersFails) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);

  auto platform = std::make_unique<FakeRTCRtpSenderPlatform>();
  auto* platform_ptr = platform.get();
  auto* sender = CreateSender(pc, std::move(platform));

  auto* parameters = RTCRtpSendParameters::Create();
  auto* options = RTCSetParameterOptions::Create();
  auto promise = sender->setParameters(scope.GetScriptState(), parameters,
                                       options, scope.GetExceptionState());

  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());

  // Verify native layer was never reached.
  EXPECT_FALSE(platform_ptr->set_parameters_called_);

  DOMException* exception =
      V8DOMException::ToWrappable(scope.GetIsolate(), tester.Value().V8Value());
  ASSERT_TRUE(exception);
  EXPECT_EQ(exception->name(), "InvalidStateError");
}

TEST_F(RTCRtpSenderTest, SetParametersWithModifiedTransactionIdFails) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);

  auto platform = std::make_unique<FakeRTCRtpSenderPlatform>();
  auto* platform_ptr = platform.get();
  auto* sender = CreateSender(pc, std::move(platform));

  auto* parameters = sender->getParameters();
  // Call getParameters() again to overwrite last_returned_parameters_,
  // so that the modified `parameters` won't be identical to the saved state.
  sender->getParameters();

  parameters->setTransactionId("modified");

  auto* options = RTCSetParameterOptions::Create();
  auto promise = sender->setParameters(scope.GetScriptState(), parameters,
                                       options, scope.GetExceptionState());

  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());

  // Verify native layer was never reached.
  EXPECT_FALSE(platform_ptr->set_parameters_called_);

  DOMException* exception =
      V8DOMException::ToWrappable(scope.GetIsolate(), tester.Value().V8Value());
  ASSERT_TRUE(exception);
  EXPECT_EQ(exception->name(), "InvalidModificationError");
}

TEST_F(RTCRtpSenderTest, SetParametersWithMismatchedEncodingOptionsFails) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);

  auto platform = std::make_unique<EncodingsFakeRTCRtpSenderPlatform>();
  auto* platform_ptr = platform.get();
  auto* sender = CreateSender(pc, std::move(platform));

  auto* parameters = sender->getParameters();

  // Provide 2 encoding options to force a mismatch with the 1 encoding.
  auto* options = RTCSetParameterOptions::Create();
  HeapVector<Member<RTCEncodingOptions>> encoding_options;
  encoding_options.push_back(RTCEncodingOptions::Create());
  encoding_options.push_back(RTCEncodingOptions::Create());
  options->setEncodingOptions(encoding_options);

  auto promise = sender->setParameters(scope.GetScriptState(), parameters,
                                       options, scope.GetExceptionState());

  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());

  // Verify native layer was never reached.
  EXPECT_FALSE(platform_ptr->set_parameters_called_);

  DOMException* exception =
      V8DOMException::ToWrappable(scope.GetIsolate(), tester.Value().V8Value());
  ASSERT_TRUE(exception);
  EXPECT_EQ(exception->name(), "InvalidModificationError");
}

TEST_F(RTCRtpSenderTest, SetParametersAppliesEncodingOptionsKeyFrame) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);

  auto platform = std::make_unique<EncodingsFakeRTCRtpSenderPlatform>();
  auto* platform_ptr = platform.get();
  auto* sender = CreateSender(pc, std::move(platform));

  auto* parameters = sender->getParameters();

  // Provide 1 encoding option to match the 1 encoding, setting keyFrame to
  // true.
  auto* options = RTCSetParameterOptions::Create();
  HeapVector<Member<RTCEncodingOptions>> encoding_options;
  auto* encoding_option = RTCEncodingOptions::Create();
  encoding_option->setKeyFrame(true);
  encoding_options.push_back(encoding_option);
  options->setEncodingOptions(encoding_options);

  auto promise = sender->setParameters(scope.GetScriptState(), parameters,
                                       options, scope.GetExceptionState());

  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());

  // Verify the translation made it to the platform fake layer.
  EXPECT_TRUE(platform_ptr->set_parameters_called_);
  ASSERT_EQ(platform_ptr->last_encodings_.size(), 1u);
  EXPECT_TRUE(platform_ptr->last_encodings_[0].request_key_frame);
}

TEST_F(RTCRtpSenderTest, SetAndGetParametersEncodingComplexity) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);

  auto platform = std::make_unique<EncodingsFakeRTCRtpSenderPlatform>();
  auto* platform_ptr = platform.get();
  auto* sender = CreateSender(pc, std::move(platform));

  const std::pair<V8RTCEncodingComplexity::Enum, webrtc::VideoCodecComplexity>
      kTestCases[] = {
          {V8RTCEncodingComplexity::Enum::kLow,
           webrtc::VideoCodecComplexity::kComplexityLow},
          {V8RTCEncodingComplexity::Enum::kNormal,
           webrtc::VideoCodecComplexity::kComplexityNormal},
          {V8RTCEncodingComplexity::Enum::kHigh,
           webrtc::VideoCodecComplexity::kComplexityHigh},
          {V8RTCEncodingComplexity::Enum::kVeryHigh,
           webrtc::VideoCodecComplexity::kComplexityHigher},
          {V8RTCEncodingComplexity::Enum::kMaximum,
           webrtc::VideoCodecComplexity::kComplexityMax},
      };

  for (const auto& [idl_complexity, webrtc_complexity] : kTestCases) {
    auto* parameters = sender->getParameters();
    ASSERT_EQ(parameters->encodings().size(), 1u);
    parameters->encodings()[0]->setEncodingComplexity(idl_complexity);

    auto* options = RTCSetParameterOptions::Create();
    auto promise = sender->setParameters(scope.GetScriptState(), parameters,
                                         options, scope.GetExceptionState());

    ScriptPromiseTester tester(scope.GetScriptState(), promise);
    tester.WaitUntilSettled();
    EXPECT_TRUE(tester.IsFulfilled());

    ASSERT_EQ(platform_ptr->last_encodings_.size(), 1u);
    EXPECT_EQ(platform_ptr->last_encodings_[0].encoding_complexity,
              webrtc_complexity);

    auto* updated_parameters = sender->getParameters();
    ASSERT_EQ(updated_parameters->encodings().size(), 1u);
    ASSERT_TRUE(updated_parameters->encodings()[0]->hasEncodingComplexity());
    EXPECT_EQ(updated_parameters->encodings()[0]->encodingComplexity().AsEnum(),
              idl_complexity);
  }

  // Clearing encodingComplexity resets native encoding_complexity to nullopt.
  auto* parameters = sender->getParameters();
  ASSERT_EQ(parameters->encodings().size(), 1u);
  HeapVector<Member<RTCRtpEncodingParameters>> cleared_encodings;
  cleared_encodings.push_back(RTCRtpEncodingParameters::Create());
  parameters->setEncodings(cleared_encodings);

  auto* options = RTCSetParameterOptions::Create();
  auto promise = sender->setParameters(scope.GetScriptState(), parameters,
                                       options, scope.GetExceptionState());
  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());

  ASSERT_EQ(platform_ptr->last_encodings_.size(), 1u);
  EXPECT_EQ(platform_ptr->last_encodings_[0].encoding_complexity, std::nullopt);
  EXPECT_FALSE(
      sender->getParameters()->encodings()[0]->hasEncodingComplexity());
}

TEST_F(RTCRtpSenderTest, SetParametersEncodingComplexityIgnoredForAudio) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);

  auto platform = std::make_unique<EncodingsFakeRTCRtpSenderPlatform>();
  auto* platform_ptr = platform.get();
  auto* sender = CreateSender(pc, std::move(platform), "audio");

  auto* parameters = sender->getParameters();
  ASSERT_EQ(parameters->encodings().size(), 1u);
  parameters->encodings()[0]->setEncodingComplexity(
      V8RTCEncodingComplexity::Enum::kHigh);

  auto* options = RTCSetParameterOptions::Create();
  auto promise = sender->setParameters(scope.GetScriptState(), parameters,
                                       options, scope.GetExceptionState());
  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());

  ASSERT_EQ(platform_ptr->last_encodings_.size(), 1u);
  EXPECT_EQ(platform_ptr->last_encodings_[0].encoding_complexity, std::nullopt);
  EXPECT_FALSE(
      sender->getParameters()->encodings()[0]->hasEncodingComplexity());
}

TEST_F(RTCRtpSenderTest, EncodingComplexityGatedByRuntimeEnabledFeature) {
  V8TestingScope scope;
  v8::Isolate* isolate = scope.GetIsolate();
  v8::Local<v8::Context> context = scope.GetContext();

  v8::Local<v8::Object> js_dict = v8::Object::New(isolate);
  v8::Local<v8::String> key = V8String(isolate, "encodingComplexity");
  ASSERT_TRUE(js_dict->Set(context, key, V8String(isolate, "very-high"))
                  .FromMaybe(false));

  {
    ScopedRTCEncodingComplexityForTest disabled(false);
    auto* parsed = NativeValueTraits<RTCRtpEncodingParameters>::NativeValue(
        isolate, js_dict, scope.GetExceptionState());
    ASSERT_FALSE(scope.GetExceptionState().HadException());
    EXPECT_FALSE(parsed->hasEncodingComplexity());

    auto* dict_with_value = RTCRtpEncodingParameters::Create();
    dict_with_value->setEncodingComplexity(
        V8RTCEncodingComplexity::Enum::kHigh);
    v8::Local<v8::Value> v8_val = ToV8Traits<RTCRtpEncodingParameters>::ToV8(
        scope.GetScriptState(), dict_with_value);
    ASSERT_TRUE(v8_val->IsObject());
    EXPECT_FALSE(v8_val.As<v8::Object>()->Has(context, key).FromMaybe(true));
  }

  {
    ScopedRTCEncodingComplexityForTest enabled(true);
    auto* parsed = NativeValueTraits<RTCRtpEncodingParameters>::NativeValue(
        isolate, js_dict, scope.GetExceptionState());
    ASSERT_FALSE(scope.GetExceptionState().HadException());
    ASSERT_TRUE(parsed->hasEncodingComplexity());
    EXPECT_EQ(parsed->encodingComplexity().AsEnum(),
              V8RTCEncodingComplexity::Enum::kVeryHigh);

    v8::Local<v8::Value> v8_val = ToV8Traits<RTCRtpEncodingParameters>::ToV8(
        scope.GetScriptState(), parsed);
    ASSERT_TRUE(v8_val->IsObject());
    EXPECT_TRUE(v8_val.As<v8::Object>()->Has(context, key).FromMaybe(false));
  }
}

TEST_F(RTCRtpSenderTest, SetParametersFailsOnNativeRejection) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);

  auto platform = std::make_unique<RejectingFakeRTCRtpSenderPlatform>();
  auto* platform_ptr = platform.get();
  auto* sender = CreateSender(pc, std::move(platform));

  auto* parameters = sender->getParameters();
  auto* options = RTCSetParameterOptions::Create();

  auto promise = sender->setParameters(scope.GetScriptState(), parameters,
                                       options, scope.GetExceptionState());

  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());

  // We DO expect it to be called here, but rejected by the native callback.
  EXPECT_TRUE(platform_ptr->set_parameters_called_);

  // Blink bridges webrtc::RTCErrorType::UNSUPPORTED_PARAMETER to
  // OperationError.
  DOMException* exception =
      V8DOMException::ToWrappable(scope.GetIsolate(), tester.Value().V8Value());
  ASSERT_TRUE(exception);
  EXPECT_EQ(exception->name(), "OperationError");
}

namespace {

RTCRtpScriptTransform::GenerateKeyFrameRequestResult RunGenerateKeyFrame(
    RTCRtpSender* sender,
    const String& rid,
    Vector<String>* selected_rids) {
  auto result =
      RTCRtpScriptTransform::GenerateKeyFrameRequestResult::kInvalidState;
  bool called = false;
  selected_rids->clear();
  sender->GenerateKeyFrame(
      rid, blink::scheduler::GetSingleThreadTaskRunnerForTesting(),
      CrossThreadBindOnce(
          [](bool* called_out,
             RTCRtpScriptTransform::GenerateKeyFrameRequestResult* result_out,
             Vector<String>* rids_out,
             const RTCRtpScriptTransform::GenerateKeyFrameRequestResult r,
             Vector<String> rids) {
            *called_out = true;
            *result_out = r;
            *rids_out = std::move(rids);
          },
          CrossThreadUnretained(&called), CrossThreadUnretained(&result),
          CrossThreadUnretained(selected_rids)),
      CrossThreadBindOnce(
          [](const RTCRtpScriptTransform::GenerateKeyFrameRequestResult) {}));
  test::RunPendingTasks();
  EXPECT_TRUE(called);
  return result;
}

}  // namespace

TEST_F(RTCRtpSenderTest, GenerateKeyFrameSelectsActiveLayers) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);

  auto platform = std::make_unique<EncodingsFakeRTCRtpSenderPlatform>();
  webrtc::RtpEncodingParameters layer0;
  layer0.rid = "0";
  layer0.active = true;
  webrtc::RtpEncodingParameters layer1;
  layer1.rid = "1";
  layer1.active = false;
  webrtc::RtpEncodingParameters layer2;
  layer2.rid = "2";
  layer2.active = true;
  platform->last_encodings_ = {layer0, layer1, layer2};

  auto* platform_ptr = platform.get();
  auto* sender = CreateSender(pc, std::move(platform));

  // Without a track attached (even with no transceiver), GenerateKeyFrame
  // selects the active layers and delegates to the platform sender.
  Vector<String> selected_rids;
  EXPECT_EQ(RunGenerateKeyFrame(sender, /*rid=*/String(), &selected_rids),
            RTCRtpScriptTransform::GenerateKeyFrameRequestResult::kSuccess);
  EXPECT_THAT(selected_rids, testing::ElementsAre("0", "2"));
  EXPECT_EQ(platform_ptr->generate_keyframe_call_count_, 1);

  auto* dummy_transceiver = pc->addTransceiver(
      MakeGarbageCollected<V8UnionMediaStreamTrackOrString>("video"),
      RTCRtpTransceiverInit::Create(), scope.GetExceptionState());
  ASSERT_TRUE(dummy_transceiver);
  sender->SetTrack(dummy_transceiver->receiver()->track());

  // Ridless call selects all active layers ("0" and "2") in order.
  EXPECT_EQ(RunGenerateKeyFrame(sender, /*rid=*/String(), &selected_rids),
            RTCRtpScriptTransform::GenerateKeyFrameRequestResult::kSuccess);
  EXPECT_THAT(selected_rids, testing::ElementsAre("0", "2"));

  // Requesting an inactive layer ("1") fails with kNotFound.
  EXPECT_EQ(RunGenerateKeyFrame(sender, "1", &selected_rids),
            RTCRtpScriptTransform::GenerateKeyFrameRequestResult::kNotFound);
  EXPECT_TRUE(selected_rids.empty());

  // Legacy SSRC simulcast (multiple active encodings with empty rid)
  // deduplicates `selected_rids` to a single empty string.
  webrtc::RtpEncodingParameters ssrc_layer;
  ssrc_layer.active = true;
  platform_ptr->last_encodings_ = {ssrc_layer, ssrc_layer};
  EXPECT_EQ(RunGenerateKeyFrame(sender, /*rid=*/String(), &selected_rids),
            RTCRtpScriptTransform::GenerateKeyFrameRequestResult::kSuccess);
  EXPECT_THAT(selected_rids, testing::ElementsAre(""));

  // Closed PeerConnection returns kClosedOrStopped without calling platform.
  int call_count_before_close = platform_ptr->generate_keyframe_call_count_;
  pc->close();
  EXPECT_EQ(
      RunGenerateKeyFrame(sender, /*rid=*/String(), &selected_rids),
      RTCRtpScriptTransform::GenerateKeyFrameRequestResult::kClosedOrStopped);
  EXPECT_TRUE(selected_rids.empty());
  EXPECT_EQ(platform_ptr->generate_keyframe_call_count_,
            call_count_before_close);
}

TEST_F(RTCRtpSenderTest,
       GenerateKeyFrameSelectsActiveRidsWhenTransceiverInactive) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);

  auto platform = std::make_unique<EncodingsFakeRTCRtpSenderPlatform>();
  webrtc::RtpEncodingParameters layer0;
  layer0.rid = "0";
  layer0.active = true;
  webrtc::RtpEncodingParameters layer1;
  layer1.rid = "1";
  layer1.active = false;
  webrtc::RtpEncodingParameters layer2;
  layer2.rid = "2";
  layer2.active = true;
  platform->last_encodings_ = {layer0, layer1, layer2};

  auto* platform_ptr = platform.get();
  auto* sender = CreateSender(pc, std::move(platform));

  auto* dummy_transceiver = pc->addTransceiver(
      MakeGarbageCollected<V8UnionMediaStreamTrackOrString>("video"),
      RTCRtpTransceiverInit::Create(), scope.GetExceptionState());
  ASSERT_TRUE(dummy_transceiver);
  sender->SetTrack(dummy_transceiver->receiver()->track());

  auto task_runner = blink::scheduler::GetSingleThreadTaskRunnerForTesting();
  auto* inactive_transceiver = MakeGarbageCollected<RTCRtpTransceiver>(
      pc,
      std::make_unique<FakeRTCRtpTransceiverImpl>(
          "0", FakeRTCRtpSenderImpl("track_id", {}, task_runner),
          FakeRTCRtpReceiverImpl("recv_id", {}, task_runner),
          webrtc::RtpTransceiverDirection::kInactive,
          webrtc::RtpTransceiverDirection::kInactive),
      sender, dummy_transceiver->receiver());
  ASSERT_TRUE(inactive_transceiver->currentDirection().has_value());
  EXPECT_EQ(inactive_transceiver->currentDirection()->AsEnum(),
            V8RTCRtpTransceiverDirection::Enum::kInactive);

  // While the transceiver is negotiated inactive, `GenerateKeyFrame` still
  // selects the active layers and delegates to the platform sender (WebRTC
  // treats non-sending senders as a no-op).
  Vector<String> selected_rids;
  EXPECT_EQ(RunGenerateKeyFrame(sender, /*rid=*/String(), &selected_rids),
            RTCRtpScriptTransform::GenerateKeyFrameRequestResult::kSuccess);
  EXPECT_THAT(selected_rids, testing::ElementsAre("0", "2"));
  EXPECT_EQ(platform_ptr->generate_keyframe_call_count_, 1);
}

TEST_F(RTCRtpSenderTest, GenerateKeyFrameRejectsNotFoundWhenNoActiveLayers) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);

  auto platform = std::make_unique<EncodingsFakeRTCRtpSenderPlatform>();
  webrtc::RtpEncodingParameters layer0;
  layer0.rid = "0";
  layer0.active = false;
  webrtc::RtpEncodingParameters layer1;
  layer1.rid = "1";
  layer1.active = false;
  platform->last_encodings_ = {layer0, layer1};

  auto* sender = CreateSender(pc, std::move(platform));

  Vector<String> selected_rids;
  EXPECT_EQ(RunGenerateKeyFrame(sender, /*rid=*/String(), &selected_rids),
            RTCRtpScriptTransform::GenerateKeyFrameRequestResult::kNotFound);
  EXPECT_TRUE(selected_rids.empty());
}

TEST_F(RTCRtpSenderTest, GenerateKeyFrameRejectsNotFoundWhenTrackEnded) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);

  auto platform = std::make_unique<EncodingsFakeRTCRtpSenderPlatform>();
  webrtc::RtpEncodingParameters layer0;
  layer0.rid = "0";
  layer0.active = true;
  platform->last_encodings_ = {layer0};

  auto* platform_ptr = platform.get();
  auto* sender = CreateSender(pc, std::move(platform));

  auto* dummy_transceiver = pc->addTransceiver(
      MakeGarbageCollected<V8UnionMediaStreamTrackOrString>("video"),
      RTCRtpTransceiverInit::Create(), scope.GetExceptionState());
  ASSERT_TRUE(dummy_transceiver);
  MediaStreamTrack* track = dummy_transceiver->receiver()->track();
  sender->SetTrack(track);
  track->stopTrack(scope.GetExecutionContext());
  ASSERT_TRUE(track->Ended());

  Vector<String> selected_rids;
  EXPECT_EQ(RunGenerateKeyFrame(sender, /*rid=*/String(), &selected_rids),
            RTCRtpScriptTransform::GenerateKeyFrameRequestResult::kNotFound);
  EXPECT_TRUE(selected_rids.empty());
  EXPECT_EQ(RunGenerateKeyFrame(sender, "0", &selected_rids),
            RTCRtpScriptTransform::GenerateKeyFrameRequestResult::kNotFound);
  EXPECT_TRUE(selected_rids.empty());
  EXPECT_EQ(platform_ptr->generate_keyframe_call_count_, 0);
}

// Regression test for crbug.com/595034511. Verify that when
// WebRtcDeferReplaceTrackTask is enabled, closing the peer connection while
// replaceTrack() is in flight leaves the promise pending.
TEST_F(RTCRtpSenderTest,
       ReplaceTrackLeavesPromisePendingAfterPeerConnectionClose) {
  ScopedWebRtcDeferReplaceTrackTaskForTest scoped_feature(true);
  std::optional<ReplaceTrackSettlement> result =
      RunReplaceTrackAndClosePeerConnection();
  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE(result->succeed_fulfilled);
  EXPECT_FALSE(result->succeed_rejected);
  EXPECT_FALSE(result->fail_fulfilled);
  EXPECT_FALSE(result->fail_rejected);
}

// Regression test for crbug.com/595034511. Verify that when the
// WebRtcDeferReplaceTrackTask kill switch is disabled, closing the peer
// connection while replaceTrack() is in flight still settles the promise.
TEST_F(
    RTCRtpSenderTest,
    ReplaceTrackSettlesPromiseAfterPeerConnectionCloseWhenKillSwitchDisabled) {
  ScopedWebRtcDeferReplaceTrackTaskForTest scoped_feature(false);
  std::optional<ReplaceTrackSettlement> result =
      RunReplaceTrackAndClosePeerConnection();
  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result->succeed_fulfilled);
  EXPECT_TRUE(result->fail_rejected);
}

class RTCRtpSenderEncodedSourceTest : public RTCRtpSenderTest {};

TEST_F(RTCRtpSenderEncodedSourceTest,
       CreateVideoEncodedSourceSenderDestroyedRejects) {
  V8TestingScope scope;
  auto* resolver = MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(
      scope.GetScriptState());
  auto promise = resolver->Promise();

  RTCRtpSenderEncodedSource::CreateVideoEncodedSource(
      CrossThreadWeakHandle<RTCRtpSender>(nullptr),
      scope.GetExecutionContext()->GetTaskRunner(
          TaskType::kInternalMediaRealTime),
      MakeCrossThreadHandle(resolver), scope.GetScriptState(),
      CustomEventMessage());

  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());

  DOMException* exception =
      V8DOMException::ToWrappable(scope.GetIsolate(), tester.Value().V8Value());
  ASSERT_TRUE(exception);
  EXPECT_EQ(exception->name(), "InvalidStateError");
  EXPECT_EQ(exception->message(), "Sender destroyed");
}

TEST_F(RTCRtpSenderEncodedSourceTest,
       CreateVideoEncodedSourceFailedToCreateInjectorRejects) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);

  auto platform = std::make_unique<FakeRTCRtpSenderPlatform>();
  auto* sender = CreateSender(pc, std::move(platform));

  auto* resolver = MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(
      scope.GetScriptState());
  auto promise = resolver->Promise();

  RTCRtpSenderEncodedSource::CreateVideoEncodedSource(
      MakeCrossThreadWeakHandle(sender),
      scope.GetExecutionContext()->GetTaskRunner(
          TaskType::kInternalMediaRealTime),
      MakeCrossThreadHandle(resolver), scope.GetScriptState(),
      CustomEventMessage());

  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());

  DOMException* exception =
      V8DOMException::ToWrappable(scope.GetIsolate(), tester.Value().V8Value());
  ASSERT_TRUE(exception);
  EXPECT_EQ(exception->name(), "OperationError");
  EXPECT_EQ(exception->message(), "Failed to create injector");
}

TEST_F(RTCRtpSenderEncodedSourceTest,
       CreateAudioEncodedSourceSenderDestroyedRejects) {
  V8TestingScope scope;
  auto* resolver = MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(
      scope.GetScriptState());
  auto promise = resolver->Promise();

  RTCRtpSenderEncodedSource::CreateAudioEncodedSource(
      CrossThreadWeakHandle<RTCRtpSender>(nullptr),
      scope.GetExecutionContext()->GetTaskRunner(
          TaskType::kInternalMediaRealTime),
      MakeCrossThreadHandle(resolver), scope.GetScriptState(),
      CustomEventMessage());

  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());

  DOMException* exception =
      V8DOMException::ToWrappable(scope.GetIsolate(), tester.Value().V8Value());
  ASSERT_TRUE(exception);
  EXPECT_EQ(exception->name(), "InvalidStateError");
  EXPECT_EQ(exception->message(), "Sender destroyed");
}

TEST_F(RTCRtpSenderEncodedSourceTest,
       CreateAudioEncodedSourceFailedToCreateInjectorRejects) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);

  auto platform = std::make_unique<FakeRTCRtpSenderPlatform>();
  auto* sender = CreateSender(pc, std::move(platform));

  auto* resolver = MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(
      scope.GetScriptState());
  auto promise = resolver->Promise();

  RTCRtpSenderEncodedSource::CreateAudioEncodedSource(
      MakeCrossThreadWeakHandle(sender),
      scope.GetExecutionContext()->GetTaskRunner(
          TaskType::kInternalMediaRealTime),
      MakeCrossThreadHandle(resolver), scope.GetScriptState(),
      CustomEventMessage());

  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());

  DOMException* exception =
      V8DOMException::ToWrappable(scope.GetIsolate(), tester.Value().V8Value());
  ASSERT_TRUE(exception);
  EXPECT_EQ(exception->name(), "OperationError");
  EXPECT_EQ(exception->message(), "Failed to create injector");
}

// Parameterized by the media kind of the sender.
class RTCRtpSenderTransformTest
    : public RTCRtpSenderTest,
      public testing::WithParamInterface<const char*> {
 public:
  void TearDown() override {
    // Release the transformer's reference to `sink_callback_`, so that the mock
    // is verified when the fixture is destroyed rather than whenever the sender
    // gets garbage collected.
    if (!sender_) {
      return;
    }
    if (IsAudio()) {
      sender_->web_sender()
          ->GetEncodedAudioStreamTransformer()
          ->UnregisterTransformedFrameCallback();
    } else {
      sender_->web_sender()
          ->GetEncodedVideoStreamTransformer()
          ->UnregisterTransformedFrameSinkCallback(kSsrc);
    }
  }

 protected:
  static constexpr uint32_t kSsrc = 1;

  bool IsAudio() const { return String(GetParam()) == "audio"; }

  // Creates a sender of kind GetParam() with `sink_callback_` registered as the
  // WebRTC sink of its encoded transformer.
  RTCRtpSender* CreateSenderWithSinkCallback(
      RTCPeerConnection* pc,
      bool require_encoded_insertable_streams = false) {
    auto platform = std::make_unique<FakeRTCRtpSenderPlatform>();
    if (IsAudio()) {
      platform->GetEncodedAudioStreamTransformer()
          ->RegisterTransformedFrameCallback(sink_callback_);
    } else {
      platform->GetEncodedVideoStreamTransformer()
          ->RegisterTransformedFrameSinkCallback(sink_callback_, kSsrc);
    }
    sender_ = MakeGarbageCollected<RTCRtpSender>(
        pc, std::move(platform), GetParam(), /*track=*/nullptr,
        MediaStreamVector(), require_encoded_insertable_streams,
        blink::scheduler::GetSingleThreadTaskRunnerForTesting());
    return sender_.Get();
  }

  const webrtc::scoped_refptr<testing::StrictMock<MockTransformedFrameCallback>>
      sink_callback_ = webrtc::make_ref_counted<
          testing::StrictMock<MockTransformedFrameCallback>>();
  Persistent<RTCRtpSender> sender_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         RTCRtpSenderTransformTest,
                         testing::Values("audio", "video"));

TEST_P(RTCRtpSenderTransformTest, LateTransformStopsShortCircuiting) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);
  RTCRtpSender* sender = CreateSenderWithSinkCallback(pc);

  // No transform is set when the short circuit task runs.
  EXPECT_CALL(*sink_callback_, StartShortCircuiting);
  test::RunPendingTasks();
  testing::Mock::VerifyAndClearExpectations(sink_callback_.get());

  // Frames must not bypass a transform that is set later.
  EXPECT_CALL(*sink_callback_, StopShortCircuiting);
  auto* transform = MakeGarbageCollected<RTCRtpScriptTransform>();
  sender->setTransform(transform, scope.GetExceptionState());
  EXPECT_EQ(sender->transform(), transform);
  testing::Mock::VerifyAndClearExpectations(sink_callback_.get());

  // Replacing the transform keeps frames going through the transform.
  sender->setTransform(MakeGarbageCollected<RTCRtpScriptTransform>(),
                       scope.GetExceptionState());

  // Without a transform, frames pass through untransformed.
  EXPECT_CALL(*sink_callback_, StartShortCircuiting);
  sender->setTransform(nullptr, scope.GetExceptionState());
  EXPECT_FALSE(sender->transform());
  EXPECT_FALSE(scope.GetExceptionState().HadException());
}

TEST_P(RTCRtpSenderTransformTest, NullTransformStartsShortCircuiting) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);
  RTCRtpSender* sender = CreateSenderWithSinkCallback(pc);

  // The transform is set before the short circuit task runs, so the task
  // leaves the frames going through the transform.
  sender->setTransform(MakeGarbageCollected<RTCRtpScriptTransform>(),
                       scope.GetExceptionState());
  test::RunPendingTasks();
  testing::Mock::VerifyAndClearExpectations(sink_callback_.get());

  EXPECT_CALL(*sink_callback_, StartShortCircuiting);
  sender->setTransform(nullptr, scope.GetExceptionState());
  EXPECT_FALSE(scope.GetExceptionState().HadException());

  // Encoded streams would not get any frames now.
  EXPECT_FALSE(sender->createEncodedStreams(scope.GetScriptState(),
                                            scope.GetExceptionState()));
  EXPECT_EQ(scope.GetExceptionState().CodeAs<DOMExceptionCode>(),
            DOMExceptionCode::kInvalidStateError);
}

TEST_P(RTCRtpSenderTransformTest, TransformClearedBeforeShortCircuitTask) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);
  RTCRtpSender* sender = CreateSenderWithSinkCallback(pc);

  // Encoded streams can still be created until the short circuit task runs, so
  // clearing the transform leaves short circuiting to that task.
  sender->setTransform(MakeGarbageCollected<RTCRtpScriptTransform>(),
                       scope.GetExceptionState());
  sender->setTransform(nullptr, scope.GetExceptionState());
  testing::Mock::VerifyAndClearExpectations(sink_callback_.get());

  EXPECT_CALL(*sink_callback_, StartShortCircuiting);
  test::RunPendingTasks();
}

TEST_P(RTCRtpSenderTransformTest,
       NoShortCircuitingWhenEncodedInsertableStreamsAreRequired) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);
  RTCRtpSender* sender = CreateSenderWithSinkCallback(
      pc, /*require_encoded_insertable_streams=*/true);

  // `sink_callback_` is a StrictMock, so any short circuiting request fails the
  // test.
  test::RunPendingTasks();
  sender->setTransform(MakeGarbageCollected<RTCRtpScriptTransform>(),
                       scope.GetExceptionState());
  sender->setTransform(nullptr, scope.GetExceptionState());
  EXPECT_FALSE(scope.GetExceptionState().HadException());
}

TEST_P(RTCRtpSenderTransformTest,
       CreateEncodedStreamsStaysTooLateAfterLateTransform) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);
  RTCRtpSender* sender = CreateSenderWithSinkCallback(pc);

  EXPECT_CALL(*sink_callback_, StartShortCircuiting);
  test::RunPendingTasks();
  EXPECT_CALL(*sink_callback_, StopShortCircuiting);
  sender->setTransform(MakeGarbageCollected<RTCRtpScriptTransform>(),
                       scope.GetExceptionState());

  EXPECT_FALSE(sender->createEncodedStreams(scope.GetScriptState(),
                                            scope.GetExceptionState()));
  EXPECT_EQ(scope.GetExceptionState().CodeAs<DOMExceptionCode>(),
            DOMExceptionCode::kInvalidStateError);
}

// Regression test for crbug.com/589815784: destroying the transform's execution
// context must reset the transformer callback even if the Blink RTCRtpSender
// wrapper has already been garbage collected while the underlying stream
// transformer is still alive.
TEST_P(RTCRtpSenderTransformTest,
       DisconnectCallbackResetsTransformerAfterSenderGC) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);

  auto task_runner = blink::scheduler::GetSingleThreadTaskRunnerForTesting();
  RTCEncodedAudioStreamTransformer audio_transformer(task_runner);
  RTCEncodedVideoStreamTransformer video_transformer(task_runner,
                                                     /*metronome=*/nullptr);
  auto platform = std::make_unique<FakeRTCRtpSenderPlatform>(
      &audio_transformer, &video_transformer);
  WeakPersistent<RTCRtpSender> weak_sender;
  Persistent<RTCRtpScriptTransform> transform =
      MakeGarbageCollected<RTCRtpScriptTransform>();
  Persistent<RTCRtpScriptTransformer> script_transformer =
      MakeGarbageCollected<RTCRtpScriptTransformer>(
          scope.GetScriptState(), CustomEventMessage(), task_runner,
          MakeCrossThreadWeakHandle(transform.Get()));
  transform->SetRtpTransformer(
      MakeCrossThreadWeakHandle(script_transformer.Get()), task_runner);

  {
    auto* sender = MakeGarbageCollected<RTCRtpSender>(
        pc, std::move(platform), GetParam(), /*track=*/nullptr,
        MediaStreamVector(), /*require_encoded_insertable_streams=*/true,
        task_runner);
    weak_sender = sender;
    sender->setTransform(transform.Get(), scope.GetExceptionState());
    ASSERT_FALSE(scope.GetExceptionState().HadException());
  }

  test::RunPendingTasks();
  EXPECT_TRUE(IsAudio() ? audio_transformer.HasTransformerCallback()
                        : video_transformer.HasTransformerCallback());

  ThreadState::Current()->CollectAllGarbageForTesting();
  ASSERT_FALSE(weak_sender);

  scope.GetExecutionContext()->NotifyContextDestroyed();
  EXPECT_FALSE(IsAudio() ? audio_transformer.HasTransformerCallback()
                         : video_transformer.HasTransformerCallback());
}

}  // namespace blink
