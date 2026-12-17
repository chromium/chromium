// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/peerconnection/rtc_transport/rtc_transport.h"

#include <cstddef>
#include <cstdlib>
#include <memory>
#include <optional>
#include <utility>

#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/time/time.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/bindings/core/v8/idl_types.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_string_stringsequence.h"
#include "third_party/blink/renderer/bindings/core/v8/worker_or_worklet_script_controller.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_dtls_parameters.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_ice_candidate_type.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_ice_server.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_send_packet_parameters.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_transport_config.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_transport_ice_candidate_init.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_transport_ssl_role.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_transport_wire_protocol.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/frame.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/core/testing/wait_for_event.h"
#include "third_party/blink/renderer/core/timing/dom_window_performance.h"
#include "third_party/blink/renderer/core/timing/window_performance.h"
#include "third_party/blink/renderer/core/typed_arrays/dom_array_buffer.h"
#include "third_party/blink/renderer/core/workers/worker_or_worklet_global_scope.h"
#include "third_party/blink/renderer/modules/peerconnection/rtc_transport/rtc_received_packet.h"
#include "third_party/blink/renderer/modules/peerconnection/rtc_transport/rtc_transport_ice_candidate.h"
#include "third_party/blink/renderer/modules/peerconnection/rtc_transport/rtc_transport_ice_event.h"
#include "third_party/blink/renderer/modules/peerconnection/rtc_transport/rtc_transport_test_helpers.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "third_party/webrtc/api/candidate.h"
#include "third_party/webrtc/api/datagram_connection.h"
#include "third_party/webrtc/api/make_ref_counted.h"
#include "third_party/webrtc/api/scoped_refptr.h"
#include "third_party/webrtc/api/test/mock_datagram_connection.h"
#include "third_party/webrtc/api/units/time_delta.h"
#include "third_party/webrtc/api/units/timestamp.h"
#include "third_party/webrtc/rtc_base/socket_address.h"
#include "ui/gfx/geometry/size.h"

namespace blink {
using testing::_;
using AllowSharedBufferSource = RtcReceivedPacket::AllowSharedBufferSource;

webrtc::Timestamp GetWebRTCTimeOrigin(LocalDOMWindow* window) {
  return webrtc::Timestamp::Micros(
      (WindowPerformance::GetTimeOrigin(window) - base::TimeTicks())
          .InMicroseconds());
}

RtcTransportConfig* CreateRtcTransportConfig() {
  auto* stun_server = RTCIceServer::Create();
  stun_server->setUrls(MakeGarbageCollected<V8UnionStringOrStringSequence>(
      "stun:stun1.example.net:19302"));
  auto* turn_server = RTCIceServer::Create();
  turn_server->setUrls(MakeGarbageCollected<V8UnionStringOrStringSequence>(
      "turn:turn.example.net:12345"));
  turn_server->setUsername("user");
  turn_server->setCredential("password");
  HeapVector<Member<RTCIceServer>> ice_servers;
  ice_servers.push_back(stun_server);
  ice_servers.push_back(turn_server);

  auto* config = RtcTransportConfig::Create();
  config->setIceServers(ice_servers);
  config->setIceControlling(true);
  return config;
}

RtcDtlsParameters* CreateRtcDtlsParameters() {
  auto* params = RtcDtlsParameters::Create();
  params->setFingerprintDigestAlgorithm("sha-256");
  params->setSslRole(
      V8RtcTransportSslRole(V8RtcTransportSslRole::Enum::kServer));
  Vector<uint8_t> fingerprint_data;
  fingerprint_data.Append("fingerprint", 11);
  params->setFingerprint(DOMArrayBuffer::Create(fingerprint_data));
  return params;
}

AllowSharedBufferSource* MakeArrayBufferSource(const Vector<uint8_t>& data) {
  return MakeGarbageCollected<AllowSharedBufferSource>(
      DOMArrayBuffer::Create(data));
}

class MockAsyncDatagramConnection : public AsyncDatagramConnection {
 public:
  ~MockAsyncDatagramConnection() override {
    if (destroyed_) {
      *destroyed_ = true;
    }
  }

