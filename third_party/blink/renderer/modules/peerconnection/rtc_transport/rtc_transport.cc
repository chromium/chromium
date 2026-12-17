// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/peerconnection/rtc_transport/rtc_transport.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/renderer/bindings/core/v8/idl_types.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_string_stringsequence.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_dtls_parameters.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_ice_server.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_send_packet_parameters.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_transport_config.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_transport_ice_candidate_init.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_transport_ssl_role.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_transport_wire_protocol.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/execution_context/execution_context_lifecycle_observer.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/timing/performance.h"
#include "third_party/blink/renderer/core/typed_arrays/dom_array_buffer_util.h"
#include "third_party/blink/renderer/modules/peerconnection/peer_connection_util.h"
#include "third_party/blink/renderer/modules/peerconnection/rtc_ice_candidate.h"
#include "third_party/blink/renderer/modules/peerconnection/rtc_transport/rtc_received_packet.h"
#include "third_party/blink/renderer/modules/peerconnection/rtc_transport/rtc_transport_dependencies.h"
#include "third_party/blink/renderer/modules/peerconnection/rtc_transport/rtc_transport_ice_candidate.h"
#include "third_party/blink/renderer/modules/peerconnection/rtc_transport/rtc_transport_ice_event.h"
#include "third_party/blink/renderer/platform/allow_discouraged_type.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/cross_thread_handle.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/heap/visitor.h"
#include "third_party/blink/renderer/platform/p2p/port_allocator.h"
#include "third_party/blink/renderer/platform/peerconnection/webrtc_util.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/sequence_bound.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "third_party/webrtc/api/candidate.h"
#include "third_party/webrtc/api/datagram_connection.h"
#include "third_party/webrtc/api/datagram_connection_factory.h"
#include "third_party/webrtc/api/environment/environment.h"
#include "third_party/webrtc/api/peer_connection_interface.h"
#include "third_party/webrtc/api/rtc_error.h"
#include "third_party/webrtc/api/scoped_refptr.h"
#include "third_party/webrtc/api/transport/enums.h"
#include "third_party/webrtc/api/units/timestamp.h"
#include "third_party/webrtc/p2p/base/port.h"
#include "third_party/webrtc/p2p/base/port_allocator.h"
#include "third_party/webrtc/p2p/base/transport_description.h"
#include "third_party/webrtc/pc/ice_server_parsing.h"
#include "third_party/webrtc/rtc_base/buffer.h"
#include "third_party/webrtc/rtc_base/rtc_certificate.h"
#include "third_party/webrtc/rtc_base/rtc_certificate_generator.h"
#include "third_party/webrtc/rtc_base/socket_address.h"
#include "third_party/webrtc/rtc_base/ssl_identity.h"

namespace blink {
namespace {
using PacketSendParameters = webrtc::DatagramConnection::PacketSendParameters;

// Maximum known size (SHA-512). See
// third_party/webrtc/rtc_base/message_digest.h
const size_t kMaxDigestSize = 64;

class DatagramConnectionObserver : public webrtc::DatagramConnection::Observer {
 public:
  DatagramConnectionObserver(
      scoped_refptr<base::SequencedTaskRunner> main_task_runner,
      CrossThreadWeakHandle<RtcTransport> transport)
      : main_task_runner_(main_task_runner), transport_(transport) {}
  ~DatagramConnectionObserver() override = default;

  void OnCandidateGathered(const webrtc::Candidate& candidate) override {
    webrtc::Candidate candidate_copy = candidate;
    PostCrossThreadTask(
        *main_task_runner_, FROM_HERE,
        CrossThreadBindOnce(&RtcTransport::OnCandidateGatheredOnMainThread,
                            MakeUnwrappingCrossThreadWeakHandle(transport_),
                            candidate_copy));
  }

  void OnPacketReceived(std::span<const uint8_t> data,
                        PacketMetadata metadata) override {
    Vector<uint8_t> data_vec(data);
    PostCrossThreadTask(
        *main_task_runner_, FROM_HERE,
        CrossThreadBindOnce(&RtcTransport::OnPacketReceivedOnMainThread,
                            MakeUnwrappingCrossThreadWeakHandle(transport_),
                            std::move(data_vec), metadata.receive_time));
  }

