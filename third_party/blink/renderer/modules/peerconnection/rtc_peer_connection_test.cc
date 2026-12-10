// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/peerconnection/rtc_peer_connection.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/test/metrics/histogram_tester.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "mojo/public/cpp/bindings/pending_associated_remote.h"
#include "services/network/public/cpp/connection_allowlist.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/frame/policy_container.mojom-blink-forward.h"
#include "third_party/blink/public/mojom/frame/policy_container.mojom-blink.h"
#include "third_party/blink/public/platform/platform.h"
#include "third_party/blink/public/platform/scheduler/test/renderer_scheduler_test_support.h"
#include "third_party/blink/public/platform/web_string.h"
#include "third_party/blink/public/web/modules/mediastream/media_stream_video_source.h"
#include "third_party/blink/public/web/web_heap.h"
#include "third_party/blink/public/web/web_script_source.h"
#include "third_party/blink/renderer/bindings/core/v8/dictionary.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/to_v8_traits.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_object_string.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_string_stringsequence.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_void_function.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_answer_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_configuration.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_data_channel_init.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_ice_candidate_init.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_ice_connection_state.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_ice_gathering_state.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_ice_server.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_offer_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_peer_connection_error_callback.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_peer_connection_state.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_priority_type.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_rtp_encoding_parameters.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_rtp_header_encryption_policy.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_rtp_transceiver_init.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_sdp_type.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_session_description_callback.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_session_description_init.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_signaling_state.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_mediastreamtrack_string.h"
#include "third_party/blink/renderer/core/frame/policy_container.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/loader/empty_clients.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/modules/mediastream/media_stream.h"
#include "third_party/blink/renderer/modules/mediastream/media_stream_track.h"
#include "third_party/blink/renderer/modules/mediastream/media_stream_track_impl.h"
#include "third_party/blink/renderer/modules/mediastream/media_stream_video_track.h"
#include "third_party/blink/renderer/modules/mediastream/mock_media_stream_video_source.h"
#include "third_party/blink/renderer/modules/peerconnection/mock_rtc_peer_connection_handler_platform.h"
#include "third_party/blink/renderer/modules/peerconnection/rtc_certificate.h"
#include "third_party/blink/renderer/modules/peerconnection/rtc_peer_connection_handler.h"
#include "third_party/blink/renderer/modules/peerconnection/rtc_rtp_receiver.h"
#include "third_party/blink/renderer/modules/peerconnection/rtc_rtp_transceiver.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_audio_track.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_component_impl.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_source.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_track_platform.h"
#include "third_party/blink/renderer/platform/peerconnection/rtc_rtp_receiver_platform.h"
#include "third_party/blink/renderer/platform/peerconnection/rtc_rtp_sender_platform.h"
#include "third_party/blink/renderer/platform/peerconnection/rtc_rtp_transceiver_platform.h"
#include "third_party/blink/renderer/platform/peerconnection/rtc_session_description_platform.h"
#include "third_party/blink/renderer/platform/peerconnection/rtc_session_description_request.h"
#include "third_party/blink/renderer/platform/peerconnection/rtc_void_request.h"
#include "third_party/blink/renderer/platform/testing/io_task_runner_testing_platform_support.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/testing_platform_support.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/ref_counted.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "third_party/webrtc/api/crypto/crypto_options.h"
#include "third_party/webrtc/api/peer_connection_interface.h"
#include "third_party/webrtc/api/rtc_error.h"
#include "ui/gfx/geometry/size.h"
#include "v8/include/v8.h"

namespace blink {

class RTCOfferOptionsPlatform;

class RTCPeerConnectionTest : public testing::Test {
 public:
  RTCPeerConnection* CreatePC(V8TestingScope& scope) {
    RTCConfiguration* config = RTCConfiguration::Create();
    RTCIceServer* ice_server = RTCIceServer::Create();
    ice_server->setUrl("stun:fake.stun.url");
    HeapVector<Member<RTCIceServer>> ice_servers;
    ice_servers.push_back(ice_server);
    config->setIceServers(ice_servers);
    RTCPeerConnection::SetRtcPeerConnectionHandlerFactoryForTesting(
        base::BindRepeating(
            &RTCPeerConnectionTest::CreateRTCPeerConnectionHandler,
            base::Unretained(this)));
    return RTCPeerConnection::Create(scope.GetExecutionContext(), config,
                                     scope.GetExceptionState());
  }

  virtual std::unique_ptr<RTCPeerConnectionHandler>
  CreateRTCPeerConnectionHandler() {
    return std::make_unique<MockRTCPeerConnectionHandlerPlatform>();
  }

  MediaStreamTrack* CreateTrack(V8TestingScope& scope,
                                MediaStreamSource::StreamType type,
                                String id) {
    auto platform_source = std::make_unique<MockMediaStreamVideoSource>();
    auto* platform_source_ptr = platform_source.get();
    auto* source = MakeGarbageCollected<MediaStreamSource>(
        "sourceId", type, "sourceName", /*remote=*/false,
        std::move(platform_source));
    std::unique_ptr<MediaStreamTrackPlatform> platform_track;
    if (type == MediaStreamSource::kTypeAudio) {
      platform_track =
          std::make_unique<MediaStreamAudioTrack>(/*is_local_track=*/true);
    } else {
      platform_track = std::make_unique<MediaStreamVideoTrack>(
          platform_source_ptr,
          MediaStreamVideoSource::ConstraintsOnceCallback(),
          /*enabled=*/true);
    }
    auto* component = MakeGarbageCollected<MediaStreamComponentImpl>(
        id, source, std::move(platform_track));
    return MakeGarbageCollected<MediaStreamTrackImpl>(
        scope.GetExecutionContext(), component);
  }

  std::string GetExceptionMessage(V8TestingScope& scope) {
    DummyExceptionStateForTesting& exception_state = scope.GetExceptionState();
    return exception_state.HadException() ? exception_state.Message().Utf8()
                                          : "";
  }

  void AddStream(V8TestingScope& scope,
                 RTCPeerConnection* pc,
                 MediaStream* stream) {
    pc->addStream(scope.GetScriptState(), stream, scope.GetExceptionState());
    EXPECT_EQ("", GetExceptionMessage(scope));
  }

  void RemoveStream(V8TestingScope& scope,
                    RTCPeerConnection* pc,
                    MediaStream* stream) {
    pc->removeStream(stream, scope.GetExceptionState());
    EXPECT_EQ("", GetExceptionMessage(scope));
  }

 protected:
  test::TaskEnvironment task_environment_;
  ScopedTestingPlatformSupport<IOTaskRunnerTestingPlatformSupport> platform_;
};

TEST_F(RTCPeerConnectionTest, GetAudioTrack) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  EXPECT_EQ("", GetExceptionMessage(scope));
  ASSERT_TRUE(pc);

  MediaStreamTrack* track =
      CreateTrack(scope, MediaStreamSource::kTypeAudio, "audioTrack");
  HeapVector<Member<MediaStreamTrack>> tracks;
  tracks.push_back(track);
  MediaStream* stream =
      MediaStream::Create(scope.GetExecutionContext(), tracks);
  ASSERT_TRUE(stream);

  EXPECT_FALSE(pc->GetTrackForTesting(track->Component()));
  AddStream(scope, pc, stream);
  EXPECT_TRUE(pc->GetTrackForTesting(track->Component()));
}

TEST_F(RTCPeerConnectionTest, GetVideoTrack) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  EXPECT_EQ("", GetExceptionMessage(scope));
  ASSERT_TRUE(pc);

  MediaStreamTrack* track =
      CreateTrack(scope, MediaStreamSource::kTypeVideo, "videoTrack");
  HeapVector<Member<MediaStreamTrack>> tracks;
  tracks.push_back(track);
  MediaStream* stream =
      MediaStream::Create(scope.GetExecutionContext(), tracks);
  ASSERT_TRUE(stream);

  EXPECT_FALSE(pc->GetTrackForTesting(track->Component()));
  AddStream(scope, pc, stream);
  EXPECT_TRUE(pc->GetTrackForTesting(track->Component()));
}

TEST_F(RTCPeerConnectionTest, GetAudioAndVideoTrack) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  EXPECT_EQ("", GetExceptionMessage(scope));
  ASSERT_TRUE(pc);

  HeapVector<Member<MediaStreamTrack>> tracks;
  MediaStreamTrack* audio_track =
      CreateTrack(scope, MediaStreamSource::kTypeAudio, "audioTrack");
  tracks.push_back(audio_track);
  MediaStreamTrack* video_track =
      CreateTrack(scope, MediaStreamSource::kTypeVideo, "videoTrack");
  tracks.push_back(video_track);

  MediaStream* stream =
      MediaStream::Create(scope.GetExecutionContext(), tracks);
  ASSERT_TRUE(stream);

  EXPECT_FALSE(pc->GetTrackForTesting(audio_track->Component()));
  EXPECT_FALSE(pc->GetTrackForTesting(video_track->Component()));
  AddStream(scope, pc, stream);
  EXPECT_TRUE(pc->GetTrackForTesting(audio_track->Component()));
  EXPECT_TRUE(pc->GetTrackForTesting(video_track->Component()));
}