  // `*destroyed` is set to true when this object is destroyed.
  void set_destroyed_flag(bool* destroyed) { destroyed_ = destroyed; }

  MOCK_METHOD(void,
              AddRemoteCandidate,
              (const webrtc::Candidate& candidate),
              (override));
  MOCK_METHOD(void,
              Writable,
              (ScriptPromiseResolver<IDLBoolean> * resolver),
              (override));
  MOCK_METHOD(void,
              SetRemoteDtlsParameters,
              (String digestAlgorithm,
               Vector<uint8_t> fingerprint,
               webrtc::DatagramConnection::SSLRole ssl_role),
              (override));
  MOCK_METHOD(void,
              SendPackets,
              (std::unique_ptr<Vector<Vector<uint8_t>>> packet_payloads),
              (override));

 private:
  raw_ptr<bool> destroyed_ = nullptr;
};

class RtcTransportTest : public PageTestBase {
 public:
  void SetUp() override { PageTestBase::SetUp(gfx::Size()); }

  void TearDown() override {
    mock_connection_ = nullptr;
    PageTestBase::TearDown();
  }

  void CreateInitializedTransport() {
    CreateInitializedTransport(CreateRtcTransportConfig());
  }

  void CreateInitializedTransport(RtcTransportConfig* config) {
    auto* context = GetDocument().GetExecutionContext();
    auto mock_connection =
        std::make_unique<testing::NiceMock<MockAsyncDatagramConnection>>();
    mock_connection_ = mock_connection.get();
    DummyExceptionStateForTesting exception_state;

    transport_ = RtcTransport::CreateForTests(context, config, exception_state,
                                              std::move(mock_connection));
    EXPECT_FALSE(exception_state.HadException());
  }

  void DestroyContext() {
    mock_connection_ = nullptr;
    GetDocument().GetExecutionContext()->NotifyContextDestroyed();
  }

 protected:
  raw_ptr<MockAsyncDatagramConnection> mock_connection_;
  Persistent<RtcTransport> transport_;
};

TEST_F(RtcTransportTest, ConnectionDestroyedWhenTransportIsCollected) {
  CreateInitializedTransport();
  bool connection_destroyed = false;
  mock_connection_->set_destroyed_flag(&connection_destroyed);

  mock_connection_ = nullptr;
  transport_ = nullptr;
  ThreadState::Current()->CollectAllGarbageForTesting();
  EXPECT_TRUE(connection_destroyed);
}

TEST_F(RtcTransportTest, AddRemoteCandidate) {
  CreateInitializedTransport();
  auto* init = RtcTransportICECandidateInit::Create();
  init->setType(V8RTCIceCandidateType(V8RTCIceCandidateType::Enum::kHost));
  init->setAddress("1.2.3.4");
  init->setPort(1234);
  init->setUsernameFragment("username");
  init->setPassword("password");

  EXPECT_CALL(*mock_connection_, AddRemoteCandidate(testing::_))
      .WillOnce([](const webrtc::Candidate& candidate) {
        EXPECT_EQ(candidate.protocol(), "udp");
        EXPECT_EQ(candidate.address().ToString(), "1.2.3.4:1234");
        EXPECT_EQ(candidate.username(), "username");
        EXPECT_EQ(candidate.password(), "password");
        EXPECT_EQ(candidate.type(), webrtc::IceCandidateType::kHost);
      });

  transport_->addRemoteCandidate(init, ASSERT_NO_EXCEPTION);
}

TEST_F(RtcTransportTest, SendPackets) {
  CreateInitializedTransport();
  auto* params1 = RtcSendPacketParameters::Create();
  Vector<uint8_t> data1;
  data1.Append("packet1", 7);
  params1->setData(MakeArrayBufferSource(data1));
  auto* params2 = RtcSendPacketParameters::Create();
  Vector<uint8_t> data2;
  data2.Append("packet2", 7);
  params2->setData(MakeArrayBufferSource(data2));

  HeapVector<Member<RtcSendPacketParameters>> packets;
  packets.push_back(params1);
  packets.push_back(params2);

  EXPECT_CALL(*mock_connection_, SendPackets(testing::_))
      .WillOnce([](std::unique_ptr<Vector<Vector<uint8_t>>> packet_payloads) {
        EXPECT_EQ(packet_payloads->size(), 2u);
        EXPECT_EQ(packet_payloads->at(0), String("packet1").RawByteSpan());
        EXPECT_EQ(packet_payloads->at(1), String("packet2").RawByteSpan());
      });

  transport_->sendPackets(packets);
}

TEST_F(RtcTransportTest, GetReceivedPackets) {
  CreateInitializedTransport();
  Vector<uint8_t> data;
  data.Append("packet", 6);
  int kReceiveTimeMillis = 12345;

  transport_->OnPacketReceivedOnMainThread(
      data, GetWebRTCTimeOrigin(GetDocument().domWindow()) +
                webrtc::TimeDelta::Millis(kReceiveTimeMillis));

  HeapVector<Member<RtcReceivedPacket>> packets =
      transport_->getReceivedPackets();
  EXPECT_EQ(packets.size(), 1u);

  auto* buffer =
      DOMArrayBuffer::Create(/*num_elements=*/6, /*element_byte_size=*/1);
  AllowSharedBufferSource* destination =
      MakeGarbageCollected<AllowSharedBufferSource>(buffer);

  DummyExceptionStateForTesting exception_state;
  packets[0]->copyPayloadTo(destination, exception_state);
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_EQ(buffer->ByteSpan(), String("packet").RawByteSpan());
  // The precision for DOMHighResTimestamp is 0.1ms. Test equality by making
  // sure the difference between expected and received  is less than 0.2ms.
  EXPECT_LT(std::abs(packets[0]->receiveTime() - kReceiveTimeMillis), 0.2);
}

TEST_F(RtcTransportTest, Writable) {
  CreateInitializedTransport();
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();

  EXPECT_CALL(*mock_connection_, Writable(testing::_))
      .WillOnce([](ScriptPromiseResolver<IDLBoolean>* resolver) {
        resolver->Resolve(true);
      });

  ScriptPromiseTester tester(script_state, transport_->writable(script_state));
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());
  EXPECT_TRUE(tester.Value().V8Value()->IsTrue());
}