  // TODO(crbug.com/443019066): Hook up this with JS events once the API design
  // includes them.
  void OnSendError() override {}
  void OnConnectionError() override {}
  void OnWritableChange() override {
    PostCrossThreadTask(
        *main_task_runner_, FROM_HERE,
        CrossThreadBindOnce(&RtcTransport::OnWritableChangeOnMainThread,
                            MakeUnwrappingCrossThreadWeakHandle(transport_)));
  }

 private:
  scoped_refptr<base::SequencedTaskRunner> main_task_runner_;
  CrossThreadWeakHandle<RtcTransport> transport_;
};

V8RTCIceCandidateType IceCandidateTypeFrom(webrtc::IceCandidateType type) {
  switch (type) {
    case webrtc::IceCandidateType::kHost:
      return V8RTCIceCandidateType(V8RTCIceCandidateType::Enum::kHost);
    case webrtc::IceCandidateType::kSrflx:
      return V8RTCIceCandidateType(V8RTCIceCandidateType::Enum::kSrflx);
    case webrtc::IceCandidateType::kPrflx:
      return V8RTCIceCandidateType(V8RTCIceCandidateType::Enum::kPrflx);
    case webrtc::IceCandidateType::kRelay:
      return V8RTCIceCandidateType(V8RTCIceCandidateType::Enum::kRelay);
  }
}

webrtc::IceCandidateType WebrtcIceCandidateTypeFromIdl(
    V8RTCIceCandidateType type) {
  switch (type.AsEnum()) {
    case V8RTCIceCandidateType::Enum::kHost:
      return webrtc::IceCandidateType::kHost;
    case V8RTCIceCandidateType::Enum::kSrflx:
      return webrtc::IceCandidateType::kSrflx;
    case V8RTCIceCandidateType::Enum::kPrflx:
      return webrtc::IceCandidateType::kPrflx;
    case V8RTCIceCandidateType::Enum::kRelay:
      return webrtc::IceCandidateType::kRelay;
  }
}

struct StunAndTurnServers {
  webrtc::ServerAddresses stun_servers;
  std::vector<webrtc::RelayServerConfig> turn_servers
      ALLOW_DISCOURAGED_TYPE("Interacting with webrtc library APIs");
};

std::unique_ptr<StunAndTurnServers> ParseStunServers(
    const RtcTransportConfig* config,
    ExceptionState& exception_state) {
  auto stun_and_turn_servers = std::make_unique<StunAndTurnServers>();
  if (!config->hasIceServers()) {
    exception_state.ThrowDOMException(DOMExceptionCode::kNotSupportedError,
                                      "Missing iceServers");
    return stun_and_turn_servers;
  }

  webrtc::PeerConnectionInterface::IceServers ice_servers;
  for (const RTCIceServer* ice_server : config->iceServers()) {
    if (ice_server->hasUrl()) {
      exception_state.ThrowDOMException(
          DOMExceptionCode::kNotSupportedError,
          "'url' field not supported, use 'urls'");
      return stun_and_turn_servers;
    }
    if (!ice_server->hasUrls()) {
      exception_state.ThrowDOMException(DOMExceptionCode::kNotSupportedError,
                                        "Ice server must have 'urls'");
      return stun_and_turn_servers;
    }

    webrtc::PeerConnectionInterface::IceServer server;
    switch (ice_server->urls()->GetContentType()) {
      case V8UnionStringOrStringSequence::ContentType::kString:
        server.urls.push_back(ice_server->urls()->GetAsString().Utf8());
        break;
      case V8UnionStringOrStringSequence::ContentType::kStringSequence:
        for (const String& url : ice_server->urls()->GetAsStringSequence()) {
          server.urls.push_back(url.Utf8());
        }
    }
    if (ice_server->hasUsername()) {
      server.username = ice_server->username().Utf8();
    }
    if (ice_server->hasCredential()) {
      server.password = ice_server->credential().Utf8();
    }
    ice_servers.push_back(server);
  }
  webrtc::RTCError error = webrtc::ParseIceServersOrError(
      ice_servers, &stun_and_turn_servers->stun_servers,
      &stun_and_turn_servers->turn_servers);
  if (!error.ok()) {
    exception_state.ThrowDOMException(DOMExceptionCode::kNotSupportedError,
                                      "Failed to parse ice servers");
  }

  return stun_and_turn_servers;
}

// The network-thread half of an RtcTransport. It creates the
// webrtc::DatagramConnection and is the only object that calls into it, since
// WebRTC expects all of that to happen on the network thread.
//
// Owned by AsyncDatagramConnectionImpl through a SequenceBound, so it is
// constructed, called and destroyed by tasks that run on
// RtcTransportDependencies::NetworkTaskRunner() in the order they were posted.
// This is the same split as IceTransportProxy/IceTransportHost in ../adapters/.
class DatagramConnectionHost {
 public:
  DatagramConnectionHost(
      scoped_refptr<RtcTransportDependencies::NetworkState> network_state,
      std::unique_ptr<StunAndTurnServers> stun_and_turn_servers,
      bool ice_controlling,
      const webrtc::Environment& env,
      webrtc::scoped_refptr<webrtc::RTCCertificate> certificate,
      std::unique_ptr<webrtc::DatagramConnection::Observer> observer,
      webrtc::DatagramConnection::WireProtocol wire_protocol)
      : datagram_connection_(CreateConnection(*network_state,
                                              *stun_and_turn_servers,
                                              ice_controlling,
                                              env,
                                              std::move(certificate),
                                              std::move(observer),
                                              wire_protocol)) {}