TEST_F(RTCPeerConnectionTest, GetTrackRemoveStreamAndGCAll) {
  V8TestingScope scope;
  Persistent<RTCPeerConnection> pc = CreatePC(scope);
  EXPECT_EQ("", GetExceptionMessage(scope));
  ASSERT_TRUE(pc);

  MediaStreamTrack* track =
      CreateTrack(scope, MediaStreamSource::kTypeAudio, "audioTrack");
  MediaStreamComponent* track_component = track->Component();

  {
    HeapVector<Member<MediaStreamTrack>> tracks;
    tracks.push_back(track);
    MediaStream* stream =
        MediaStream::Create(scope.GetExecutionContext(), tracks);
    ASSERT_TRUE(stream);

    EXPECT_FALSE(pc->GetTrackForTesting(track_component));
    AddStream(scope, pc, stream);
    EXPECT_TRUE(pc->GetTrackForTesting(track_component));

    RemoveStream(scope, pc, stream);
    // Transceivers will still reference the stream even after it is "removed".
    // To make the GC tests work, clear the stream from tracks so that the
    // stream does not keep tracks alive.
    while (!stream->getTracks().empty()) {
      stream->removeTrack(stream->getTracks()[0], scope.GetExceptionState());
    }
  }

  // This will destroy |MediaStream|, |MediaStreamTrack| and its
  // |MediaStreamComponent|, which will remove its mapping from the peer
  // connection.
  WebHeap::CollectAllGarbageForTesting();
  EXPECT_FALSE(pc->GetTrackForTesting(track_component));
}

TEST_F(RTCPeerConnectionTest,
       GetTrackRemoveStreamAndGCWithPersistentComponent) {
  V8TestingScope scope;
  Persistent<RTCPeerConnection> pc = CreatePC(scope);
  EXPECT_EQ("", GetExceptionMessage(scope));
  ASSERT_TRUE(pc);

  MediaStreamTrack* track =
      CreateTrack(scope, MediaStreamSource::kTypeAudio, "audioTrack");
  Persistent<MediaStreamComponent> track_component = track->Component();

  {
    HeapVector<Member<MediaStreamTrack>> tracks;
    tracks.push_back(track);
    MediaStream* stream =
        MediaStream::Create(scope.GetExecutionContext(), tracks);
    ASSERT_TRUE(stream);

    EXPECT_FALSE(pc->GetTrackForTesting(track_component.Get()));
    AddStream(scope, pc, stream);
    EXPECT_TRUE(pc->GetTrackForTesting(track_component.Get()));

    RemoveStream(scope, pc, stream);
    // Transceivers will still reference the stream even after it is "removed".
    // To make the GC tests work, clear the stream from tracks so that the
    // stream does not keep tracks alive.
    while (!stream->getTracks().empty()) {
      stream->removeTrack(stream->getTracks()[0], scope.GetExceptionState());
    }
  }

  // This will destroy |MediaStream| and |MediaStreamTrack| (but not
  // |MediaStreamComponent|), which will remove its mapping from the peer
  // connection.
  WebHeap::CollectAllGarbageForTesting();
  EXPECT_FALSE(pc->GetTrackForTesting(track_component.Get()));
}

enum class AsyncOperationAction {
  kLeavePending,
  kResolve,
  kReject,
};

template <typename RequestType>
void CompleteRequest(RequestType* request,
                     bool resolve,
                     const String& type,
                     const String& sdp);

template <>
void CompleteRequest(RTCVoidRequest* request,
                     bool resolve,
                     const String& type,
                     const String& sdp) {
  if (resolve) {
    request->RequestSucceeded();
  } else {
    request->RequestFailed(
        webrtc::RTCError(webrtc::RTCErrorType::INVALID_MODIFICATION));
  }
}

template <>
void CompleteRequest(RTCSessionDescriptionRequest* request,
                     bool resolve,
                     const String& type,
                     const String& sdp) {
  if (resolve) {
    auto* description =
        MakeGarbageCollected<RTCSessionDescriptionPlatform>(type, sdp);
    request->RequestSucceeded(description);
  } else {
    request->RequestFailed(
        webrtc::RTCError(webrtc::RTCErrorType::INVALID_MODIFICATION));
  }
}

template <typename RequestType>
void PostToCompleteRequest(AsyncOperationAction action,
                           RequestType* request,
                           const String& type = String(),
                           const String& sdp = String()) {
  switch (action) {
    case AsyncOperationAction::kLeavePending:
      return;
    case AsyncOperationAction::kResolve:
      scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
          FROM_HERE, BindOnce(&CompleteRequest<RequestType>,
                              WrapPersistent(request), true, type, sdp));
      return;
    case AsyncOperationAction::kReject:
      scheduler::GetSequencedTaskRunnerForTesting()->PostTask(
          FROM_HERE, BindOnce(&CompleteRequest<RequestType>,
                              WrapPersistent(request), false, type, sdp));
      return;
  }
}

class FakeRTCPeerConnectionHandlerPlatform
    : public MockRTCPeerConnectionHandlerPlatform {
 public:
  Vector<std::unique_ptr<RTCRtpTransceiverPlatform>> CreateOffer(
      RTCSessionDescriptionRequest* request,
      RTCOfferOptionsPlatform*) override {
    PostToCompleteRequest<RTCSessionDescriptionRequest>(
        async_operation_action_, request, "offer", created_sdp_);
    return {};
  }

  void CreateAnswer(RTCSessionDescriptionRequest* request,
                    RTCAnswerOptionsPlatform*) override {
    PostToCompleteRequest<RTCSessionDescriptionRequest>(
        async_operation_action_, request, "answer", created_sdp_);
  }

  void AddIceCandidate(RTCVoidRequest* request,
                       RTCIceCandidatePlatform*) override {
    PostToCompleteRequest<RTCVoidRequest>(async_operation_action_, request);
  }

  void SetLocalDescription(RTCVoidRequest* request) override {
    PostToCompleteRequest<RTCVoidRequest>(async_operation_action_, request);
  }

  void SetLocalDescription(RTCVoidRequest* request,
                           ParsedSessionDescription) override {
    PostToCompleteRequest<RTCVoidRequest>(async_operation_action_, request);
  }

  void SetRemoteDescription(RTCVoidRequest* request,
                            ParsedSessionDescription) override {
    PostToCompleteRequest<RTCVoidRequest>(async_operation_action_, request);
  }

  void set_async_operation_action(AsyncOperationAction action) {
    async_operation_action_ = action;
  }

  void set_created_sdp(const String& sdp) { created_sdp_ = sdp; }

 private:
  // Decides what to do with future async operations' promises/callbacks.
  AsyncOperationAction async_operation_action_ =
      AsyncOperationAction::kLeavePending;
  String created_sdp_;
};

TEST_F(RTCPeerConnectionTest, MediaStreamTrackStopsThrottling) {
  V8TestingScope scope;

  auto* scheduler = scope.GetFrame().GetFrameScheduler()->GetPageScheduler();
  EXPECT_FALSE(scheduler->OptedOutFromAggressiveThrottlingForTest());

  // Creating the RTCPeerConnection doesn't disable throttling.
  RTCPeerConnection* pc = CreatePC(scope);
  EXPECT_EQ("", GetExceptionMessage(scope));
  ASSERT_TRUE(pc);
  EXPECT_FALSE(scheduler->OptedOutFromAggressiveThrottlingForTest());

  // But creating a media stream track does.
  MediaStreamTrack* track =
      CreateTrack(scope, MediaStreamSource::kTypeAudio, "audioTrack");
  HeapVector<Member<MediaStreamTrack>> tracks;
  tracks.push_back(track);
  MediaStream* stream =
      MediaStream::Create(scope.GetExecutionContext(), tracks);
  ASSERT_TRUE(stream);
  EXPECT_TRUE(scheduler->OptedOutFromAggressiveThrottlingForTest());

  // Stopping the track disables the opt-out.
  track->stopTrack(scope.GetExecutionContext());
  EXPECT_FALSE(scheduler->OptedOutFromAggressiveThrottlingForTest());
}

TEST_F(RTCPeerConnectionTest, ConnectionAllowlistBlockIncrementsHistogram) {
  base::HistogramTester histogram_tester;

  // First, create the Connection Allowlist in the policy container. By default,
  // WebRTC is blocked.
  mojom::blink::PolicyContainerPoliciesPtr policies =
      mojom::blink::PolicyContainerPolicies::New();
  policies->connection_allowlists.enforced = network::ConnectionAllowlist();

  mojo::PendingAssociatedRemote<mojom::blink::PolicyContainerHost> stub_remote;
  std::unique_ptr<PolicyContainer> policy_container =
      std::make_unique<PolicyContainer>(std::move(stub_remote),
                                        std::move(policies));

  V8TestingScope scope;
  scope.GetExecutionContext()->SetPolicyContainer(std::move(policy_container));

  // Next, create the RTCPeerConnection. This should fail, and the target
  // histogram will be incremented accordingly.
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);
  histogram_tester.ExpectTotalCount(
      "WebRTC.PeerConnection.BlockedByConnectionAllowlist", 1);
  histogram_tester.ExpectBucketCount(
      "WebRTC.PeerConnection.BlockedByConnectionAllowlist", true, 1);
}