TEST_F(RtcTransportTest, OnWritableChange) {
  CreateInitializedTransport();

  // Register a listener for the writablechange event.
  auto* wait = MakeGarbageCollected<WaitForEvent>();
  base::RunLoop run_loop;
  wait->AddEventListener(transport_, event_type_names::kWritablechange);
  wait->AddCompletionClosure(run_loop.QuitClosure());

  // Notify of a writable change.
  transport_->OnWritableChangeOnMainThread();

  // Wait for event to be fired.
  run_loop.Run();
}

// Regression test for crbug.com/455519961
TEST_F(RtcTransportTest, NoCrashReceivingPacketsAfterContextDestroyed) {
  CreateInitializedTransport();
  Vector<uint8_t> data;

  DestroyContext();

  transport_->OnPacketReceivedOnMainThread(data, webrtc::Timestamp::Millis(0));
}

TEST_F(RtcTransportTest, NoCrashReceivingCandidateAfterContextDestroyed) {
  CreateInitializedTransport();

  DestroyContext();

  transport_->OnCandidateGatheredOnMainThread(webrtc::Candidate());
}

TEST_F(RtcTransportTest, CreateInDestroyedContextThrows) {
  DestroyContext();

  DummyExceptionStateForTesting exception_state;
  RtcTransport* transport =
      RtcTransport::Create(GetDocument().GetExecutionContext(),
                           CreateRtcTransportConfig(), exception_state);
  EXPECT_EQ(transport, nullptr);
  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ(exception_state.Code(),
            ToExceptionCode(DOMExceptionCode::kInvalidStateError));
}

TEST_F(RtcTransportTest, ConnectionDestroyedWhenContextIsDestroyed) {
  CreateInitializedTransport();
  bool connection_destroyed = false;
  mock_connection_->set_destroyed_flag(&connection_destroyed);

  // The transport itself stays alive.
  DestroyContext();
  EXPECT_TRUE(connection_destroyed);
}