  // For tests that provide their own webrtc::DatagramConnection.
  explicit DatagramConnectionHost(
      webrtc::scoped_refptr<webrtc::DatagramConnection> datagram_connection)
      : datagram_connection_(std::move(datagram_connection)) {}

  DatagramConnectionHost(const DatagramConnectionHost&) = delete;
  DatagramConnectionHost& operator=(const DatagramConnectionHost&) = delete;

  ~DatagramConnectionHost() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    datagram_connection_->Terminate([] {});
  }

  void AddRemoteCandidate(const webrtc::Candidate& candidate) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    // Set IceParameters to add passwords to any peer reflexive candidates we
    // have already received.
    datagram_connection_->SetRemoteIceParameters(
        webrtc::IceParameters(candidate.username(), candidate.password(),
                              /*ice_renomination=*/true));
    datagram_connection_->AddRemoteCandidate(candidate);
  }

  void Writable(CrossThreadOnceFunction<void(bool)> callback) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    std::move(callback).Run(datagram_connection_->Writable());
  }

  void SetRemoteDtlsParameters(const std::string& digest_algorithm,
                               const Vector<uint8_t>& fingerprint,
                               webrtc::DatagramConnection::SSLRole ssl_role) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    datagram_connection_->SetRemoteDtlsParameters(
        digest_algorithm, fingerprint.data(), fingerprint.size(), ssl_role);
  }

  void SendPackets(std::unique_ptr<Vector<Vector<uint8_t>>> packet_payloads) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    std::vector<PacketSendParameters> send_params;
    send_params.reserve(packet_payloads->size());
    for (const Vector<uint8_t>& payload : *packet_payloads) {
      send_params.push_back(PacketSendParameters{.payload = payload});
    }
    datagram_connection_->SendPackets(send_params);
  }

 private:
  static webrtc::scoped_refptr<webrtc::DatagramConnection> CreateConnection(
      RtcTransportDependencies::NetworkState& network_state,
      const StunAndTurnServers& stun_and_turn_servers,
      bool ice_controlling,
      const webrtc::Environment& env,
      webrtc::scoped_refptr<webrtc::RTCCertificate> certificate,
      std::unique_ptr<webrtc::DatagramConnection::Observer> observer,
      webrtc::DatagramConnection::WireProtocol wire_protocol) {
    // The port allocator keeps `network_state` alive for as long as the
    // connection needs it.
    std::unique_ptr<P2PPortAllocator> port_allocator =
        network_state.CreatePortAllocator();
    port_allocator->SetConfiguration(stun_and_turn_servers.stun_servers,
                                     stun_and_turn_servers.turn_servers, 0,
                                     webrtc::PortPrunePolicy::NO_PRUNE);
    port_allocator->Initialize();

    return webrtc::CreateDatagramConnection(
        env, std::move(port_allocator), /*transport_name=*/"RtcTransport",
        ice_controlling, std::move(certificate), std::move(observer),
        wire_protocol);
  }

  const webrtc::scoped_refptr<webrtc::DatagramConnection> datagram_connection_;

  SEQUENCE_CHECKER(sequence_checker_);
};