class RTCPeerConnectionSetLocalDescriptionTest : public RTCPeerConnectionTest {
 public:
  std::unique_ptr<RTCPeerConnectionHandler> CreateRTCPeerConnectionHandler()
      override {
    DCHECK(!handler_);
    auto handler = std::make_unique<FakeRTCPeerConnectionHandlerPlatform>();
    handler_ = handler.get();
    return handler;
  }

  FakeRTCPeerConnectionHandlerPlatform* handler() { return handler_; }

 private:
  raw_ptr<FakeRTCPeerConnectionHandlerPlatform> handler_ = nullptr;
};

TEST_F(RTCPeerConnectionSetLocalDescriptionTest,
       EmptySdpSetLocalDescriptionOffer) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);

  handler()->set_async_operation_action(AsyncOperationAction::kResolve);

  RTCSessionDescriptionInit* description = RTCSessionDescriptionInit::Create();
  description->setType(V8RTCSdpType::Enum::kOffer);
  description->setSdp("");

  // Since signaling state is kStable (allowed for offer), it should delegate
  // to parameterless SetLocalDescription(request) and resolve.
  auto promise = pc->setLocalDescription(scope.GetScriptState(), description,
                                         scope.GetExceptionState());
  EXPECT_FALSE(scope.GetExceptionState().HadException());

  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());
}

TEST_F(RTCPeerConnectionSetLocalDescriptionTest,
       EmptySdpSetLocalDescriptionAnswerMismatchesState) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);

  RTCSessionDescriptionInit* description = RTCSessionDescriptionInit::Create();
  description->setType(V8RTCSdpType::Enum::kAnswer);
  description->setSdp("");

  // Since type is answer but state is kStable (only allowed for offer),
  // it should throw synchronously.
  pc->setLocalDescription(scope.GetScriptState(), description,
                          scope.GetExceptionState());
  EXPECT_TRUE(scope.GetExceptionState().HadException());
  EXPECT_EQ(DOMExceptionCode::kInvalidStateError,
            scope.GetExceptionState().CodeAs<DOMExceptionCode>());
}

TEST_F(RTCPeerConnectionSetLocalDescriptionTest,
       EmptySdpSetLocalDescriptionAnswerAllowedState) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);

  handler()->set_async_operation_action(AsyncOperationAction::kResolve);

  // Transition to kHaveRemoteOffer.
  pc->DidModifyTransceivers(webrtc::PeerConnectionInterface::kHaveRemoteOffer,
                            {}, {},
                            /*is_remote_description_or_rollback=*/true);

  RTCSessionDescriptionInit* description = RTCSessionDescriptionInit::Create();
  description->setType(V8RTCSdpType::Enum::kAnswer);
  description->setSdp("");

  // Since signaling state is kHaveRemoteOffer (allowed for answer), it should
  // delegate and resolve successfully.
  auto promise = pc->setLocalDescription(scope.GetScriptState(), description,
                                         scope.GetExceptionState());
  EXPECT_FALSE(scope.GetExceptionState().HadException());

  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());
}

TEST_F(RTCPeerConnectionSetLocalDescriptionTest,
       EmptySdpSetLocalDescriptionOfferMismatchesState) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);

  // Transition to kHaveRemoteOffer.
  pc->DidModifyTransceivers(webrtc::PeerConnectionInterface::kHaveRemoteOffer,
                            {}, {},
                            /*is_remote_description_or_rollback=*/true);

  RTCSessionDescriptionInit* description = RTCSessionDescriptionInit::Create();
  description->setType(V8RTCSdpType::Enum::kOffer);
  description->setSdp("");

  // Since type is offer but state is kHaveRemoteOffer (only allowed for
  // answer/pranswer), it should throw synchronously.
  pc->setLocalDescription(scope.GetScriptState(), description,
                          scope.GetExceptionState());
  EXPECT_TRUE(scope.GetExceptionState().HadException());
  EXPECT_EQ(DOMExceptionCode::kInvalidStateError,
            scope.GetExceptionState().CodeAs<DOMExceptionCode>());
}

class FakeConfigurationRTCPeerConnectionHandler
    : public MockRTCPeerConnectionHandlerPlatform {
 public:
  bool Initialize(
      ExecutionContext*,
      const webrtc::PeerConnectionInterface::RTCConfiguration& configuration,
      WebLocalFrame*,
      ExceptionState&) override {
    configuration_ = configuration;
    return true;
  }

  const webrtc::PeerConnectionInterface::RTCConfiguration& GetConfiguration()
      const override {
    return configuration_;
  }

  webrtc::RTCErrorType SetConfiguration(
      const webrtc::PeerConnectionInterface::RTCConfiguration& configuration)
      override {
    if (set_configuration_error_ == webrtc::RTCErrorType::NONE) {
      configuration_ = configuration;
    }
    return set_configuration_error_;
  }

  void set_set_configuration_error(webrtc::RTCErrorType error) {
    set_configuration_error_ = error;
  }

 private:
  webrtc::PeerConnectionInterface::RTCConfiguration configuration_;
  webrtc::RTCErrorType set_configuration_error_ = webrtc::RTCErrorType::NONE;
};

class RTCPeerConnectionConfigurationTest : public RTCPeerConnectionTest {
 public:
  std::unique_ptr<RTCPeerConnectionHandler> CreateRTCPeerConnectionHandler()
      override {
    auto handler =
        std::make_unique<FakeConfigurationRTCPeerConnectionHandler>();
    handler_ = handler.get();
    return handler;
  }

  RTCPeerConnection* CreatePCWithConfiguration(V8TestingScope& scope,
                                               RTCConfiguration* config) {
    RTCPeerConnection::SetRtcPeerConnectionHandlerFactoryForTesting(
        base::BindRepeating(
            &RTCPeerConnectionConfigurationTest::CreateRTCPeerConnectionHandler,
            base::Unretained(this)));
    return RTCPeerConnection::Create(scope.GetExecutionContext(), config,
                                     scope.GetExceptionState());
  }

  // Creation fails before a handler is requested, so no factory is set.
  RTCPeerConnection* CreatePCWithInvalidConfiguration(
      V8TestingScope& scope,
      RTCConfiguration* config) {
    return RTCPeerConnection::Create(scope.GetExecutionContext(), config,
                                     scope.GetExceptionState());
  }

  static RTCIceServer* CreateIceServer(Vector<String> urls) {
    RTCIceServer* ice_server = RTCIceServer::Create();
    ice_server->setUrls(
        MakeGarbageCollected<V8UnionStringOrStringSequence>(std::move(urls)));
    return ice_server;
  }

  static RTCConfiguration* CreateConfiguration(RTCIceServer* ice_server) {
    RTCConfiguration* config = RTCConfiguration::Create();
    HeapVector<Member<RTCIceServer>> ice_servers;
    ice_servers.push_back(ice_server);
    config->setIceServers(ice_servers);
    return config;
  }

  FakeConfigurationRTCPeerConnectionHandler* handler() { return handler_; }

 private:
  raw_ptr<FakeConfigurationRTCPeerConnectionHandler> handler_ = nullptr;
};

TEST_F(RTCPeerConnectionConfigurationTest, GetConfigurationRoundTrip) {
  ScopedRtcRtpHeaderEncryptionPolicyForTest cryptex(true);
  ScopedRtcAudioJitterBufferMaxPacketsForTest jitter_buffer(true);
  V8TestingScope scope;
  RTCIceServer* turn = CreateIceServer(
      {"turn:turn.example.org?transport=udp", "turns:turn.example.org"});
  turn->setUsername("user");
  turn->setCredential("pass");
  RTCIceServer* stun = RTCIceServer::Create();
  stun->setUrls(
      MakeGarbageCollected<V8UnionStringOrStringSequence>("stun:example.org"));
  RTCConfiguration* config = RTCConfiguration::Create();
  config->setIceServers(HeapVector<Member<RTCIceServer>>({turn, stun}));
  config->setIceTransportPolicy(V8RTCIceTransportPolicy::Enum::kRelay);
  config->setBundlePolicy(V8RTCBundlePolicy::Enum::kMaxBundle);
  config->setRtcpMuxPolicy(V8RTCRtcpMuxPolicy::Enum::kRequire);
  config->setRtpHeaderEncryptionPolicy(
      V8RTCRtpHeaderEncryptionPolicy::Enum::kRequire);
  config->setIceCandidatePoolSize(3);
  config->setAlwaysNegotiateDataChannels(true);
  config->setRtcAudioJitterBufferMaxPackets(10);
  config->setRtcAudioJitterBufferFastAccelerate(true);
  config->setRtcAudioJitterBufferMinDelayMs(20);

  RTCPeerConnection* pc = CreatePCWithConfiguration(scope, config);
  ASSERT_TRUE(pc);
  EXPECT_EQ("", GetExceptionMessage(scope));

  RTCConfiguration* result = pc->getConfiguration(scope.GetScriptState());
  EXPECT_EQ(V8RTCIceTransportPolicy::Enum::kRelay,
            result->iceTransportPolicy().AsEnum());
  EXPECT_EQ(V8RTCBundlePolicy::Enum::kMaxBundle,
            result->bundlePolicy().AsEnum());
  EXPECT_EQ(V8RTCRtcpMuxPolicy::Enum::kRequire,
            result->rtcpMuxPolicy().AsEnum());
  EXPECT_EQ(V8RTCRtpHeaderEncryptionPolicy::Enum::kRequire,
            result->rtpHeaderEncryptionPolicy().AsEnum());
  EXPECT_EQ(3, result->iceCandidatePoolSize());
  EXPECT_TRUE(result->alwaysNegotiateDataChannels());
  EXPECT_EQ(10, result->rtcAudioJitterBufferMaxPackets());
  EXPECT_TRUE(result->rtcAudioJitterBufferFastAccelerate());
  EXPECT_EQ(20, result->rtcAudioJitterBufferMinDelayMs());
  ASSERT_EQ(2u, result->iceServers().size());
  const RTCIceServer* turn_result = result->iceServers()[0];
  ASSERT_EQ(2u, turn_result->urls()->GetAsStringSequence().size());
  EXPECT_EQ("turn:turn.example.org?transport=udp",
            turn_result->urls()->GetAsStringSequence()[0]);
  EXPECT_EQ("user", turn_result->username());
  EXPECT_EQ("pass", turn_result->credential());
  EXPECT_EQ("stun:example.org",
            result->iceServers()[1]->urls()->GetAsStringSequence()[0]);
}