TEST_F(RtcTransportTest, CallsAfterContextDestroyedDoNotCrash) {
  CreateInitializedTransport();
  DestroyContext();

  auto* init = RtcTransportICECandidateInit::Create();
  init->setType(V8RTCIceCandidateType(V8RTCIceCandidateType::Enum::kHost));
  init->setAddress("1.2.3.4");
  init->setPort(1234);
  init->setUsernameFragment("username");
  init->setPassword("password");
  transport_->addRemoteCandidate(init, ASSERT_NO_EXCEPTION);

  auto* packet = RtcSendPacketParameters::Create();
  Vector<uint8_t> data;
  data.Append("packet", 6);
  packet->setData(MakeArrayBufferSource(data));
  HeapVector<Member<RtcSendPacketParameters>> packets;
  packets.push_back(packet);
  transport_->sendPackets(packets);

  transport_->setRemoteDtlsParameters(CreateRtcDtlsParameters());
  transport_->OnWritableChangeOnMainThread();

  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  ScriptPromiseTester tester(script_state, transport_->writable(script_state));
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());
  EXPECT_FALSE(tester.Value().V8Value()->IsTrue());
}

class RtcTransportParseStunServersTest : public PageTestBase {
 public:
  void SetUp() override {
    PageTestBase::SetUp(gfx::Size());
    context_ = GetDocument().GetExecutionContext();
    mock_connection_ =
        std::make_unique<testing::NiceMock<MockAsyncDatagramConnection>>();
  }

 protected:
  Persistent<ExecutionContext> context_;
  std::unique_ptr<MockAsyncDatagramConnection> mock_connection_;
};

TEST_F(RtcTransportParseStunServersTest, SuccessWithUrlsSequence) {
  DummyExceptionStateForTesting exception_state;
  auto* config = RtcTransportConfig::Create();
  auto* ice_server = RTCIceServer::Create();
  Vector<String> urls;
  urls.push_back("stun:stun1.example.net:19302");
  urls.push_back("stun:stun2.example.net:19302");
  ice_server->setUrls(
      MakeGarbageCollected<V8UnionStringOrStringSequence>(urls));
  HeapVector<Member<RTCIceServer>> ice_servers;
  ice_servers.push_back(ice_server);
  config->setIceServers(ice_servers);

  auto* transport = RtcTransport::CreateForTests(
      context_, config, exception_state, std::move(mock_connection_));
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_NE(transport, nullptr);
}

TEST_F(RtcTransportParseStunServersTest, FailureMissingIceServers) {
  DummyExceptionStateForTesting exception_state;
  auto* config = RtcTransportConfig::Create();
  auto* transport = RtcTransport::CreateForTests(
      context_, config, exception_state, std::move(mock_connection_));
  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ(exception_state.Code(),
            ToExceptionCode(DOMExceptionCode::kNotSupportedError));
  EXPECT_EQ(transport, nullptr);
}

TEST_F(RtcTransportParseStunServersTest, FailureMissingUrls) {
  DummyExceptionStateForTesting exception_state;
  auto* config = RtcTransportConfig::Create();
  auto* ice_server = RTCIceServer::Create();
  HeapVector<Member<RTCIceServer>> ice_servers;
  ice_servers.push_back(ice_server);
  config->setIceServers(ice_servers);

  auto* transport = RtcTransport::CreateForTests(
      context_, config, exception_state, std::move(mock_connection_));
  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ(exception_state.Code(),
            ToExceptionCode(DOMExceptionCode::kNotSupportedError));
  EXPECT_EQ(transport, nullptr);
}

TEST_F(RtcTransportParseStunServersTest, FailureInvalidUrl) {
  DummyExceptionStateForTesting exception_state;
  auto* config = RtcTransportConfig::Create();
  auto* ice_server = RTCIceServer::Create();
  ice_server->setUrls(
      MakeGarbageCollected<V8UnionStringOrStringSequence>("invalid-url"));
  HeapVector<Member<RTCIceServer>> ice_servers;
  ice_servers.push_back(ice_server);
  config->setIceServers(ice_servers);

  auto* transport = RtcTransport::CreateForTests(
      context_, config, exception_state, std::move(mock_connection_));
  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ(exception_state.Code(),
            ToExceptionCode(DOMExceptionCode::kNotSupportedError));
  EXPECT_EQ(transport, nullptr);
}