// Runs on the network thread. `resolver` belongs to the thread of the context
// it was created in, so it is resolved by a task posted to
// `resolver_task_runner`.
void PostWritableResult(
    scoped_refptr<base::SequencedTaskRunner> resolver_task_runner,
    CrossThreadHandle<ScriptPromiseResolver<IDLBoolean>> resolver,
    bool writable) {
  PostCrossThreadTask(
      *resolver_task_runner, FROM_HERE,
      CrossThreadBindOnce([](ScriptPromiseResolver<IDLBoolean>* resolver,
                             bool writable) { resolver->Resolve(writable); },
                          MakeUnwrappingCrossThreadHandle(std::move(resolver)),
                          writable));
}

// Forwards calls made on the thread of the RtcTransport to its
// DatagramConnectionHost on the network thread.
class AsyncDatagramConnectionImpl : public AsyncDatagramConnection {
 public:
  explicit AsyncDatagramConnectionImpl(
      SequenceBound<DatagramConnectionHost> host)
      : host_(std::move(host)) {}

  // Destroying `host_` posts the destruction of the DatagramConnectionHost,
  // which terminates the connection, to the network thread.
  ~AsyncDatagramConnectionImpl() override = default;

  void AddRemoteCandidate(const webrtc::Candidate& candidate) override {
    host_.AsyncCall(&DatagramConnectionHost::AddRemoteCandidate)
        .WithArgs(candidate);
  }

  void Writable(ScriptPromiseResolver<IDLBoolean>* resolver) override {
    ExecutionContext* resolver_context = resolver->GetExecutionContext();
    if (!resolver_context || resolver_context->IsContextDestroyed()) {
      // Nothing can observe the promise.
      return;
    }
    // Reply on a task runner of the context that the resolver belongs to. In a
    // cross-realm call that is not the context of the RtcTransport, and it can
    // still be alive when the latter has been destroyed.
    host_.AsyncCall(&DatagramConnectionHost::Writable)
        .WithArgs(CrossThreadBindOnce(
            &PostWritableResult,
            resolver_context->GetTaskRunner(TaskType::kNetworking),
            MakeCrossThreadHandle(resolver)));
  }

  void SetRemoteDtlsParameters(
      String digestAlgorithm,
      Vector<uint8_t> fingerprint,
      webrtc::DatagramConnection::SSLRole ssl_role) override {
    host_.AsyncCall(&DatagramConnectionHost::SetRemoteDtlsParameters)
        .WithArgs(digestAlgorithm.Utf8(), std::move(fingerprint), ssl_role);
  }

  void SendPackets(
      std::unique_ptr<Vector<Vector<uint8_t>>> packet_payloads) override {
    host_.AsyncCall(&DatagramConnectionHost::SendPackets)
        .WithArgs(std::move(packet_payloads));
  }

 private:
  SequenceBound<DatagramConnectionHost> host_;
};

webrtc::DatagramConnection::WireProtocol ToWebrtcWireProtocol(
    V8RtcTransportWireProtocol wire_protocol) {
  switch (wire_protocol.AsEnum()) {
    case V8RtcTransportWireProtocol::Enum::kDtls:
      return webrtc::DatagramConnection::WireProtocol::kDtls;
    case V8RtcTransportWireProtocol::Enum::kDtlsSrtp:
      return webrtc::DatagramConnection::WireProtocol::kDtlsSrtp;
    case V8RtcTransportWireProtocol::Enum::kDtlsWithFeedback:
      return webrtc::DatagramConnection::WireProtocol::kDtlsWithFeedback;
  }
}

}  // namespace