TEST_F(RTCPeerConnectionConfigurationTest, GetConfigurationPolicies) {
  ScopedRtcRtpHeaderEncryptionPolicyForTest cryptex(true);
  struct {
    V8RTCBundlePolicy::Enum bundle_policy;
    V8RTCRtcpMuxPolicy::Enum rtcp_mux_policy;
    V8RTCRtpHeaderEncryptionPolicy::Enum rtp_header_encryption_policy;
  } kCases[] = {
      {V8RTCBundlePolicy::Enum::kBalanced, V8RTCRtcpMuxPolicy::Enum::kNegotiate,
       V8RTCRtpHeaderEncryptionPolicy::Enum::kDisable},
      {V8RTCBundlePolicy::Enum::kMaxCompat, V8RTCRtcpMuxPolicy::Enum::kRequire,
       V8RTCRtpHeaderEncryptionPolicy::Enum::kNegotiate},
  };
  for (const auto& test_case : kCases) {
    V8TestingScope scope;
    RTCConfiguration* config = RTCConfiguration::Create();
    config->setIceTransports(V8RTCIceTransportPolicy::Enum::kAll);
    config->setBundlePolicy(test_case.bundle_policy);
    config->setRtcpMuxPolicy(test_case.rtcp_mux_policy);
    config->setRtpHeaderEncryptionPolicy(
        test_case.rtp_header_encryption_policy);
    RTCPeerConnection* pc = CreatePCWithConfiguration(scope, config);
    ASSERT_TRUE(pc);
    RTCConfiguration* result = pc->getConfiguration(scope.GetScriptState());
    EXPECT_EQ(V8RTCIceTransportPolicy::Enum::kAll,
              result->iceTransportPolicy().AsEnum());
    EXPECT_EQ(test_case.bundle_policy, result->bundlePolicy().AsEnum());
    EXPECT_EQ(test_case.rtcp_mux_policy, result->rtcpMuxPolicy().AsEnum());
    EXPECT_EQ(test_case.rtp_header_encryption_policy,
              result->rtpHeaderEncryptionPolicy().AsEnum());
  }
}

TEST_F(RTCPeerConnectionConfigurationTest, LegacyIceServerUrl) {
  V8TestingScope scope;
  RTCIceServer* ice_server = RTCIceServer::Create();
  ice_server->setUrl("stun:example.org");
  RTCPeerConnection* pc =
      CreatePCWithConfiguration(scope, CreateConfiguration(ice_server));
  ASSERT_TRUE(pc);
  RTCConfiguration* result = pc->getConfiguration(scope.GetScriptState());
  ASSERT_EQ(1u, result->iceServers().size());
  EXPECT_EQ("stun:example.org",
            result->iceServers()[0]->urls()->GetAsStringSequence()[0]);
}

TEST_F(RTCPeerConnectionConfigurationTest, MalformedIceServer) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePCWithInvalidConfiguration(
      scope, CreateConfiguration(RTCIceServer::Create()));
  EXPECT_FALSE(pc);
  EXPECT_EQ(ESErrorType::kTypeError,
            scope.GetExceptionState().CodeAs<ESErrorType>());
}

TEST_F(RTCPeerConnectionConfigurationTest, InvalidIceServerUrls) {
  struct {
    const char* url;
    DOMExceptionCode code;
  } kCases[] = {
      {"not a url", DOMExceptionCode::kSyntaxError},
      {"http://example.org", DOMExceptionCode::kSyntaxError},
      {"stun:example.org?transport=udp", DOMExceptionCode::kSyntaxError},
      {"turn:example.org?foo=bar", DOMExceptionCode::kSyntaxError},
      {"turn:example.org?transport", DOMExceptionCode::kSyntaxError},
      {"turn:example.org", DOMExceptionCode::kInvalidAccessError},
  };
  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.url);
    V8TestingScope scope;
    EXPECT_FALSE(CreatePCWithInvalidConfiguration(
        scope, CreateConfiguration(CreateIceServer({test_case.url}))));
    ASSERT_TRUE(scope.GetExceptionState().HadException());
    EXPECT_EQ(test_case.code,
              scope.GetExceptionState().CodeAs<DOMExceptionCode>());
  }
}

TEST_F(RTCPeerConnectionConfigurationTest, SetConfiguration) {
  V8TestingScope scope;
  RTCPeerConnection* pc =
      CreatePCWithConfiguration(scope, RTCConfiguration::Create());
  ASSERT_TRUE(pc);

  RTCConfiguration* config = RTCConfiguration::Create();
  config->setIceTransportPolicy(V8RTCIceTransportPolicy::Enum::kRelay);
  pc->setConfiguration(scope.GetScriptState(), config,
                       scope.GetExceptionState());
  EXPECT_EQ("", GetExceptionMessage(scope));
  EXPECT_EQ(V8RTCIceTransportPolicy::Enum::kRelay,
            pc->getConfiguration(scope.GetScriptState())
                ->iceTransportPolicy()
                .AsEnum());
}

TEST_F(RTCPeerConnectionConfigurationTest, SetConfigurationErrors) {
  struct {
    webrtc::RTCErrorType error;
    DOMExceptionCode code;
  } kCases[] = {
      {webrtc::RTCErrorType::INVALID_MODIFICATION,
       DOMExceptionCode::kInvalidModificationError},
      {webrtc::RTCErrorType::SYNTAX_ERROR, DOMExceptionCode::kSyntaxError},
      {webrtc::RTCErrorType::INVALID_PARAMETER,
       DOMExceptionCode::kInvalidAccessError},
      {webrtc::RTCErrorType::INTERNAL_ERROR, DOMExceptionCode::kOperationError},
  };
  for (const auto& test_case : kCases) {
    V8TestingScope scope;
    RTCPeerConnection* pc =
        CreatePCWithConfiguration(scope, RTCConfiguration::Create());
    ASSERT_TRUE(pc);
    handler()->set_set_configuration_error(test_case.error);
    pc->setConfiguration(scope.GetScriptState(), RTCConfiguration::Create(),
                         scope.GetExceptionState());
    ASSERT_TRUE(scope.GetExceptionState().HadException());
    EXPECT_EQ(test_case.code,
              scope.GetExceptionState().CodeAs<DOMExceptionCode>());
  }
}

TEST_F(RTCPeerConnectionConfigurationTest, SetConfigurationInvalidIceServer) {
  V8TestingScope scope;
  RTCPeerConnection* pc =
      CreatePCWithConfiguration(scope, RTCConfiguration::Create());
  ASSERT_TRUE(pc);
  pc->setConfiguration(scope.GetScriptState(),
                       CreateConfiguration(CreateIceServer({"http://foo"})),
                       scope.GetExceptionState());
  EXPECT_EQ(DOMExceptionCode::kSyntaxError,
            scope.GetExceptionState().CodeAs<DOMExceptionCode>());
}