TEST_F(RtcTransportParseStunServersTest, FailureMissingTurnCredentials) {
  DummyExceptionStateForTesting exception_state;
  auto* config = RtcTransportConfig::Create();
  auto* ice_server = RTCIceServer::Create();
  ice_server->setUrls(MakeGarbageCollected<V8UnionStringOrStringSequence>(
      "turn:turn.example.org:12345"));
  HeapVector<Member<RTCIceServer>> ice_servers;
  ice_servers.push_back(ice_server);
  config->setIceServers(ice_servers);

  auto* transport = RtcTransport::CreateForTests(
      context_, config, exception_state, std::move(mock_connection_));
  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ(exception_state.Code(),
            ToExceptionCode(DOMExceptionCode::kNotSupportedError));
  EXPECT_EQ(transport, nullptr);
}

TEST_F(RtcTransportTest, SetRemoteDtlsParameters) {
  CreateInitializedTransport();
  auto* params = CreateRtcDtlsParameters();

  EXPECT_CALL(
      *mock_connection_,
      SetRemoteDtlsParameters(testing::Eq(String("sha-256")), testing::_,
                              webrtc::DatagramConnection::SSLRole::kServer))
      .WillOnce([](String digestAlgorithm, Vector<uint8_t> fingerprint,
                   webrtc::DatagramConnection::SSLRole ssl_role) {
        EXPECT_EQ(fingerprint, String("fingerprint").RawByteSpan());
      });

  transport_->setRemoteDtlsParameters(params);
}

TEST_F(RtcTransportTest, AddRemoteCandidateInvalidAddress) {
  CreateInitializedTransport();
  auto* init = RtcTransportICECandidateInit::Create();
  init->setType(V8RTCIceCandidateType(V8RTCIceCandidateType::Enum::kHost));
  init->setAddress("invalid");
  init->setPort(1234);
  init->setUsernameFragment("username");
  init->setPassword("password");

  DummyExceptionStateForTesting exception_state;
  transport_->addRemoteCandidate(init, exception_state);
  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ(exception_state.Code(),
            static_cast<int>(DOMExceptionCode::kSyntaxError));
  EXPECT_EQ("Invalid address", exception_state.Message());
}

TEST_F(RtcTransportTest, OnIceCandidate) {
  CreateInitializedTransport();

  auto* wait = MakeGarbageCollected<WaitForEvent>();
  base::RunLoop run_loop;
  wait->AddEventListener(transport_, event_type_names::kIcecandidate);
  wait->AddCompletionClosure(run_loop.QuitClosure());

  webrtc::Candidate candidate;
  candidate.set_username("username");
  candidate.set_password("password");
  candidate.set_address(webrtc::SocketAddress("1.2.3.4", 1234));
  candidate.set_type(webrtc::IceCandidateType::kHost);
  transport_->OnCandidateGatheredOnMainThread(candidate);

  // Wait for event to be fired.
  run_loop.Run();

  auto* event = static_cast<RtcTransportIceEvent*>(wait->GetLastEvent());
  ASSERT_NE(event, nullptr);
  auto* ice_candidate = event->candidate();
  EXPECT_EQ(ice_candidate->usernameFragment(), "username");
  EXPECT_EQ(ice_candidate->password(), "password");
  EXPECT_EQ(ice_candidate->address(), "1.2.3.4");
  EXPECT_EQ(ice_candidate->port(), 1234);
  EXPECT_EQ(ice_candidate->type(),
            V8RTCIceCandidateType(V8RTCIceCandidateType::Enum::kHost));
}

TEST_F(RtcTransportTest, DtlsWireProtocol) {
  RtcTransportConfig* config = CreateRtcTransportConfig();
  config->setWireProtocol(V8RtcTransportWireProtocol::Enum::kDtls);
  CreateInitializedTransport(config);
}

TEST_F(RtcTransportTest, DtlsSrtpWireProtocol) {
  RtcTransportConfig* config = CreateRtcTransportConfig();
  config->setWireProtocol(V8RtcTransportWireProtocol::Enum::kDtlsSrtp);
  CreateInitializedTransport(config);
}