// static
RtcTransport* RtcTransport::Create(ExecutionContext* context,
                                   const RtcTransportConfig* config,
                                   ExceptionState& exception_state) {
  if (context->IsContextDestroyed()) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kInvalidStateError,
        "RtcTransport may not be created in a destroyed context.");
    return nullptr;
  }

  std::unique_ptr<StunAndTurnServers> stun_and_turn_servers =
      ParseStunServers(config, exception_state);
  if (exception_state.HadException()) {
    return nullptr;
  }
  if (!config->hasIceControlling()) {
    exception_state.ThrowDOMException(DOMExceptionCode::kNotSupportedError,
                                      "Missing iceControlling");
    return nullptr;
  }
  if (!config->hasWireProtocol()) {
    exception_state.ThrowDOMException(DOMExceptionCode::kNotSupportedError,
                                      "Missing wireProtocol");
    return nullptr;
  }

  auto* transport = MakeGarbageCollected<RtcTransport>(PassKey(), context);
  RtcTransportDependencies& dependencies =
      RtcTransportDependencies::From(*context);
  std::unique_ptr<webrtc::DatagramConnection::Observer> observer =
      std::make_unique<DatagramConnectionObserver>(
          context->GetTaskRunner(TaskType::kNetworking),
          MakeCrossThreadWeakHandle(transport));
  // Calls made on the transport from here on are posted to the network thread
  // behind the construction of the host, so there is no need to wait for it.
  transport->async_datagram_connection_ =
      std::make_unique<AsyncDatagramConnectionImpl>(
          SequenceBound<DatagramConnectionHost>(
              RtcTransportDependencies::NetworkTaskRunner(),
              dependencies.GetNetworkState(), std::move(stun_and_turn_servers),
              config->iceControlling(), dependencies.Environment(),
              transport->certificate_, std::move(observer),
              ToWebrtcWireProtocol(config->wireProtocol())));
  return transport;
}

// static
RtcTransport* RtcTransport::CreateForTests(
    ExecutionContext* context,
    const RtcTransportConfig* config,
    ExceptionState& exception_state,
    std::unique_ptr<AsyncDatagramConnection> async_datagram_connection,
    webrtc::scoped_refptr<webrtc::DatagramConnection> datagram_connection) {
  DCHECK(!(async_datagram_connection && datagram_connection));
  std::unique_ptr<StunAndTurnServers> stun_and_turn_servers =
      ParseStunServers(config, exception_state);
  if (exception_state.HadException()) {
    return nullptr;
  }

  auto* transport = MakeGarbageCollected<RtcTransport>(PassKey(), context);
  if (async_datagram_connection) {
    transport->async_datagram_connection_ =
        std::move(async_datagram_connection);
  } else if (datagram_connection) {
    transport->async_datagram_connection_ =
        std::make_unique<AsyncDatagramConnectionImpl>(
            SequenceBound<DatagramConnectionHost>(
                RtcTransportDependencies::NetworkTaskRunner(),
                std::move(datagram_connection)));
  }
  return transport;
}

RtcTransport::RtcTransport(PassKey, ExecutionContext* context)
    : ExecutionContextLifecycleObserver(context),
      digest_(webrtc::Buffer::CreateWithCapacity(kMaxDigestSize)) {
  // Should this be done async? cf
  // RTCCertificateGenerator::GenerateCertificateAsync.
  certificate_ = webrtc::RTCCertificateGenerator::GenerateCertificate(
      webrtc::KeyParams::ECDSA(), /*expires_ms=*/std::nullopt);

  std::string digestAlgorithm;
  certificate_->GetSSLCertificate().GetSignatureDigestAlgorithm(
      &digestAlgorithm);
  fingerprintDigestAlgorithm_ = String(digestAlgorithm);
  certificate_->GetSSLCertificate().ComputeDigest(digestAlgorithm, digest_);
}

RtcTransport::~RtcTransport() = default;

void RtcTransport::ContextDestroyed() {
  Dispose();
  received_packets_.clear();
}