TEST_F(RTCPeerConnectionTest, OperationsAfterCloseThrow) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);
  pc->close();
  EXPECT_TRUE(pc->IsClosed());
  EXPECT_EQ(V8RTCSignalingState::Enum::kClosed, pc->signalingState().AsEnum());
  EXPECT_EQ(V8RTCIceConnectionState::Enum::kClosed,
            pc->iceConnectionState().AsEnum());
  EXPECT_EQ(V8RTCPeerConnectionState::Enum::kClosed,
            pc->connectionState().AsEnum());
  EXPECT_FALSE(pc->canTrickleIceCandidates().has_value());
  pc->restartIce();
  pc->close();

  {
    DummyExceptionStateForTesting exception_state;
    pc->createOffer(scope.GetScriptState(), RTCOfferOptions::Create(),
                    exception_state);
    EXPECT_EQ(DOMExceptionCode::kInvalidStateError,
              exception_state.CodeAs<DOMExceptionCode>());
  }
  {
    DummyExceptionStateForTesting exception_state;
    pc->createAnswer(scope.GetScriptState(), RTCAnswerOptions::Create(),
                     exception_state);
    EXPECT_EQ(DOMExceptionCode::kInvalidStateError,
              exception_state.CodeAs<DOMExceptionCode>());
  }
  {
    DummyExceptionStateForTesting exception_state;
    RTCSessionDescriptionInit* description =
        RTCSessionDescriptionInit::Create();
    description->setType(V8RTCSdpType::Enum::kOffer);
    pc->setLocalDescription(scope.GetScriptState(), description,
                            exception_state);
    EXPECT_EQ(DOMExceptionCode::kInvalidStateError,
              exception_state.CodeAs<DOMExceptionCode>());
  }
  {
    DummyExceptionStateForTesting exception_state;
    pc->setConfiguration(scope.GetScriptState(), RTCConfiguration::Create(),
                         exception_state);
    EXPECT_EQ(DOMExceptionCode::kInvalidStateError,
              exception_state.CodeAs<DOMExceptionCode>());
  }
  {
    DummyExceptionStateForTesting exception_state;
    pc->addIceCandidate(scope.GetScriptState(), RTCIceCandidateInit::Create(),
                        exception_state);
    EXPECT_EQ(DOMExceptionCode::kInvalidStateError,
              exception_state.CodeAs<DOMExceptionCode>());
  }
  {
    DummyExceptionStateForTesting exception_state;
    pc->createDataChannel(scope.GetScriptState(), "label",
                          RTCDataChannelInit::Create(), exception_state);
    EXPECT_EQ(DOMExceptionCode::kInvalidStateError,
              exception_state.CodeAs<DOMExceptionCode>());
  }
}

TEST_F(RTCPeerConnectionTest, StateGetters) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);
  EXPECT_EQ(V8RTCSignalingState::Enum::kStable, pc->signalingState().AsEnum());
  EXPECT_EQ(V8RTCIceGatheringState::Enum::kNew,
            pc->iceGatheringState().AsEnum());
  EXPECT_EQ(V8RTCIceConnectionState::Enum::kNew,
            pc->iceConnectionState().AsEnum());
  EXPECT_EQ(V8RTCPeerConnectionState::Enum::kNew,
            pc->connectionState().AsEnum());
  EXPECT_FALSE(pc->canTrickleIceCandidates().has_value());

  pc->DidChangeIceGatheringState(
      webrtc::PeerConnectionInterface::kIceGatheringGathering);
  test::RunPendingTasks();
  EXPECT_EQ(V8RTCIceGatheringState::Enum::kGathering,
            pc->iceGatheringState().AsEnum());
  pc->DidChangeIceGatheringState(
      webrtc::PeerConnectionInterface::kIceGatheringComplete);
  test::RunPendingTasks();
  EXPECT_EQ(V8RTCIceGatheringState::Enum::kComplete,
            pc->iceGatheringState().AsEnum());

  struct {
    webrtc::PeerConnectionInterface::PeerConnectionState state;
    V8RTCPeerConnectionState::Enum expected;
  } kConnectionStates[] = {
      {webrtc::PeerConnectionInterface::PeerConnectionState::kConnecting,
       V8RTCPeerConnectionState::Enum::kConnecting},
      {webrtc::PeerConnectionInterface::PeerConnectionState::kConnected,
       V8RTCPeerConnectionState::Enum::kConnected},
      {webrtc::PeerConnectionInterface::PeerConnectionState::kDisconnected,
       V8RTCPeerConnectionState::Enum::kDisconnected},
      {webrtc::PeerConnectionInterface::PeerConnectionState::kFailed,
       V8RTCPeerConnectionState::Enum::kFailed},
  };
  for (const auto& test_case : kConnectionStates) {
    pc->DidChangePeerConnectionState(test_case.state);
    test::RunPendingTasks();
    EXPECT_EQ(test_case.expected, pc->connectionState().AsEnum());
  }

  struct {
    webrtc::PeerConnectionInterface::SignalingState state;
    V8RTCSignalingState::Enum expected;
  } kSignalingStates[] = {
      {webrtc::PeerConnectionInterface::kHaveLocalOffer,
       V8RTCSignalingState::Enum::kHaveLocalOffer},
      {webrtc::PeerConnectionInterface::kHaveLocalPrAnswer,
       V8RTCSignalingState::Enum::kHaveLocalPranswer},
      {webrtc::PeerConnectionInterface::kHaveRemoteOffer,
       V8RTCSignalingState::Enum::kHaveRemoteOffer},
      {webrtc::PeerConnectionInterface::kHaveRemotePrAnswer,
       V8RTCSignalingState::Enum::kHaveRemotePranswer},
  };
  for (const auto& test_case : kSignalingStates) {
    pc->DidModifyTransceivers(test_case.state, {}, {},
                              /*is_remote_description_or_rollback=*/false);
    EXPECT_EQ(test_case.expected, pc->signalingState().AsEnum());
  }
}

TEST_F(RTCPeerConnectionTest, AddIceCandidate) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);

  RTCIceCandidateInit* empty = RTCIceCandidateInit::Create();
  empty->setCandidate("");
  auto promise = pc->addIceCandidate(scope.GetScriptState(), empty,
                                     scope.GetExceptionState());
  EXPECT_EQ("", GetExceptionMessage(scope));
  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());

  RTCIceCandidateInit* candidate = RTCIceCandidateInit::Create();
  candidate->setCandidate("candidate:1 1 udp 1 127.0.0.1 1 typ host");
  candidate->setSdpMid(String());
  DummyExceptionStateForTesting missing_mid_state;
  pc->addIceCandidate(scope.GetScriptState(), candidate, missing_mid_state);
  EXPECT_EQ(ESErrorType::kTypeError, missing_mid_state.CodeAs<ESErrorType>());

  candidate->setSdpMid("0");
  pc->addIceCandidate(scope.GetScriptState(), candidate,
                      scope.GetExceptionState());
  EXPECT_EQ("", GetExceptionMessage(scope));
}

TEST_F(RTCPeerConnectionTest, CreateDataChannelValidation) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);

  auto expect_type_error = [&](RTCDataChannelInit* init, String label) {
    DummyExceptionStateForTesting exception_state;
    EXPECT_FALSE(pc->createDataChannel(scope.GetScriptState(), label, init,
                                       exception_state));
    EXPECT_EQ(ESErrorType::kTypeError, exception_state.CodeAs<ESErrorType>());
  };

  String long_string(std::string(65536, 'a'));
  expect_type_error(RTCDataChannelInit::Create(), long_string);

  RTCDataChannelInit* init = RTCDataChannelInit::Create();
  init->setProtocol(long_string);
  expect_type_error(init, "label");

  init = RTCDataChannelInit::Create();
  init->setNegotiated(true);
  expect_type_error(init, "label");

  init = RTCDataChannelInit::Create();
  init->setMaxPacketLifeTime(1);
  init->setMaxRetransmits(1);
  expect_type_error(init, "label");

  init = RTCDataChannelInit::Create();
  init->setNegotiated(true);
  init->setId(65535);
  expect_type_error(init, "label");

  // The mock handler fails to create the channel.
  init = RTCDataChannelInit::Create();
  init->setPriority(V8RTCPriorityType::Enum::kHigh);
  EXPECT_FALSE(pc->createDataChannel(scope.GetScriptState(), "label", init,
                                     scope.GetExceptionState()));
  EXPECT_EQ(DOMExceptionCode::kOperationError,
            scope.GetExceptionState().CodeAs<DOMExceptionCode>());
}

TEST_F(RTCPeerConnectionSetLocalDescriptionTest, ModifiedFingerprintRejected) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);

  handler()->set_created_sdp(
      "v=0\r\na=fingerprint:sha-256 AA\r\na=ice-ufrag:abcd\r\n");
  handler()->set_async_operation_action(AsyncOperationAction::kResolve);
  auto offer_promise =
      pc->createOffer(scope.GetScriptState(), RTCOfferOptions::Create(),
                      scope.GetExceptionState());
  ScriptPromiseTester offer_tester(scope.GetScriptState(), offer_promise);
  offer_tester.WaitUntilSettled();
  ASSERT_TRUE(offer_tester.IsFulfilled());

  RTCSessionDescriptionInit* description = RTCSessionDescriptionInit::Create();
  description->setType(V8RTCSdpType::Enum::kOffer);
  description->setSdp(
      "v=0\r\na=fingerprint:sha-256 BB\r\na=ice-ufrag:abcd\r\n");
  DummyExceptionStateForTesting modified_fingerprint_state;
  pc->setLocalDescription(scope.GetScriptState(), description,
                          modified_fingerprint_state);
  EXPECT_EQ(DOMExceptionCode::kInvalidModificationError,
            modified_fingerprint_state.CodeAs<DOMExceptionCode>());

  description->setSdp(
      "v=0\r\na=fingerprint:sha-256 AA\r\na=ice-ufrag:efgh\r\n"
      "a=ssrc-group:SIM 1 2\r\na=fmtp:111 stereo=1\r\nmultiopus\r\n");
  pc->setLocalDescription(scope.GetScriptState(), description,
                          scope.GetExceptionState());
  EXPECT_FALSE(scope.GetExceptionState().HadException());
}