TEST_F(RtcTransportTest, DtlsWithFeedbackWireProtocol) {
  RtcTransportConfig* config = CreateRtcTransportConfig();
  config->setWireProtocol(V8RtcTransportWireProtocol::Enum::kDtlsWithFeedback);
  CreateInitializedTransport(config);
}

TEST_F(RtcTransportTest, DefaultWireProtocolIsDtlsSrtp) {
  RtcTransportConfig* config = CreateRtcTransportConfig();
  EXPECT_EQ(config->wireProtocol().AsEnum(),
            V8RtcTransportWireProtocol::Enum::kDtlsSrtp);
}

// Tests with the real threading: calls on the RtcTransport are forwarded to a
// (mock) webrtc::DatagramConnection on the network thread.
class RtcTransportMultithreadedTest : public PageTestBase {
 public:
  void SetUp() override {
    PageTestBase::SetUp(gfx::Size());
    mock_sync_connection_ = webrtc::make_ref_counted<
        testing::NiceMock<webrtc::MockDatagramConnection>>();
  }

  void TearDown() override {
    PageTestBase::TearDown();
    // Destroying the page posted the teardown of the connection to the network
    // thread. Let that happen before the mock is verified and destroyed.
    FlushRtcTransportNetworkThread();
  }

  RtcTransport* CreateTransport(ExecutionContext* context) {
    return RtcTransport::CreateForTests(
        context, CreateRtcTransportConfig(), ASSERT_NO_EXCEPTION,
        /*async_datagram_connection=*/nullptr, mock_sync_connection_);
  }

  RtcTransport* CreateTransport() {
    return CreateTransport(GetDocument().GetExecutionContext());
  }

 protected:
  webrtc::scoped_refptr<webrtc::MockDatagramConnection> mock_sync_connection_;
};

TEST_F(RtcTransportMultithreadedTest, SetRemoteDtlsParameters) {
  RtcTransport* transport = CreateTransport();

  base::RunLoop run_loop;
  EXPECT_CALL(*mock_sync_connection_, SetRemoteDtlsParameters(_, _, _, _))
      .WillOnce([&] { run_loop.Quit(); });

  transport->setRemoteDtlsParameters(CreateRtcDtlsParameters());
  run_loop.Run();
}

TEST_F(RtcTransportMultithreadedTest, SendPackets) {
  RtcTransport* transport = CreateTransport();

  const size_t kPacketCount = 3;

  size_t packets_sent = 0;
  base::RunLoop run_loop;
  EXPECT_CALL(*mock_sync_connection_, SendPackets)
      .WillRepeatedly(
          [&](base::span<webrtc::DatagramConnection::PacketSendParameters>
                  packet_payloads) {
            packets_sent += packet_payloads.size();
            if (packets_sent == kPacketCount) {
              run_loop.Quit();
            }
            return true;
          });

  HeapVector<Member<RtcSendPacketParameters>> packets;
  for (size_t i = 0; i < kPacketCount; i++) {
    auto* params = RtcSendPacketParameters::Create();
    Vector<uint8_t> data;
    data.Append("packet", 6);
    params->setData(MakeArrayBufferSource(data));
    packets.push_back(params);
  }
  transport->sendPackets(packets);
  run_loop.Run();
}

TEST_F(RtcTransportMultithreadedTest, Writable) {
  RtcTransport* transport = CreateTransport();
  EXPECT_CALL(*mock_sync_connection_, Writable())
      .WillOnce(testing::Return(true));

  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  ScriptPromiseTester tester(script_state, transport->writable(script_state));
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());
  EXPECT_TRUE(tester.Value().V8Value()->IsTrue());
}

TEST_F(RtcTransportMultithreadedTest, ConnectionTerminatedOnNetworkThread) {
  CreateTransport();
  EXPECT_CALL(*mock_sync_connection_, Terminate);

  GetDocument().GetExecutionContext()->NotifyContextDestroyed();
  FlushRtcTransportNetworkThread();
}