void RtcTransport::OnCandidateGatheredOnMainThread(
    webrtc::Candidate candidate) {
  ExecutionContext* context = GetExecutionContext();
  if (!context || context->IsContextDestroyed()) {
    return;
  }
  DispatchEvent(*MakeGarbageCollected<RtcTransportIceEvent>(
      MakeGarbageCollected<RtcTransportIceCandidate>(
          String::FromUtf8(candidate.username()),
          String::FromUtf8(candidate.password()),
          String::FromUtf8(candidate.address().ipaddr().ToString()),
          candidate.address().port(), IceCandidateTypeFrom(candidate.type()))));
}

void RtcTransport::OnPacketReceivedOnMainThread(
    Vector<uint8_t> data,
    webrtc::Timestamp receive_time) {
  ExecutionContext* context = GetExecutionContext();
  if (!context || context->IsContextDestroyed()) {
    // Context has gone away - eg page has been closed. Just bail.
    return;
  }
  received_packets_.push_back(MakeGarbageCollected<RtcReceivedPacket>(
      std::move(data), RTCTimeStampFromTimeTicks(
                           context, ConvertToBaseTimeTicks(receive_time))));
}

void RtcTransport::addRemoteCandidate(RtcTransportICECandidateInit* init,
                                      ExceptionState& exception_state) {
  webrtc::Candidate candidate;
  // Only UDP candidates supported.
  candidate.set_protocol("udp");

  webrtc::SocketAddress address =
      webrtc::SocketAddress(init->address().Utf8(), init->port());
  if (address.ipaddr().IsNil()) {
    exception_state.ThrowDOMException(DOMExceptionCode::kSyntaxError,
                                      "Invalid address");
    return;
  }

  candidate.set_address(address);
  candidate.set_username(init->usernameFragment().Utf8());
  candidate.set_password(init->password().Utf8());
  candidate.set_type(WebrtcIceCandidateTypeFromIdl(init->type()));

  if (!async_datagram_connection_) {
    return;
  }

  async_datagram_connection_->AddRemoteCandidate(candidate);
}

HeapVector<Member<RtcReceivedPacket>> RtcTransport::getReceivedPackets() {
  HeapVector<Member<RtcReceivedPacket>> packets;
  std::swap(packets, received_packets_);
  return packets;
}

void RtcTransport::sendPackets(
    HeapVector<Member<RtcSendPacketParameters>> packets) {
  if (!async_datagram_connection_) {
    return;
  }
  auto packet_payloads = std::make_unique<Vector<Vector<uint8_t>>>();
  packet_payloads->reserve(packets.size());
  for (const auto& packet : packets) {
    // Copy from the data buffer source into a new Vector.
    packet_payloads->emplace_back(
        AsSpan<SharedBufferPolicy::kAllow>(*packet->data()));
  }

  async_datagram_connection_->SendPackets(std::move(packet_payloads));
}

void RtcTransport::setRemoteDtlsParameters(RtcDtlsParameters* parameters) {
  if (!async_datagram_connection_) {
    return;
  }

  async_datagram_connection_->SetRemoteDtlsParameters(
      parameters->fingerprintDigestAlgorithm(),
      Vector<uint8_t>(parameters->fingerprint()->ByteSpan()),
      parameters->sslRole() == V8RtcTransportSslRole::Enum::kServer
          ? webrtc::DatagramConnection::SSLRole::kServer
          : webrtc::DatagramConnection::SSLRole::kClient);
}

ScriptPromise<IDLBoolean> RtcTransport::writable(ScriptState* script_state) {
  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<IDLBoolean>>(script_state);

  if (async_datagram_connection_) {
    async_datagram_connection_->Writable(resolver);
  } else {
    resolver->Resolve(false);
  }

  return resolver->Promise();
}

void RtcTransport::OnWritableChangeOnMainThread() {
  ExecutionContext* context = GetExecutionContext();
  if (!context || context->IsContextDestroyed()) {
    return;
  }
  DispatchEvent(*Event::Create(event_type_names::kWritablechange));
}

void RtcTransport::Trace(Visitor* visitor) const {
  ScriptWrappable::Trace(visitor);
  EventTarget::Trace(visitor);
  ExecutionContextLifecycleObserver::Trace(visitor);
  visitor->Trace(received_packets_);
}

void RtcTransport::Dispose() {
  // Tears the connection down on the network thread.
  async_datagram_connection_.reset();
}

}  // namespace blink