class RTCPeerConnectionGenerateCertificateTest : public RTCPeerConnectionTest {
 public:
  ScriptPromise<RTCCertificate> GenerateCertificate(
      V8TestingScope& scope,
      const char* script,
      ExceptionState& exception_state) {
    v8::Local<v8::Value> value =
        v8::Script::Compile(scope.GetContext(),
                            V8String(scope.GetIsolate(), script))
            .ToLocalChecked()
            ->Run(scope.GetContext())
            .ToLocalChecked();
    auto* algorithm = V8UnionObjectOrString::Create(scope.GetIsolate(), value,
                                                    exception_state);
    return RTCPeerConnection::generateCertificate(scope.GetScriptState(),
                                                  algorithm, exception_state);
  }
};

TEST_F(RTCPeerConnectionGenerateCertificateTest, SupportedAlgorithms) {
  base::HistogramTester histogram_tester;
  const char* kAlgorithms[] = {
      "({name: 'ECDSA', namedCurve: 'P-256'})",
      "({name: 'ECDSA', namedCurve: 'P-256', expires: 1000})",
      "({name: 'RSASSA-PKCS1-v1_5', modulusLength: 1024, publicExponent: new "
      "Uint8Array([1, 0, 1]), hash: 'SHA-256'})",
      "({name: 'RSASSA-PKCS1-v1_5', modulusLength: 2048, publicExponent: new "
      "Uint8Array([1, 0, 1]), hash: 'SHA-256'})",
      "({name: 'RSASSA-PKCS1-v1_5', modulusLength: 1536, publicExponent: new "
      "Uint8Array([1, 0, 1]), hash: 'SHA-256'})",
  };
  for (const char* algorithm : kAlgorithms) {
    SCOPED_TRACE(algorithm);
    V8TestingScope scope;
    GenerateCertificate(scope, algorithm, scope.GetExceptionState());
    EXPECT_EQ("", GetExceptionMessage(scope));
  }
  const char kHistogram[] =
      "WebRTC.PeerConnection.GenerateCertificate.Algorithms";
  histogram_tester.ExpectBucketCount(kHistogram, 0, 2);
  histogram_tester.ExpectBucketCount(kHistogram, 1, 1);
  histogram_tester.ExpectBucketCount(kHistogram, 2, 1);
  histogram_tester.ExpectBucketCount(kHistogram, 5, 1);
}

TEST_F(RTCPeerConnectionGenerateCertificateTest, UnsupportedAlgorithms) {
  struct {
    const char* algorithm;
    ExceptionCode code;
  } kCases[] = {
      {"'ECDSA'", ToExceptionCode(ESErrorType::kTypeError)},
      {"({name: 'AES-CBC', length: 128})",
       ToExceptionCode(DOMExceptionCode::kNotSupportedError)},
      {"({name: 'ECDSA', namedCurve: 'P-384'})",
       ToExceptionCode(DOMExceptionCode::kNotSupportedError)},
      {"({name: 'RSASSA-PKCS1-v1_5', modulusLength: 1024, publicExponent: new "
       "Uint8Array([1, 0, 1]), hash: 'SHA-1'})",
       ToExceptionCode(DOMExceptionCode::kNotSupportedError)},
      {"({name: 'RSASSA-PKCS1-v1_5', modulusLength: 512, publicExponent: new "
       "Uint8Array([1, 0, 1]), hash: 'SHA-256'})",
       ToExceptionCode(DOMExceptionCode::kNotSupportedError)},
      {"({name: 'ECDSA', namedCurve: 'P-256', expires: 'soon'})",
       ToExceptionCode(ESErrorType::kTypeError)},
      {"({name: 'ECDSA', namedCurve: 'P-256', expires: -1})",
       ToExceptionCode(ESErrorType::kTypeError)},
  };
  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.algorithm);
    V8TestingScope scope;
    DummyExceptionStateForTesting exception_state;
    GenerateCertificate(scope, test_case.algorithm, exception_state);
    EXPECT_EQ(test_case.code, exception_state.Code());
  }
}

TEST_F(RTCPeerConnectionSetLocalDescriptionTest, SetRemoteDescription) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);
  handler()->set_async_operation_action(AsyncOperationAction::kResolve);

  RTCSessionDescriptionInit* offer = RTCSessionDescriptionInit::Create();
  offer->setType(V8RTCSdpType::Enum::kOffer);
  offer->setSdp("v=0\r\na=rtpmap:100 google-data/90000\r\na=candidate:1\r\n");
  auto promise = pc->setRemoteDescription(scope.GetScriptState(), offer,
                                          scope.GetExceptionState());
  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());

  pc->close();
  DummyExceptionStateForTesting exception_state;
  pc->setRemoteDescription(scope.GetScriptState(), offer, exception_state);
  EXPECT_EQ(DOMExceptionCode::kInvalidStateError,
            exception_state.CodeAs<DOMExceptionCode>());
}

TEST_F(RTCPeerConnectionSetLocalDescriptionTest,
       RequireSessionDescriptionType) {
  ScopedRTCRequireSessionDescriptionTypeForTest require_type(true);
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);
  pc->setRemoteDescription(scope.GetScriptState(),
                           RTCSessionDescriptionInit::Create(),
                           scope.GetExceptionState());
  EXPECT_EQ(ESErrorType::kTypeError,
            scope.GetExceptionState().CodeAs<ESErrorType>());
}

TEST_F(RTCPeerConnectionSetLocalDescriptionTest, ModifiedAnswer) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);
  pc->DidModifyTransceivers(webrtc::PeerConnectionInterface::kHaveRemoteOffer,
                            {}, {},
                            /*is_remote_description_or_rollback=*/true);

  handler()->set_created_sdp("v=0\r\na=fingerprint:sha-256 AA\r\n");
  handler()->set_async_operation_action(AsyncOperationAction::kResolve);
  auto answer_promise =
      pc->createAnswer(scope.GetScriptState(), RTCAnswerOptions::Create(),
                       scope.GetExceptionState());
  ScriptPromiseTester answer_tester(scope.GetScriptState(), answer_promise);
  answer_tester.WaitUntilSettled();
  ASSERT_TRUE(answer_tester.IsFulfilled());

  RTCSessionDescriptionInit* answer = RTCSessionDescriptionInit::Create();
  answer->setType(V8RTCSdpType::Enum::kAnswer);
  answer->setSdp("v=0\r\na=fingerprint:sha-256 BB\r\n");
  {
    DummyExceptionStateForTesting exception_state;
    pc->setLocalDescription(scope.GetScriptState(), answer, exception_state);
    EXPECT_EQ(DOMExceptionCode::kInvalidModificationError,
              exception_state.CodeAs<DOMExceptionCode>());
  }

  answer->setSdp(
      "v=0\r\na=fingerprint:sha-256 AA\r\na=ssrc-group:SIM 1 2\r\n"
      "a=ice-ufrag:x\r\na=fmtp:111 stereo=1\r\nmultiopus\r\n");
  pc->setLocalDescription(scope.GetScriptState(), answer,
                          scope.GetExceptionState());
  EXPECT_FALSE(scope.GetExceptionState().HadException());
}

TEST_F(RTCPeerConnectionTest, SessionDescriptions) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);
  EXPECT_FALSE(pc->localDescription());
  EXPECT_FALSE(pc->remoteDescription());

  auto* offer =
      MakeGarbageCollected<RTCSessionDescriptionPlatform>("offer", "v=0\r\n");
  auto* answer =
      MakeGarbageCollected<RTCSessionDescriptionPlatform>("answer", "v=0\r\n");
  pc->DidChangeSessionDescriptions(offer, nullptr, nullptr, answer);
  ASSERT_TRUE(pc->localDescription());
  EXPECT_EQ(pc->pendingLocalDescription(), pc->localDescription());
  EXPECT_FALSE(pc->currentLocalDescription());
  ASSERT_TRUE(pc->remoteDescription());
  EXPECT_EQ(pc->currentRemoteDescription(), pc->remoteDescription());
  EXPECT_FALSE(pc->pendingRemoteDescription());
  EXPECT_FALSE(pc->canTrickleIceCandidates().has_value());

  pc->DidChangeSessionDescriptions(nullptr, answer, offer, nullptr);
  EXPECT_EQ(pc->currentLocalDescription(), pc->localDescription());
  EXPECT_EQ(pc->pendingRemoteDescription(), pc->remoteDescription());
}

TEST_F(RTCPeerConnectionTest, GetStats) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);

  pc->getStats(scope.GetScriptState(), nullptr, scope.GetExceptionState());
  EXPECT_EQ("", GetExceptionMessage(scope));

  MediaStreamTrack* track =
      CreateTrack(scope, MediaStreamSource::kTypeAudio, "audioTrack");
  {
    DummyExceptionStateForTesting exception_state;
    pc->getStats(scope.GetScriptState(), track, exception_state);
    EXPECT_EQ(DOMExceptionCode::kInvalidAccessError,
              exception_state.CodeAs<DOMExceptionCode>());
  }

  HeapVector<Member<MediaStreamTrack>> tracks;
  tracks.push_back(track);
  AddStream(scope, pc,
            MediaStream::Create(scope.GetExecutionContext(), tracks));
  pc->getStats(scope.GetScriptState(), track, scope.GetExceptionState());
  EXPECT_EQ("", GetExceptionMessage(scope));
}