// writable() can be called with the script state of another context than the
// one that the transport belongs to, e.g. from the parent of an iframe. That
// promise must settle even if the context of the transport is destroyed while
// the network thread is working on the answer.
TEST_F(RtcTransportMultithreadedTest,
       WritableFromOtherContextSettlesAfterTransportContextIsDestroyed) {
  // A frame with a real scheduler, unlike the one of a DummyPageHolder: once
  // it is detached, tasks posted to its task runners are dropped.
  frame_test_helpers::WebViewHelper transport_web_view;
  Persistent<RtcTransport> transport = CreateTransport(To<LocalDOMWindow>(
      transport_web_view.Initialize()->GetPage()->MainFrame()->DomWindow()));
  EXPECT_CALL(*mock_sync_connection_, Writable())
      .WillOnce(testing::Return(true));

  V8TestingScope caller_scope;
  ScriptState* caller_script_state = caller_scope.GetScriptState();
  std::optional<ScriptPromiseTester> tester;
  {
    ScopedBlockedRtcTransportNetworkThread blocked_network_thread;
    tester.emplace(caller_script_state,
                   transport->writable(caller_script_state));
    // Detaches the frame of the transport.
    transport_web_view.Reset();
    // The task queues of a detached frame are shut down, and drop the tasks
    // that are posted to them, once they are empty at the end of a task.
    test::RunPendingTasks();
  }

  tester->WaitUntilSettled();
  EXPECT_TRUE(tester->IsFulfilled());
  EXPECT_TRUE(tester->Value().V8Value()->IsTrue());
}

// Tests with an RtcTransport in a worker, using the real network thread and
// the real WebRTC objects. Terminating the worker destroys its context and
// then its Oilpan heap, no matter what the network thread is doing for the
// worker at that time. The network thread is shared by all contexts in the
// process and must not touch the worker's heap afterwards.
class RtcTransportWorkerTest : public testing::Test {
 protected:
  void TearDown() override { FlushRtcTransportNetworkThread(); }

  // Must be called on the thread of `context`.
  static RtcTransport* CreateTransport(ExecutionContext& context) {
    auto* config = RtcTransportConfig::Create();
    config->setIceServers({});
    config->setIceControlling(true);
    RtcTransport* transport =
        RtcTransport::Create(&context, config, ASSERT_NO_EXCEPTION);
    EXPECT_TRUE(transport);
    return transport;
  }

 private:
  test::TaskEnvironment task_environment_;
};

TEST_F(RtcTransportWorkerTest, TerminatedBeforeNetworkThreadRuns) {
  RtcTransportTestWorker worker;
  ScopedBlockedRtcTransportNetworkThread blocked_network_thread;

  worker.RunOnWorkerThread(
      [](ExecutionContext& context) { CreateTransport(context); });
  worker.TerminateAndWait();

  // Initializes the NetworkState and creates the connection, both for a
  // context that no longer exists, and then tears them down again.
  blocked_network_thread.UnblockAndFlush();
}

TEST_F(RtcTransportWorkerTest, TerminatedWithEstablishedConnection) {
  RtcTransportTestWorker worker;
  worker.RunOnWorkerThread(
      [](ExecutionContext& context) { CreateTransport(context); });
  FlushRtcTransportNetworkThread();

  ScopedBlockedRtcTransportNetworkThread blocked_network_thread;
  worker.TerminateAndWait();

  // Tears down the connection and the NetworkState.
  blocked_network_thread.UnblockAndFlush();
}

TEST_F(RtcTransportWorkerTest, TerminatedWithPendingWritable) {
  RtcTransportTestWorker worker;
  ScopedBlockedRtcTransportNetworkThread blocked_network_thread;

  worker.RunOnWorkerThread([](ExecutionContext& context) {
    ScriptState* script_state = To<WorkerOrWorkletGlobalScope>(context)
                                    .ScriptController()
                                    ->GetScriptState();
    ScriptState::Scope scope(script_state);
    CreateTransport(context)->writable(script_state);
  });
  worker.TerminateAndWait();

  // Answers writable() for a promise resolver that no longer exists.
  blocked_network_thread.UnblockAndFlush();
}

}  // namespace blink