class StreamIdsRTCRtpReceiverPlatform : public RTCRtpReceiverPlatform {
 public:
  StreamIdsRTCRtpReceiverPlatform(std::unique_ptr<RTCRtpReceiverPlatform> inner,
                                  Vector<String> stream_ids)
      : inner_(std::move(inner)), stream_ids_(std::move(stream_ids)) {}

  std::unique_ptr<RTCRtpReceiverPlatform> ShallowCopy() const override {
    return nullptr;
  }
  uintptr_t Id() const override { return inner_->Id(); }
  webrtc::scoped_refptr<webrtc::DtlsTransportInterface> DtlsTransport()
      override {
    return inner_->DtlsTransport();
  }
  webrtc::DtlsTransportInformation DtlsTransportInformation() override {
    return inner_->DtlsTransportInformation();
  }
  MediaStreamComponent* Track() const override { return inner_->Track(); }
  Vector<String> StreamIds() const override { return stream_ids_; }
  Vector<std::unique_ptr<RTCRtpSource>> GetSources() override {
    return inner_->GetSources();
  }
  void GetStats(RTCStatsReportCallback callback) override {
    inner_->GetStats(std::move(callback));
  }
  std::unique_ptr<webrtc::RtpParameters> GetParameters() const override {
    return inner_->GetParameters();
  }
  void SetJitterBufferMinimumDelay(
      std::optional<double> delay_seconds) override {}
  RTCEncodedAudioStreamTransformer* GetEncodedAudioStreamTransformer()
      const override {
    return inner_->GetEncodedAudioStreamTransformer();
  }
  RTCEncodedVideoStreamTransformer* GetEncodedVideoStreamTransformer()
      const override {
    return inner_->GetEncodedVideoStreamTransformer();
  }

 private:
  std::unique_ptr<RTCRtpReceiverPlatform> inner_;
  Vector<String> stream_ids_;
};

struct NegotiatedState : public RefCounted<NegotiatedState> {
  std::unique_ptr<RTCRtpTransceiverPlatform> transceiver;
  webrtc::RtpTransceiverDirection direction;
  Vector<String> stream_ids;
};

// Reports a negotiated direction and remote stream ids for a transceiver of
// the mock handler.
class NegotiatedRTCRtpTransceiverPlatform : public RTCRtpTransceiverPlatform {
 public:
  explicit NegotiatedRTCRtpTransceiverPlatform(
      scoped_refptr<NegotiatedState> state)
      : state_(std::move(state)) {}

  uintptr_t Id() const override { return state_->transceiver->Id(); }
  String Mid() const override { return "0"; }
  std::unique_ptr<RTCRtpSenderPlatform> Sender() const override {
    return state_->transceiver->Sender();
  }
  std::unique_ptr<RTCRtpReceiverPlatform> Receiver() const override {
    return std::make_unique<StreamIdsRTCRtpReceiverPlatform>(
        state_->transceiver->Receiver(), state_->stream_ids);
  }
  webrtc::RtpTransceiverDirection Direction() const override {
    return state_->direction;
  }
  webrtc::RTCError SetDirection(
      webrtc::RtpTransceiverDirection direction) override {
    return state_->transceiver->SetDirection(direction);
  }
  std::optional<webrtc::RtpTransceiverDirection> CurrentDirection()
      const override {
    return state_->direction;
  }
  std::optional<webrtc::RtpTransceiverDirection> FiredDirection()
      const override {
    return state_->direction;
  }
  webrtc::RTCError Stop() override { return state_->transceiver->Stop(); }
  webrtc::RTCError SetCodecPreferences(
      Vector<webrtc::RtpCodecCapability> codecs) override {
    return state_->transceiver->SetCodecPreferences(std::move(codecs));
  }
  webrtc::RTCError SetHeaderExtensionsToNegotiate(
      Vector<webrtc::RtpHeaderExtensionCapability> header_extensions) override {
    return state_->transceiver->SetHeaderExtensionsToNegotiate(
        std::move(header_extensions));
  }
  Vector<webrtc::RtpHeaderExtensionCapability> GetNegotiatedHeaderExtensions()
      const override {
    return state_->transceiver->GetNegotiatedHeaderExtensions();
  }
  Vector<webrtc::RtpHeaderExtensionCapability> GetHeaderExtensionsToNegotiate()
      const override {
    return state_->transceiver->GetHeaderExtensionsToNegotiate();
  }

 private:
  scoped_refptr<NegotiatedState> state_;
};

TEST_F(RTCPeerConnectionSetLocalDescriptionTest, RemoteTrackLifecycle) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);

  auto negotiated_state = base::MakeRefCounted<NegotiatedState>();
  negotiated_state->transceiver =
      handler()
          ->AddTransceiverWithKind(
              webrtc::MediaStreamTrackInterface::kAudioKind,
              webrtc::RtpTransceiverInit())
          .MoveValue();
  auto negotiate = [&](webrtc::PeerConnectionInterface::SignalingState state,
                       webrtc::RtpTransceiverDirection direction,
                       Vector<String> stream_ids) {
    negotiated_state->direction = direction;
    negotiated_state->stream_ids = std::move(stream_ids);
    Vector<std::unique_ptr<RTCRtpTransceiverPlatform>> transceivers;
    transceivers.push_back(
        std::make_unique<NegotiatedRTCRtpTransceiverPlatform>(
            negotiated_state));
    pc->DidModifyTransceivers(state, std::move(transceivers), {},
                              /*is_remote_description_or_rollback=*/true);
  };

  negotiate(webrtc::PeerConnectionInterface::kHaveRemoteOffer,
            webrtc::RtpTransceiverDirection::kSendRecv, {"stream"});
  ASSERT_EQ(1u, pc->getTransceivers().size());
  RTCRtpReceiver* receiver = pc->getReceivers()[0];
  ASSERT_EQ(1u, receiver->streams().size());
  MediaStream* stream = receiver->streams()[0];
  EXPECT_EQ("stream", stream->id());
  EXPECT_TRUE(stream->getTracks().Contains(receiver->track()));

  negotiate(webrtc::PeerConnectionInterface::kHaveRemoteOffer,
            webrtc::RtpTransceiverDirection::kSendRecv, {"other"});
  ASSERT_EQ(1u, receiver->streams().size());
  EXPECT_EQ("other", receiver->streams()[0]->id());
  EXPECT_FALSE(stream->getTracks().Contains(receiver->track()));

  negotiate(webrtc::PeerConnectionInterface::kStable,
            webrtc::RtpTransceiverDirection::kSendOnly, {});
  EXPECT_TRUE(receiver->streams().empty());
  EXPECT_TRUE(receiver->track()->muted());

  pc->DidModifyTransceivers(webrtc::PeerConnectionInterface::kStable, {},
                            {negotiated_state->transceiver->Id()},
                            /*is_remote_description_or_rollback=*/true);
  EXPECT_TRUE(pc->getTransceivers().empty());
}

TEST_F(RTCPeerConnectionTest, ImplicitRollback) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);
  pc->DidModifyTransceivers(webrtc::PeerConnectionInterface::kHaveLocalOffer,
                            {}, {},
                            /*is_remote_description_or_rollback=*/false);
  auto* offer =
      MakeGarbageCollected<RTCSessionDescriptionPlatform>("offer", "v=0\r\n");
  pc->DidChangeSessionDescriptions(nullptr, nullptr, offer, nullptr);
  pc->DidModifyTransceivers(webrtc::PeerConnectionInterface::kHaveRemoteOffer,
                            {}, {},
                            /*is_remote_description_or_rollback=*/true);
  EXPECT_EQ(V8RTCSignalingState::Enum::kHaveRemoteOffer,
            pc->signalingState().AsEnum());
  EXPECT_TRUE(pc->pendingRemoteDescription());
}

TEST_F(RTCPeerConnectionTest, AddTransceiver) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);

  EXPECT_TRUE(pc->addTransceiver(
      MakeGarbageCollected<V8UnionMediaStreamTrackOrString>("audio"),
      RTCRtpTransceiverInit::Create(), scope.GetExceptionState()));
  EXPECT_EQ("", GetExceptionMessage(scope));

  MediaStreamTrack* track =
      CreateTrack(scope, MediaStreamSource::kTypeVideo, "videoTrack");
  EXPECT_TRUE(pc->addTransceiver(
      MakeGarbageCollected<V8UnionMediaStreamTrackOrString>(track),
      RTCRtpTransceiverInit::Create(), scope.GetExceptionState()));
  EXPECT_EQ("", GetExceptionMessage(scope));
  EXPECT_EQ(2u, pc->getTransceivers().size());
  EXPECT_EQ(2u, pc->getSenders().size());
  EXPECT_EQ(2u, pc->getReceivers().size());

  {
    DummyExceptionStateForTesting exception_state;
    EXPECT_FALSE(pc->addTransceiver(
        MakeGarbageCollected<V8UnionMediaStreamTrackOrString>("data"),
        RTCRtpTransceiverInit::Create(), exception_state));
    EXPECT_EQ(ESErrorType::kTypeError, exception_state.CodeAs<ESErrorType>());
  }

  for (const char* rid : {"abcdefghijklmnopq", "a$b"}) {
    SCOPED_TRACE(rid);
    RTCRtpEncodingParameters* encoding = RTCRtpEncodingParameters::Create();
    encoding->setRid(rid);
    RTCRtpTransceiverInit* init = RTCRtpTransceiverInit::Create();
    init->setSendEncodings(
        HeapVector<Member<RTCRtpEncodingParameters>>({encoding}));
    {
      DummyExceptionStateForTesting exception_state;
      EXPECT_FALSE(pc->addTransceiver(
          MakeGarbageCollected<V8UnionMediaStreamTrackOrString>("video"), init,
          exception_state));
      EXPECT_EQ(ESErrorType::kTypeError, exception_state.CodeAs<ESErrorType>());
    }
    {
      DummyExceptionStateForTesting exception_state;
      EXPECT_FALSE(pc->addTransceiver(
          MakeGarbageCollected<V8UnionMediaStreamTrackOrString>(track), init,
          exception_state));
      EXPECT_EQ(ESErrorType::kTypeError, exception_state.CodeAs<ESErrorType>());
    }
  }

  pc->close();
  DummyExceptionStateForTesting exception_state;
  EXPECT_FALSE(pc->addTransceiver(
      MakeGarbageCollected<V8UnionMediaStreamTrackOrString>("audio"),
      RTCRtpTransceiverInit::Create(), exception_state));
  EXPECT_EQ(DOMExceptionCode::kInvalidStateError,
            exception_state.CodeAs<DOMExceptionCode>());
}

TEST_F(RTCPeerConnectionTest, AddAndRemoveTrack) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);
  MediaStreamTrack* track =
      CreateTrack(scope, MediaStreamSource::kTypeAudio, "audioTrack");
  // The mock sender always reports one stream id.
  MediaStreamVector streams = {MediaStream::Create(
      scope.GetExecutionContext(), HeapVector<Member<MediaStreamTrack>>())};

  RTCRtpSender* sender =
      pc->addTrack(track, streams, scope.GetExceptionState());
  ASSERT_TRUE(sender);
  EXPECT_EQ("", GetExceptionMessage(scope));
  {
    DummyExceptionStateForTesting exception_state;
    EXPECT_FALSE(pc->addTrack(track, streams, exception_state));
    EXPECT_EQ(DOMExceptionCode::kInvalidAccessError,
              exception_state.CodeAs<DOMExceptionCode>());
  }

  pc->removeTrack(sender, scope.GetExceptionState());
  EXPECT_EQ("", GetExceptionMessage(scope));

  RTCPeerConnection* other_pc = CreatePC(scope);
  ASSERT_TRUE(other_pc);
  {
    DummyExceptionStateForTesting exception_state;
    other_pc->removeTrack(sender, exception_state);
    EXPECT_EQ(DOMExceptionCode::kInvalidAccessError,
              exception_state.CodeAs<DOMExceptionCode>());
  }

  pc->close();
  {
    DummyExceptionStateForTesting exception_state;
    pc->addTrack(track, streams, exception_state);
    EXPECT_EQ(DOMExceptionCode::kInvalidStateError,
              exception_state.CodeAs<DOMExceptionCode>());
  }
  {
    DummyExceptionStateForTesting exception_state;
    pc->removeTrack(sender, exception_state);
    EXPECT_EQ(DOMExceptionCode::kInvalidStateError,
              exception_state.CodeAs<DOMExceptionCode>());
  }
  other_pc->close();
}

TEST_F(RTCPeerConnectionTest, GetStatsForReceiverTrack) {
  V8TestingScope scope;
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);
  RTCRtpTransceiver* transceiver = pc->addTransceiver(
      MakeGarbageCollected<V8UnionMediaStreamTrackOrString>("audio"),
      RTCRtpTransceiverInit::Create(), scope.GetExceptionState());
  ASSERT_TRUE(transceiver);
  pc->getStats(scope.GetScriptState(), transceiver->receiver()->track(),
               scope.GetExceptionState());
  EXPECT_EQ("", GetExceptionMessage(scope));
}

TEST_F(RTCPeerConnectionTest, AdministrativelyProhibited) {
  mojom::blink::PolicyContainerPoliciesPtr policies =
      mojom::blink::PolicyContainerPolicies::New();
  policies->connection_allowlists.enforced = network::ConnectionAllowlist();
  mojo::PendingAssociatedRemote<mojom::blink::PolicyContainerHost> stub_remote;
  V8TestingScope scope;
  scope.GetExecutionContext()->SetPolicyContainer(
      std::make_unique<PolicyContainer>(std::move(stub_remote),
                                        std::move(policies)));
  RTCPeerConnection* pc = CreatePC(scope);
  ASSERT_TRUE(pc);

  RTCIceCandidateInit* candidate = RTCIceCandidateInit::Create();
  candidate->setCandidate("candidate:1 1 udp 1 127.0.0.1 1 typ host");
  candidate->setSdpMid("0");
  pc->addIceCandidate(scope.GetScriptState(), candidate,
                      scope.GetExceptionState());
  EXPECT_EQ("", GetExceptionMessage(scope));
  pc->restartIce();

  pc->DidChangePeerConnectionState(
      webrtc::PeerConnectionInterface::PeerConnectionState::kConnected);
  test::RunPendingTasks();
  EXPECT_EQ(V8RTCPeerConnectionState::Enum::kFailed,
            pc->connectionState().AsEnum());
}

namespace {

class RtpHeaderEncryptionPolicyChromeClient : public EmptyChromeClient {
 public:
  explicit RtpHeaderEncryptionPolicyChromeClient(std::optional<bool> enabled)
      : enabled_(enabled) {}

  std::optional<bool> GetWebRTCRtpHeaderEncryptionEnabled() const override {
    return enabled_;
  }

 private:
  const std::optional<bool> enabled_;
};

class RTCPeerConnectionRtpHeaderEncryptionTest
    : public RTCPeerConnectionConfigurationTest {
 public:
  webrtc::CryptoOptions::Srtp::CryptexPolicy CreateWithPolicy(
      std::optional<bool> enterprise_policy,
      std::optional<V8RTCRtpHeaderEncryptionPolicy::Enum> page_policy) {
    V8TestingScope scope(std::make_unique<DummyPageHolder>(
        gfx::Size(),
        MakeGarbageCollected<RtpHeaderEncryptionPolicyChromeClient>(
            enterprise_policy)));
    RTCConfiguration* config = RTCConfiguration::Create();
    if (page_policy) {
      config->setRtpHeaderEncryptionPolicy(*page_policy);
    }
    RTCPeerConnection* pc = CreatePCWithConfiguration(scope, config);
    CHECK(pc);
    webrtc::CryptoOptions::Srtp::CryptexPolicy cryptex_policy =
        handler()->GetConfiguration().crypto_options.srtp.cryptex_policy;
    pc->close();
    return cryptex_policy;
  }
};

}  // namespace

TEST_F(RTCPeerConnectionRtpHeaderEncryptionTest, FeatureEnabled) {
  ScopedRtcRtpHeaderEncryptionPolicyForTest feature(true);
  using CryptexPolicy = webrtc::CryptoOptions::Srtp::CryptexPolicy;
  using PagePolicy = V8RTCRtpHeaderEncryptionPolicy::Enum;
  EXPECT_EQ(CryptexPolicy::kNegotiate,
            CreateWithPolicy(std::nullopt, std::nullopt));
  EXPECT_EQ(CryptexPolicy::kNegotiate, CreateWithPolicy(true, std::nullopt));
  EXPECT_EQ(CryptexPolicy::kDisabled, CreateWithPolicy(false, std::nullopt));
  EXPECT_EQ(CryptexPolicy::kDisabled,
            CreateWithPolicy(false, PagePolicy::kNegotiate));
  EXPECT_EQ(CryptexPolicy::kRequire,
            CreateWithPolicy(false, PagePolicy::kRequire));
  EXPECT_EQ(CryptexPolicy::kDisabled,
            CreateWithPolicy(true, PagePolicy::kDisable));
}

TEST_F(RTCPeerConnectionRtpHeaderEncryptionTest, FeatureDisabled) {
  ScopedRtcRtpHeaderEncryptionPolicyForTest feature(false);
  using CryptexPolicy = webrtc::CryptoOptions::Srtp::CryptexPolicy;
  EXPECT_EQ(CryptexPolicy::kDisabled,
            CreateWithPolicy(std::nullopt, std::nullopt));
  EXPECT_EQ(CryptexPolicy::kNegotiate, CreateWithPolicy(true, std::nullopt));
  EXPECT_EQ(CryptexPolicy::kDisabled, CreateWithPolicy(false, std::nullopt));
}

}  // namespace blink
