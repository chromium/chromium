// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/network/web_transport.h"

#include <array>
#include <set>
#include <vector>

#include "base/barrier_closure.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/files/file_util.h"
#include "base/functional/callback_helpers.h"
#include "base/rand_util.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "mojo/public/cpp/bindings/message.h"
#include "mojo/public/cpp/system/simple_watcher.h"
#include "mojo/public/cpp/test_support/fake_message_dispatch_context.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/cert/mock_cert_verifier.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_request_headers.h"
#include "net/log/net_log_event_type.h"
#include "net/log/test_net_log.h"
#include "net/quic/quic_context.h"
#include "net/quic/web_transport_client.h"
#include "net/test/test_data_directory.h"
#include "net/third_party/quiche/src/quiche/quic/core/crypto/proof_source_x509.h"
#include "net/third_party/quiche/src/quiche/quic/core/http/quic_spdy_session.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_dispatcher.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_error_codes.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_session.h"
#include "net/third_party/quiche/src/quiche/quic/core/web_transport_interface.h"
#include "net/third_party/quiche/src/quiche/quic/test_tools/crypto_test_utils.h"
#include "net/third_party/quiche/src/quiche/quic/test_tools/quic_test_backend.h"
#include "net/tools/quic/quic_simple_server.h"
#include "net/url_request/url_request_context.h"
#include "services/network/network_context.h"
#include "services/network/network_service.h"
#include "services/network/public/cpp/constants.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/mojom/client_security_state.mojom.h"
#include "services/network/public/mojom/ip_address_space.mojom.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/test/client_security_state_builder.h"
#include "services/network/test/fake_test_cert_verifier_params_factory.h"
#include "services/network/test/test_url_loader_network_observer.h"
#include "services/network/url_request_context_builder_mojo.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "third_party/boringssl/src/pki/pem.h"

namespace network {
namespace {

using ::testing::ElementsAre;
using ::testing::Eq;
using ::testing::Pointee;
using ::testing::SizeIs;

class HostResolverFactory final : public net::HostResolver::Factory {
 public:
  explicit HostResolverFactory(std::unique_ptr<net::HostResolver> resolver)
      : resolver_(std::move(resolver)) {}

  std::unique_ptr<net::HostResolver> CreateResolver(
      net::HostResolverManager* manager,
      std::string_view host_mapping_rules,
      bool enable_caching,
      bool enable_stale) override {
    DCHECK(resolver_);
    return std::move(resolver_);
  }

  // See HostResolver::CreateStandaloneResolver.
  std::unique_ptr<net::HostResolver> CreateStandaloneResolver(
      net::NetLog* net_log,
      const net::HostResolver::ManagerOptions& options,
      std::string_view host_mapping_rules,
      bool enable_caching,
      bool enable_stale) override {
    NOTREACHED();
  }

 private:
  std::unique_ptr<net::HostResolver> resolver_;
};

// A clock that only mocks out WallNow(), but uses real Now() and
// ApproximateNow().  Useful for certificate verification.
class TestWallClock : public quic::QuicClock {
 public:
  quic::QuicTime Now() const override {
    return quic::QuicChromiumClock::GetInstance()->Now();
  }
  quic::QuicTime ApproximateNow() const override {
    return quic::QuicChromiumClock::GetInstance()->ApproximateNow();
  }
  quic::QuicWallTime WallNow() const override { return wall_now_; }

  void set_wall_now(quic::QuicWallTime now) { wall_now_ = now; }

 private:
  quic::QuicWallTime wall_now_ = quic::QuicWallTime::Zero();
};

class TestConnectionHelper : public quic::QuicConnectionHelperInterface {
 public:
  const quic::QuicClock* GetClock() const override { return &clock_; }
  quic::QuicRandom* GetRandomGenerator() override {
    return quic::QuicRandom::GetInstance();
  }
  quiche::QuicheBufferAllocator* GetStreamSendBufferAllocator() override {
    return &allocator_;
  }

  TestWallClock& clock() { return clock_; }

 private:
  TestWallClock clock_;
  quiche::SimpleBufferAllocator allocator_;
};

mojom::NetworkContextParamsPtr CreateNetworkContextParams() {
  auto context_params = mojom::NetworkContextParams::New();
  // Use a dummy CertVerifier that always passes cert verification, since
  // these unittests don't need to test CertVerifier behavior.
  context_params->cert_verifier_params =
      FakeTestCertVerifierParamsFactory::GetCertVerifierParams();
  return context_params;
}

// We don't use mojo::BlockingCopyToString because it leads to deadlocks.
std::string Read(mojo::ScopedDataPipeConsumerHandle readable) {
  std::string output;
  while (true) {
    std::string buffer(1024, '\0');
    size_t actually_read_bytes = 0;
    MojoResult result = readable->ReadData(MOJO_READ_DATA_FLAG_NONE,
                                           base::as_writable_byte_span(buffer),
                                           actually_read_bytes);
    if (result == MOJO_RESULT_SHOULD_WAIT) {
      base::RunLoop run_loop;
      mojo::SimpleWatcher watcher(FROM_HERE,
                                  mojo::SimpleWatcher::ArmingPolicy::AUTOMATIC);
      watcher.Watch(
          readable.get(),
          MOJO_HANDLE_SIGNAL_READABLE | MOJO_HANDLE_SIGNAL_PEER_CLOSED,
          MOJO_WATCH_CONDITION_SATISFIED,
          base::IgnoreArgs<MojoResult, const mojo::HandleSignalsState&>(
              run_loop.QuitClosure()));
      run_loop.Run();
      continue;
    }
    if (result == MOJO_RESULT_FAILED_PRECONDITION) {
      return output;
    }
    DCHECK_EQ(result, MOJO_RESULT_OK);
    output.append(std::string_view(buffer).substr(0, actually_read_bytes));
  }
}

struct AcceptedBidirectionalStream {
  uint32_t stream_id;
  mojo::ScopedDataPipeConsumerHandle readable_for_incoming;
  mojo::ScopedDataPipeProducerHandle writable_for_outgoing;
};

AcceptedBidirectionalStream AcceptBidirectionalStream(
    mojo::Remote<mojom::WebTransport>& transport_remote) {
  base::test::TestFuture<uint32_t, mojo::ScopedDataPipeConsumerHandle,
                         mojo::ScopedDataPipeProducerHandle>
      stream_future;
  transport_remote->AcceptBidirectionalStream(stream_future.GetCallback());
  auto [stream_id, readable_for_incoming, writable_for_outgoing] =
      stream_future.Take();
  return {stream_id, std::move(readable_for_incoming),
          std::move(writable_for_outgoing)};
}

std::optional<net::WebTransportSendStreamStats> GetSendStreamStats(
    mojo::Remote<mojom::WebTransport>& transport_remote,
    uint32_t stream_id) {
  base::test::TestFuture<
      const std::vector<std::optional<net::WebTransportSendStreamStats>>&>
      stats_future;
  transport_remote->GetSendStreamStats({stream_id}, stats_future.GetCallback());
  auto stats = stats_future.Take();
  CHECK_EQ(stats.size(), 1u);
  return stats.front();
}

class TestHandshakeClient final : public mojom::WebTransportHandshakeClient {
 public:
  TestHandshakeClient(mojo::PendingReceiver<mojom::WebTransportHandshakeClient>
                          pending_receiver,
                      base::OnceClosure callback)
      : receiver_(this, std::move(pending_receiver)),
        callback_(std::move(callback)) {
    receiver_.set_disconnect_handler(base::BindOnce(
        &TestHandshakeClient::OnMojoConnectionError, base::Unretained(this)));
  }
  ~TestHandshakeClient() override = default;

  void OnBeforeConnect(const net::IPEndPoint& server_address) override {}

  void OnConnectionEstablished(
      mojo::PendingRemote<mojom::WebTransport> transport,
      mojo::PendingReceiver<mojom::WebTransportClient> client_receiver,
      const scoped_refptr<net::HttpResponseHeaders>& response_headers,
      const std::optional<std::string>& selected_application_protocol,
      mojom::WebTransportStatsPtr initial_stats,
      std::optional<uint32_t> max_datagram_size) override {
    transport_ = std::move(transport);
    client_receiver_ = std::move(client_receiver);
    has_seen_connection_establishment_ = true;
    receiver_.reset();
    selected_application_protocol_ = selected_application_protocol;
    max_datagram_size_ = max_datagram_size;
    response_headers_ = response_headers;
    std::move(callback_).Run();
  }

  void OnHandshakeFailed(
      const std::optional<net::WebTransportError>& error) override {
    has_seen_handshake_failure_ = true;
    handshake_error_ = error;
    receiver_.reset();
    std::move(callback_).Run();
  }

  void OnMojoConnectionError() {
    has_seen_handshake_failure_ = true;
    std::move(callback_).Run();
  }

  void CloseReceiver() { receiver_.reset(); }

  mojo::PendingRemote<mojom::WebTransport> PassTransport() {
    return std::move(transport_);
  }
  mojo::PendingReceiver<mojom::WebTransportClient> PassClientReceiver() {
    return std::move(client_receiver_);
  }
  bool has_seen_connection_establishment() const {
    return has_seen_connection_establishment_;
  }
  bool has_seen_handshake_failure() const {
    return has_seen_handshake_failure_;
  }
  bool has_seen_mojo_connection_error() const {
    return has_seen_mojo_connection_error_;
  }
  std::optional<net::WebTransportError> handshake_error() const {
    return handshake_error_;
  }
  std::optional<std::string> selected_application_protocol() const {
    return selected_application_protocol_;
  }
  std::optional<uint32_t> max_datagram_size() const {
    return max_datagram_size_;
  }
  const scoped_refptr<net::HttpResponseHeaders>& response_headers() const {
    return response_headers_;
  }

 private:
  mojo::Receiver<mojom::WebTransportHandshakeClient> receiver_;

  mojo::PendingRemote<mojom::WebTransport> transport_;
  mojo::PendingReceiver<mojom::WebTransportClient> client_receiver_;
  base::OnceClosure callback_;
  bool has_seen_connection_establishment_ = false;
  bool has_seen_handshake_failure_ = false;
  bool has_seen_mojo_connection_error_ = false;
  std::optional<net::WebTransportError> handshake_error_;
  std::optional<std::string> selected_application_protocol_;
  std::optional<uint32_t> max_datagram_size_;
  scoped_refptr<net::HttpResponseHeaders> response_headers_;
};

class TestClient final : public mojom::WebTransportClient {
 public:
  explicit TestClient(
      mojo::PendingReceiver<mojom::WebTransportClient> pending_receiver)
      : receiver_(this, std::move(pending_receiver)) {
    receiver_.set_disconnect_handler(base::BindOnce(
        &TestClient::OnMojoConnectionError, base::Unretained(this)));
  }

  // mojom::WebTransportClient implementation.
  void OnDatagramReceived(base::span<const uint8_t> data) override {
    received_datagrams_.emplace_back(data.begin(), data.end());
  }
  void OnIncomingStreamClosed(uint32_t stream_id,
                              bool fin_received,
                              uint64_t bytes_received) override {
    closed_incoming_streams_.insert(std::make_pair(stream_id, fin_received));
    final_bytes_received_.insert(std::make_pair(stream_id, bytes_received));
    if (quit_closure_for_incoming_stream_closure_) {
      std::move(quit_closure_for_incoming_stream_closure_).Run();
    }
  }
  void OnOutgoingStreamClosed(
      uint32_t stream_id,
      std::optional<net::WebTransportSendStreamStats> final_stats) override {
    closed_outgoing_streams_.insert(stream_id);
    final_send_stream_stats_.insert_or_assign(stream_id, final_stats);
    if (quit_closure_for_outgoing_stream_closure_) {
      std::move(quit_closure_for_outgoing_stream_closure_).Run();
    }
  }
  void OnOutgoingStreamStatsFinalized(
      uint32_t stream_id,
      std::optional<net::WebTransportSendStreamStats> final_stats) override {
    final_send_stream_stats_.insert_or_assign(stream_id, final_stats);
  }
  void OnReceivedResetStream(uint32_t stream_id, uint32_t, uint64_t) override {}
  void OnReceivedStopSending(
      uint32_t stream_id,
      uint32_t,
      std::optional<net::WebTransportSendStreamStats> final_stats) override {
    final_send_stream_stats_.insert_or_assign(stream_id, final_stats);
  }
  void OnDraining() override {
    has_seen_draining_ = true;
    if (quit_closure_for_draining_) {
      std::move(quit_closure_for_draining_).Run();
    }
  }
  void OnClosed(mojom::WebTransportCloseInfoPtr close_info,
                mojom::WebTransportStatsPtr final_stats) override {
    has_seen_closed_ = true;
  }

  void WaitUntilMojoConnectionError() {
    base::RunLoop run_loop;

    quit_closure_for_mojo_connection_error_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  void WaitUntilIncomingStreamIsClosed(uint32_t stream_id) {
    while (!stream_is_closed_as_incoming_stream(stream_id)) {
      base::RunLoop run_loop;

      quit_closure_for_incoming_stream_closure_ = run_loop.QuitClosure();
      run_loop.Run();
    }
  }

  void WaitUntilOutgoingStreamIsClosed(uint32_t stream_id) {
    while (!stream_is_closed_as_outgoing_stream(stream_id)) {
      base::RunLoop run_loop;

      quit_closure_for_outgoing_stream_closure_ = run_loop.QuitClosure();
      run_loop.Run();
    }
  }

  const std::vector<std::vector<uint8_t>>& received_datagrams() const {
    return received_datagrams_;
  }
  bool has_received_fin_for(uint32_t stream_id) {
    auto it = closed_incoming_streams_.find(stream_id);
    return it != closed_incoming_streams_.end() && it->second;
  }
  uint64_t final_bytes_received_for(uint32_t stream_id) {
    auto it = final_bytes_received_.find(stream_id);
    CHECK(it != final_bytes_received_.end());
    return it->second;
  }
  bool stream_is_closed_as_incoming_stream(uint32_t stream_id) {
    return closed_incoming_streams_.find(stream_id) !=
           closed_incoming_streams_.end();
  }
  bool stream_is_closed_as_outgoing_stream(uint32_t stream_id) {
    return closed_outgoing_streams_.find(stream_id) !=
           closed_outgoing_streams_.end();
  }
  const std::optional<net::WebTransportSendStreamStats>&
  final_send_stream_stats_for(uint32_t stream_id) const {
    return final_send_stream_stats_.at(stream_id);
  }
  bool has_final_send_stream_stats_for(uint32_t stream_id) const {
    return final_send_stream_stats_.contains(stream_id);
  }
  bool has_seen_mojo_connection_error() const {
    return has_seen_mojo_connection_error_;
  }
  bool has_seen_draining() const { return has_seen_draining_; }
  bool has_seen_closed() const { return has_seen_closed_; }

  void FlushForTesting() { receiver_.FlushForTesting(); }

  void WaitUntilDraining() {
    if (has_seen_draining_) {
      return;
    }
    base::RunLoop run_loop;
    quit_closure_for_draining_ = run_loop.QuitClosure();
    run_loop.Run();
  }

 private:
  void OnMojoConnectionError() {
    has_seen_mojo_connection_error_ = true;
    if (quit_closure_for_mojo_connection_error_) {
      std::move(quit_closure_for_mojo_connection_error_).Run();
    }
  }

  mojo::Receiver<mojom::WebTransportClient> receiver_;

  base::OnceClosure quit_closure_for_mojo_connection_error_;
  base::OnceClosure quit_closure_for_incoming_stream_closure_;
  base::OnceClosure quit_closure_for_outgoing_stream_closure_;
  base::OnceClosure quit_closure_for_draining_;

  std::vector<std::vector<uint8_t>> received_datagrams_;
  std::map<uint32_t, bool> closed_incoming_streams_;
  absl::flat_hash_map<uint32_t, uint64_t> final_bytes_received_;
  std::set<uint32_t> closed_outgoing_streams_;
  absl::flat_hash_map<uint32_t, std::optional<net::WebTransportSendStreamStats>>
      final_send_stream_stats_;
  bool has_seen_mojo_connection_error_ = false;
  bool has_seen_draining_ = false;
  bool has_seen_closed_ = false;
};

quic::ParsedQuicVersion GetTestVersion() {
  quic::ParsedQuicVersion version = quic::ParsedQuicVersion::RFCv1();
  quic::QuicEnableVersion(version);
  return version;
}

}  // namespace

class WebTransportTestPeer {
 public:
  static void SetDatagramBlocked(WebTransport* transport, bool blocked) {
    transport->datagram_blocked_ = blocked;
    if (!blocked) {
      transport->ScheduleDatagramPump();
    }
  }

  static size_t PendingDatagramCount(const WebTransport* transport) {
    return transport->pending_datagram_count_;
  }

  static size_t RegisteredDatagramWritableCount(const WebTransport* transport) {
    return transport->datagram_writables_.size();
  }

  static bool DatagramExpirationTimerIsRunning(const WebTransport* transport) {
    return transport->datagram_expiration_timer_.IsRunning();
  }

  static base::TimeDelta OutgoingDatagramExpirationDuration(
      const WebTransport* transport) {
    return transport->GetOutgoingDatagramExpirationDuration();
  }

  static void SetInFlightDatagramWritable(WebTransport* transport,
                                          size_t index) {
    transport->in_flight_datagram_writable_ =
        transport->datagram_writables_[index].get();
  }

  static void ClearInFlightDatagramWritable(WebTransport* transport) {
    transport->in_flight_datagram_writable_ = nullptr;
  }

  static void MovePendingDatagramToInFlight(WebTransport* transport,
                                            size_t index) {
    transport->MovePendingDatagramToInFlightForTesting(index);
  }

  static size_t MaxPendingDatagrams() {
    return WebTransport::kMaxPendingDatagrams;
  }

  static size_t MaxDatagramWritables() {
    return WebTransport::kMaxDatagramWritables;
  }

  static size_t MaxPendingDatagramBytes() {
    return WebTransport::kMaxPendingDatagramBytes;
  }

  // Expires the Datagram at the head of the writable at `index`, in creation
  // order.
  static void ExpireNextDatagram(WebTransport* transport, size_t index) {
    transport->ExpireNextDatagramForTesting(index);
  }

  static void ReceiveStopSending(WebTransport* transport,
                                 uint32_t stream_id,
                                 quic::WebTransportStreamError error) {
    quic::WebTransportSession* session = transport->transport_->session();
    CHECK(session);
    quic::WebTransportStream* stream = session->GetStreamById(stream_id);
    CHECK(stream);
    CHECK(stream->visitor());
    stream->visitor()->OnStopSendingReceived(error);
  }
};

namespace {

class WebTransportTest : public testing::TestWithParam<std::string_view> {
 public:
  WebTransportTest()
      : WebTransportTest(
            quic::test::crypto_test_utils::ProofSourceForTesting()) {}
  explicit WebTransportTest(std::unique_ptr<quic::ProofSource> proof_source)
      : version_(GetTestVersion()),
        origin_(url::Origin::Create(GURL("https://example.org/"))),
        task_environment_(base::test::TaskEnvironment::MainThreadType::IO),
        network_service_(NetworkService::CreateForTesting()),
        network_context_remote_(mojo::NullRemote()) {
    auto host_resolver = std::make_unique<net::MockHostResolver>();
    host_resolver->rules()->AddRule("test.example.com", "127.0.0.1");
    network_service_->set_host_resolver_factory_for_testing(
        std::make_unique<HostResolverFactory>(std::move(host_resolver)));
    network_context_ = NetworkContext::CreateForTesting(
        network_service_.get(),
        network_context_remote_.BindNewPipeAndPassReceiver(),
        CreateNetworkContextParams(),
        base::BindOnce([](net::URLRequestContextBuilder* builder) {
          auto cert_verifier = std::make_unique<net::MockCertVerifier>();
          cert_verifier->set_default_result(net::OK);
          builder->SetCertVerifier(std::move(cert_verifier));
        }));
    backend_.set_enable_webtransport(true);
    http_server_ = std::make_unique<net::QuicSimpleServer>(
        std::move(proof_source), quic::QuicConfig(),
        quic::QuicCryptoServerConfig::ConfigOptions(),
        quic::AllSupportedVersions(), &backend_);
    EXPECT_TRUE(http_server_->CreateUDPSocketAndListen(quic::QuicSocketAddress(
        quic::QuicSocketAddress(quiche::QuicheIpAddress::Any6(), /*port=*/0))));

    auto* quic_context =
        network_context_->url_request_context()->quic_context();
    quic_context->params()->supported_versions.push_back(version_);
    quic_context->params()->webtransport_developer_mode = true;
  }
  ~WebTransportTest() override = default;

  void CreateWebTransport(
      const GURL& url,
      const url::Origin& origin,
      const net::NetworkAnonymizationKey& key,
      std::vector<mojom::WebTransportCertificateFingerprintPtr> fingerprints,
      const std::vector<std::string>& application_protocols,
      mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client,
      mojo::PendingRemote<mojom::URLLoaderNetworkServiceObserver>
          url_loader_network_observer,
      mojom::ClientSecurityStatePtr client_security_state,
      std::optional<base::UnguessableToken> throttling_profile_id =
          std::nullopt) {
    network_context_->CreateWebTransport(
        url, origin, key, std::move(fingerprints), application_protocols,
        mojom::WebTransportCongestionControl::kDefault,
        /*anticipated_concurrent_incoming_unidirectional_streams=*/std::nullopt,
        /*anticipated_concurrent_incoming_bidirectional_streams=*/std::nullopt,
        /*additional_headers=*/{}, throttling_profile_id,
        std::move(handshake_client), std::move(url_loader_network_observer),
        std::move(client_security_state),
        network::GetTestNetworkRestrictionsId());
  }

  void CreateWebTransport(
      const GURL& url,
      const url::Origin& origin,
      const net::NetworkAnonymizationKey& key,
      std::vector<mojom::WebTransportCertificateFingerprintPtr> fingerprints,
      const std::vector<std::string>& application_protocols,
      mojo::PendingRemote<mojom::WebTransportHandshakeClient>
          handshake_client) {
    CreateWebTransport(url, origin, key, std::move(fingerprints),
                       application_protocols, std::move(handshake_client),
                       url_loader_network_observer_.Bind(),
                       mojom::ClientSecurityState::New());
  }

  void CreateWebTransport(
      const GURL& url,
      const url::Origin& origin,
      const net::NetworkAnonymizationKey& key,
      std::vector<mojom::WebTransportCertificateFingerprintPtr> fingerprints,
      mojo::PendingRemote<mojom::WebTransportHandshakeClient>
          handshake_client) {
    CreateWebTransport(url, origin, key, std::move(fingerprints), {},
                       std::move(handshake_client));
  }

  void CreateWebTransport(
      const GURL& url,
      const url::Origin& origin,
      mojo::PendingRemote<mojom::WebTransportHandshakeClient>
          handshake_client) {
    CreateWebTransport(url, origin, net::NetworkAnonymizationKey(), {},
                       std::move(handshake_client));
  }

  void CreateWebTransport(
      const GURL& url,
      const url::Origin& origin,
      mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client,
      const base::UnguessableToken& throttling_profile_id) {
    CreateWebTransport(
        url, origin, net::NetworkAnonymizationKey(), /*fingerprints=*/{},
        /*application_protocols=*/{}, std::move(handshake_client),
        url_loader_network_observer_.Bind(), mojom::ClientSecurityState::New(),
        throttling_profile_id);
  }

  void CreateWebTransport(
      const GURL& url,
      const url::Origin& origin,
      std::vector<mojom::WebTransportCertificateFingerprintPtr> fingerprints,
      mojo::PendingRemote<mojom::WebTransportHandshakeClient>
          handshake_client) {
    CreateWebTransport(url, origin, net::NetworkAnonymizationKey(),
                       std::move(fingerprints), std::move(handshake_client));
  }

  void CreateWebTransportWithHeaders(
      const GURL& url,
      const url::Origin& origin,
      std::vector<net::HttpRequestHeaders::HeaderKeyValuePair>
          additional_headers,
      mojo::PendingRemote<mojom::WebTransportHandshakeClient>
          handshake_client) {
    network_context_->CreateWebTransport(
        url, origin, net::NetworkAnonymizationKey(), /*fingerprints=*/{},
        /*application_protocols=*/{},
        mojom::WebTransportCongestionControl::kDefault,
        /*anticipated_concurrent_incoming_unidirectional_streams=*/std::nullopt,
        /*anticipated_concurrent_incoming_bidirectional_streams=*/std::nullopt,
        std::move(additional_headers), /*throttling_profile_id=*/std::nullopt,
        std::move(handshake_client), url_loader_network_observer_.Bind(),
        mojom::ClientSecurityState::New(),
        /*network_restrictions_id=*/network::GetTestNetworkRestrictionsId());
  }

  GURL GetURL(std::string_view suffix) {
    int port = http_server_->server_address().port();
    return GURL(base::StrCat(
        {"https://test.example.com:", base::NumberToString(port), suffix}));
  }

  const url::Origin& origin() const { return origin_; }
  const NetworkContext& network_context() const { return *network_context_; }
  NetworkContext& mutable_network_context() { return *network_context_; }
  net::RecordingNetLogObserver& net_log_observer() { return net_log_observer_; }

  void SendServerHttp3GoAway() {
    size_t session_count = 0;
    http_server_->dispatcher()->PerformActionOnActiveSessions(
        [&session_count](quic::QuicSession* session) {
          ++session_count;
          static_cast<quic::QuicSpdySession*>(session)->SendHttp3GoAway(
              quic::QUIC_PEER_GOING_AWAY, "test goaway");
        });
    ASSERT_EQ(session_count, 1u);
  }

  void RunPendingTasks() {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  void SetNetworkConditions(const base::UnguessableToken& profile_id,
                            bool offline,
                            std::string pattern = std::string()) {
    std::vector<mojom::MatchedNetworkConditionsPtr> conditions;
    conditions.push_back(mojom::MatchedNetworkConditions::New(
        std::move(pattern),
        mojom::NetworkConditions::New(
            offline, base::TimeDelta(), /*download_throughput=*/0,
            /*upload_throughput=*/0, /*packet_loss=*/0,
            /*packet_queue_length=*/0, /*packet_reordering=*/false,
            /*rule_id=*/std::nullopt)));
    network_context_->SetNetworkConditions(
        profile_id, base::UnguessableToken::Create(), std::move(conditions),
        /*block_p2p=*/false);
  }

  // Creates a Datagram writable on `transport_remote` and returns its bound
  // remote. Dropping the returned remote removes the writable from the
  // session.
  mojo::Remote<mojom::WebTransportDatagramWritable> CreateDatagramWritable(
      mojo::Remote<mojom::WebTransport>& transport_remote,
      std::optional<uint32_t> send_group_id,
      int64_t send_order) {
    mojo::Remote<mojom::WebTransportDatagramWritable> writable;
    transport_remote->CreateDatagramWritable(
        writable.BindNewPipeAndPassReceiver(),
        mojom::WebTransportStreamPriority::New(send_group_id, send_order));
    return writable;
  }

  bool WaitForDatagramRoundTrip(
      mojo::Remote<mojom::WebTransport>& transport_remote,
      TestClient& client) {
    std::set<std::vector<uint8_t>> sent_data;
    // Datagrams are not retransmitted, so retry until one is echoed.
    while (client.received_datagrams().empty()) {
      base::test::TestFuture<bool> send_future;
      std::vector<uint8_t> data = base::RandBytesAsVector(4);
      transport_remote->SendDatagram(base::span(data),
                                     send_future.GetCallback());
      const bool sent = send_future.Get();
      if (sent_data.empty() && !sent) {
        return false;
      }
      sent_data.insert(std::move(data));
    }
    return sent_data.contains(client.received_datagrams()[0]);
  }

 private:
  quic::test::QuicFlagSaver flags_;  // Save/restore all QUIC flag values.
  quic::ParsedQuicVersion version_;
  const url::Origin origin_;
  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<NetworkService> network_service_;
  mojo::Remote<mojom::NetworkContext> network_context_remote_;

  net::RecordingNetLogObserver net_log_observer_;

  std::unique_ptr<NetworkContext> network_context_;

  quic::test::QuicTestBackend backend_;
  std::unique_ptr<net::QuicSimpleServer> http_server_;

  TestURLLoaderNetworkObserver url_loader_network_observer_;
};

TEST_F(WebTransportTest, ConnectSuccessfully) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"), origin(), std::move(handshake_client));

  run_loop_for_handshake.Run();

  EXPECT_TRUE(test_handshake_client.has_seen_connection_establishment());
  EXPECT_FALSE(test_handshake_client.has_seen_handshake_failure());
  EXPECT_FALSE(test_handshake_client.has_seen_mojo_connection_error());
  EXPECT_EQ(test_handshake_client.selected_application_protocol(),
            std::nullopt);
  ASSERT_TRUE(test_handshake_client.max_datagram_size().has_value());
  EXPECT_GT(*test_handshake_client.max_datagram_size(), 0u);
  EXPECT_EQ(1u, network_context().NumOpenWebTransports());
}

TEST_F(WebTransportTest, OfflineNetworkConditionsRejectNewConnection) {
  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  SetNetworkConditions(profile_id, /*offline=*/true);

  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"), origin(), std::move(handshake_client),
                     profile_id);
  run_loop_for_handshake.Run();

  EXPECT_FALSE(test_handshake_client.has_seen_connection_establishment());
  EXPECT_TRUE(test_handshake_client.has_seen_handshake_failure());
  ASSERT_TRUE(test_handshake_client.handshake_error());
  EXPECT_EQ(net::ERR_INTERNET_DISCONNECTED,
            test_handshake_client.handshake_error()->net_error);
  EXPECT_EQ(0u, network_context().NumOpenWebTransports());
}

TEST_F(WebTransportTest, OfflineNetworkConditionsFailPendingHandshake) {
  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"), origin(), std::move(handshake_client),
                     profile_id);

  // Do not pump the event loop before applying the condition. This keeps the
  // transport in its opening handshake and exercises the dedicated failure
  // path rather than the established-session path.
  ASSERT_EQ(1u, network_context().NumOpenWebTransports());
  SetNetworkConditions(profile_id, /*offline=*/true);
  run_loop_for_handshake.Run();

  EXPECT_FALSE(test_handshake_client.has_seen_connection_establishment());
  EXPECT_TRUE(test_handshake_client.has_seen_handshake_failure());
  ASSERT_TRUE(test_handshake_client.handshake_error());
  EXPECT_EQ(net::ERR_INTERNET_DISCONNECTED,
            test_handshake_client.handshake_error()->net_error);
  EXPECT_EQ(0u, network_context().NumOpenWebTransports());
}

TEST_F(WebTransportTest, OfflineNetworkConditionsFailEstablishedConnection) {
  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"), origin(), std::move(handshake_client),
                     profile_id);
  run_loop_for_handshake.Run();
  ASSERT_TRUE(test_handshake_client.has_seen_connection_establishment());

  mojo::Remote<mojom::WebTransport> transport(
      test_handshake_client.PassTransport());
  TestClient client(test_handshake_client.PassClientReceiver());
  SetNetworkConditions(profile_id, /*offline=*/true);
  if (!client.has_seen_mojo_connection_error()) {
    client.WaitUntilMojoConnectionError();
  }
  RunPendingTasks();

  EXPECT_TRUE(client.has_seen_mojo_connection_error());
  EXPECT_FALSE(client.has_seen_closed());
  EXPECT_EQ(0u, network_context().NumOpenWebTransports());
}

TEST_F(WebTransportTest, OfflineNetworkConditionsKeepOtherProfileConnection) {
  const base::UnguessableToken connection_profile_id =
      base::UnguessableToken::Create();
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"), origin(), std::move(handshake_client),
                     connection_profile_id);
  run_loop_for_handshake.Run();
  ASSERT_TRUE(test_handshake_client.has_seen_connection_establishment());

  mojo::Remote<mojom::WebTransport> transport(
      test_handshake_client.PassTransport());
  TestClient client(test_handshake_client.PassClientReceiver());
  SetNetworkConditions(base::UnguessableToken::Create(), /*offline=*/true);
  RunPendingTasks();

  EXPECT_FALSE(client.has_seen_mojo_connection_error());
  EXPECT_EQ(1u, network_context().NumOpenWebTransports());
  transport.reset();
  RunPendingTasks();
  EXPECT_EQ(0u, network_context().NumOpenWebTransports());
}

TEST_F(WebTransportTest, OfflineNetworkConditionsKeepNonMatchingConnection) {
  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"), origin(), std::move(handshake_client),
                     profile_id);
  run_loop_for_handshake.Run();
  ASSERT_TRUE(test_handshake_client.has_seen_connection_establishment());

  mojo::Remote<mojom::WebTransport> transport(
      test_handshake_client.PassTransport());
  TestClient client(test_handshake_client.PassClientReceiver());
  SetNetworkConditions(profile_id, /*offline=*/true, "https://other.example/*");
  RunPendingTasks();

  EXPECT_FALSE(client.has_seen_mojo_connection_error());
  EXPECT_EQ(1u, network_context().NumOpenWebTransports());
  transport.reset();
  RunPendingTasks();
  EXPECT_EQ(0u, network_context().NumOpenWebTransports());
}

TEST_F(WebTransportTest, ConnectWithCustomProtocol) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/selected-subprotocol"), origin(),
                     net::NetworkAnonymizationKey(), {},
                     {"first", "second", "third"}, std::move(handshake_client));

  run_loop_for_handshake.Run();

  EXPECT_TRUE(test_handshake_client.has_seen_connection_establishment());
  EXPECT_FALSE(test_handshake_client.has_seen_handshake_failure());
  EXPECT_FALSE(test_handshake_client.has_seen_mojo_connection_error());
  EXPECT_EQ(test_handshake_client.selected_application_protocol(), "first");
  EXPECT_EQ(1u, network_context().NumOpenWebTransports());
}

TEST_F(WebTransportTest, ConnectHandles404) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/does_not_exist"), origin(),
                     std::move(handshake_client));

  run_loop_for_handshake.Run();

  EXPECT_FALSE(test_handshake_client.has_seen_connection_establishment());
  EXPECT_TRUE(test_handshake_client.has_seen_handshake_failure());
  EXPECT_FALSE(test_handshake_client.has_seen_mojo_connection_error());

  EXPECT_EQ(0u, network_context().NumOpenWebTransports());
}

TEST_F(WebTransportTest, ConnectToBannedPort) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GURL("https://test.example.com:5060/echo"), origin(),
                     std::move(handshake_client));

  run_loop_for_handshake.Run();

  EXPECT_FALSE(test_handshake_client.has_seen_connection_establishment());
  EXPECT_TRUE(test_handshake_client.has_seen_handshake_failure());
  EXPECT_FALSE(test_handshake_client.has_seen_mojo_connection_error());

  EXPECT_EQ(0u, network_context().NumOpenWebTransports());

  ASSERT_TRUE(test_handshake_client.handshake_error().has_value());
  EXPECT_EQ(test_handshake_client.handshake_error()->net_error,
            net::ERR_UNSAFE_PORT);
}

class LNAPermissionURLLoaderNetworkObserver
    : public TestURLLoaderNetworkObserver {
 public:
  void OnLocalNetworkAccessPermissionRequired(
      mojom::TransportType type,
      network::mojom::IPAddressSpace ip_address_space,
      OnLocalNetworkAccessPermissionRequiredCallback callback) override {
    std::move(callback).Run(lna_permission_granted
                                ? mojom::LocalNetworkAccessResult::kGranted
                                : mojom::LocalNetworkAccessResult::kDenied);
  }

  bool lna_permission_granted = false;
};

TEST_F(WebTransportTest, ConnectLNAPermissionDenied) {
  base::test::ScopedFeatureList scoped_features(
      features::kLocalNetworkAccessChecksWebTransport);
  LNAPermissionURLLoaderNetworkObserver url_loader_network_observer;

  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(
      GetURL("/echo"), origin(), net::NetworkAnonymizationKey(),
      /*fingerprints=*/{},
      /*application_protocols=*/{}, std::move(handshake_client),
      url_loader_network_observer.Bind(),
      ClientSecurityStateBuilder()
          .WithIsSecureContext(true)
          .WithLocalNetworkAccessRequestPolicy(
              mojom::LocalNetworkAccessRequestPolicy::kPermissionBlock)
          .WithIPAddressSpace(mojom::IPAddressSpace::kPublic)
          .Build());

  run_loop_for_handshake.Run();

  EXPECT_FALSE(test_handshake_client.has_seen_connection_establishment());
  EXPECT_TRUE(test_handshake_client.has_seen_handshake_failure());
  EXPECT_FALSE(test_handshake_client.has_seen_mojo_connection_error());

  EXPECT_EQ(0u, network_context().NumOpenWebTransports());

  ASSERT_TRUE(test_handshake_client.handshake_error().has_value());
  EXPECT_EQ(test_handshake_client.handshake_error()->net_error,
            net::ERR_BLOCKED_BY_LOCAL_NETWORK_ACCESS_CHECKS);

  std::vector<net::NetLogEntry> entries = net_log_observer().GetEntriesWithType(
      net::NetLogEventType::LOCAL_NETWORK_ACCESS_PERMISSION_REQUESTED);
  ASSERT_THAT(entries, SizeIs(1));
  const base::DictValue& params = entries[0].params;
  EXPECT_THAT(params.FindString("address_space"), Pointee(Eq("loopback")));
  EXPECT_THAT(params.FindString("transport_type"), Pointee(Eq("direct")));
  EXPECT_THAT(params.FindString("result"), Pointee(Eq("denied")));
}

TEST_F(WebTransportTest, ConnectLNAPermissionGranted) {
  base::test::ScopedFeatureList scoped_features(
      features::kLocalNetworkAccessChecksWebTransport);

  LNAPermissionURLLoaderNetworkObserver url_loader_network_observer;
  url_loader_network_observer.lna_permission_granted = true;

  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(
      GetURL("/echo"), origin(), net::NetworkAnonymizationKey(),
      /*fingerprints=*/{},
      /*application_protocols=*/{}, std::move(handshake_client),
      url_loader_network_observer.Bind(),
      ClientSecurityStateBuilder()
          .WithIsSecureContext(true)
          .WithLocalNetworkAccessRequestPolicy(
              mojom::LocalNetworkAccessRequestPolicy::kPermissionBlock)
          .WithIPAddressSpace(mojom::IPAddressSpace::kPublic)
          .Build());

  run_loop_for_handshake.Run();

  EXPECT_TRUE(test_handshake_client.has_seen_connection_establishment());
  EXPECT_FALSE(test_handshake_client.has_seen_handshake_failure());
  EXPECT_FALSE(test_handshake_client.has_seen_mojo_connection_error());
  EXPECT_EQ(test_handshake_client.selected_application_protocol(),
            std::nullopt);
  EXPECT_EQ(1u, network_context().NumOpenWebTransports());

  std::vector<net::NetLogEntry> entries = net_log_observer().GetEntriesWithType(
      net::NetLogEventType::LOCAL_NETWORK_ACCESS_PERMISSION_REQUESTED);
  ASSERT_THAT(entries, SizeIs(1));
  const base::DictValue& params = entries[0].params;
  EXPECT_THAT(params.FindString("address_space"), Pointee(Eq("loopback")));
  EXPECT_THAT(params.FindString("transport_type"), Pointee(Eq("direct")));
  EXPECT_THAT(params.FindString("result"), Pointee(Eq("granted")));
}

TEST_F(WebTransportTest, SendDatagram) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"),
                     url::Origin::Create(GURL("https://example.org/")),
                     std::move(handshake_client));

  run_loop_for_handshake.Run();
  mojo::Remote<mojom::WebTransport> transport_remote(
      test_handshake_client.PassTransport());
  TestClient client(test_handshake_client.PassClientReceiver());

  ASSERT_TRUE(WaitForDatagramRoundTrip(transport_remote, client));
}

TEST_F(WebTransportTest, SendDatagramsInPriorityOrder) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"),
                     url::Origin::Create(GURL("https://example.org/")),
                     std::move(handshake_client));

  run_loop_for_handshake.Run();
  mojo::Remote<mojom::WebTransport> transport_remote(
      test_handshake_client.PassTransport());
  TestClient client(test_handshake_client.PassClientReceiver());
  WebTransport* const transport =
      mutable_network_context().GetWebTransportForTesting();

  constexpr uint32_t kSendGroupId = 1;
  mojo::Remote<mojom::WebTransportDatagramWritable> low_priority_writable =
      CreateDatagramWritable(transport_remote, kSendGroupId, /*send_order=*/0);
  mojo::Remote<mojom::WebTransportDatagramWritable> high_priority_writable =
      CreateDatagramWritable(transport_remote, kSendGroupId, /*send_order=*/10);
  transport_remote->SetOutgoingDatagramExpirationDuration(base::Minutes(1));
  transport_remote.FlushForTesting();
  // Queue both Datagrams before the scheduler runs; the writables have
  // independent pipes, so their order in the queue is not otherwise
  // guaranteed.
  WebTransportTestPeer::SetDatagramBlocked(transport, true);

  std::vector<std::string_view> completion_order;
  base::RunLoop run_loop_for_datagrams;
  base::RepeatingClosure completion_barrier =
      base::BarrierClosure(2, run_loop_for_datagrams.QuitClosure());
  const std::array<uint8_t, 1> low_priority_data = {1};
  const std::array<uint8_t, 1> high_priority_data = {2};
  low_priority_writable->SendDatagram(
      low_priority_data, base::BindLambdaForTesting([&](bool result) {
        EXPECT_TRUE(result);
        completion_order.push_back("low");
        completion_barrier.Run();
      }));
  high_priority_writable->SendDatagram(
      high_priority_data, base::BindLambdaForTesting([&](bool result) {
        EXPECT_TRUE(result);
        completion_order.push_back("high");
        completion_barrier.Run();
      }));
  low_priority_writable.FlushForTesting();
  high_priority_writable.FlushForTesting();
  WebTransportTestPeer::SetDatagramBlocked(transport, false);

  run_loop_for_datagrams.Run();
  EXPECT_THAT(completion_order, ElementsAre("high", "low"));
}

TEST_F(WebTransportTest, SendDatagramsRoundRobin) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"), origin(), std::move(handshake_client));
  run_loop_for_handshake.Run();

  mojo::Remote<mojom::WebTransport> transport_remote(
      test_handshake_client.PassTransport());
  TestClient client(test_handshake_client.PassClientReceiver());
  WebTransport* const transport =
      mutable_network_context().GetWebTransportForTesting();

  // Two writables in each of two send groups. The labels match the creation
  // order, which breaks scheduling ties.
  std::vector<mojo::Remote<mojom::WebTransportDatagramWritable>> writables;
  for (uint32_t send_group_id : {1u, 1u, 2u, 2u}) {
    writables.push_back(CreateDatagramWritable(transport_remote, send_group_id,
                                               /*send_order=*/0));
  }
  transport_remote->SetOutgoingDatagramExpirationDuration(base::Minutes(1));
  transport_remote.FlushForTesting();
  WebTransportTestPeer::SetDatagramBlocked(transport, true);

  std::vector<int> completion_order;
  base::RunLoop run_loop_for_datagrams;
  base::RepeatingClosure completion_barrier =
      base::BarrierClosure(8, run_loop_for_datagrams.QuitClosure());
  for (int label = 1; label <= 4; ++label) {
    for (uint8_t value = 0; value < 2; ++value) {
      writables[label - 1]->SendDatagram(
          std::array<uint8_t, 1>{value},
          base::BindLambdaForTesting([&, label](bool result) {
            EXPECT_TRUE(result);
            completion_order.push_back(label);
            completion_barrier.Run();
          }));
    }
    writables[label - 1].FlushForTesting();
  }
  WebTransportTestPeer::SetDatagramBlocked(transport, false);

  run_loop_for_datagrams.Run();
  EXPECT_THAT(completion_order, ElementsAre(1, 3, 2, 4, 1, 3, 2, 4));
}

TEST_F(WebTransportTest, ReprioritizeQueuedDatagramWritable) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"),
                     url::Origin::Create(GURL("https://example.org/")),
                     std::move(handshake_client));

  run_loop_for_handshake.Run();
  mojo::Remote<mojom::WebTransport> transport_remote(
      test_handshake_client.PassTransport());
  TestClient client(test_handshake_client.PassClientReceiver());
  WebTransport* const transport =
      mutable_network_context().GetWebTransportForTesting();

  constexpr uint32_t kSendGroupId = 1;
  mojo::Remote<mojom::WebTransportDatagramWritable> reprioritized_writable =
      CreateDatagramWritable(transport_remote, kSendGroupId, /*send_order=*/0);
  mojo::Remote<mojom::WebTransportDatagramWritable>
      initially_higher_priority_writable = CreateDatagramWritable(
          transport_remote, kSendGroupId, /*send_order=*/10);
  transport_remote->SetOutgoingDatagramExpirationDuration(base::Minutes(1));
  transport_remote.FlushForTesting();
  WebTransportTestPeer::SetDatagramBlocked(transport, true);

  std::vector<std::string_view> completion_order;
  base::RunLoop run_loop_for_datagrams;
  base::RepeatingClosure completion_barrier =
      base::BarrierClosure(2, run_loop_for_datagrams.QuitClosure());
  const std::array<uint8_t, 1> reprioritized_data = {1};
  const std::array<uint8_t, 1> initially_higher_priority_data = {2};
  reprioritized_writable->SendDatagram(
      reprioritized_data, base::BindLambdaForTesting([&](bool result) {
        EXPECT_TRUE(result);
        completion_order.push_back("reprioritized");
        completion_barrier.Run();
      }));
  initially_higher_priority_writable->SendDatagram(
      initially_higher_priority_data,
      base::BindLambdaForTesting([&](bool result) {
        EXPECT_TRUE(result);
        completion_order.push_back("initially higher priority");
        completion_barrier.Run();
      }));
  reprioritized_writable->SetPriority(
      mojom::WebTransportStreamPriority::New(kSendGroupId, 20));
  reprioritized_writable.FlushForTesting();
  initially_higher_priority_writable.FlushForTesting();
  WebTransportTestPeer::SetDatagramBlocked(transport, false);

  run_loop_for_datagrams.Run();
  EXPECT_THAT(completion_order,
              ElementsAre("reprioritized", "initially higher priority"));
}

TEST_F(WebTransportTest, ReassignQueuedDatagramWritableToSendGroup) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"), origin(), std::move(handshake_client));
  run_loop_for_handshake.Run();

  mojo::Remote<mojom::WebTransport> transport_remote(
      test_handshake_client.PassTransport());
  TestClient client(test_handshake_client.PassClientReceiver());
  WebTransport* const transport =
      mutable_network_context().GetWebTransportForTesting();

  mojo::Remote<mojom::WebTransportDatagramWritable> writable =
      CreateDatagramWritable(transport_remote, /*send_group_id=*/1,
                             /*send_order=*/0);
  transport_remote->SetOutgoingDatagramExpirationDuration(base::Minutes(1));
  transport_remote.FlushForTesting();
  WebTransportTestPeer::SetDatagramBlocked(transport, true);

  base::test::TestFuture<bool> send_future;
  const std::array<uint8_t, 1> data = {1};
  writable->SendDatagram(data, send_future.GetCallback());
  writable->SetPriority(mojom::WebTransportStreamPriority::New(2, 0));
  writable.FlushForTesting();

  EXPECT_FALSE(send_future.IsReady());
  EXPECT_EQ(1u, WebTransportTestPeer::PendingDatagramCount(transport));

  WebTransportTestPeer::SetDatagramBlocked(transport, false);
  EXPECT_TRUE(send_future.Get());
}

TEST_F(WebTransportTest, DatagramWritableExpirationUpdatesStats) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"), origin(), std::move(handshake_client));
  run_loop_for_handshake.Run();

  mojo::Remote<mojom::WebTransport> transport_remote(
      test_handshake_client.PassTransport());
  TestClient client(test_handshake_client.PassClientReceiver());
  WebTransport* const transport =
      mutable_network_context().GetWebTransportForTesting();
  EXPECT_LT(WebTransportTestPeer::OutgoingDatagramExpirationDuration(transport),
            base::Seconds(1));

  mojo::Remote<mojom::WebTransportDatagramWritable> writable =
      CreateDatagramWritable(transport_remote, /*send_group_id=*/0,
                             /*send_order=*/0);
  transport_remote.FlushForTesting();
  WebTransportTestPeer::SetDatagramBlocked(transport, true);

  base::test::TestFuture<bool> send_future;
  const std::array<uint8_t, 1> data = {1};
  writable->SendDatagram(data, send_future.GetCallback());
  writable.FlushForTesting();
  EXPECT_FALSE(send_future.IsReady());
  EXPECT_EQ(1u, WebTransportTestPeer::PendingDatagramCount(transport));

  WebTransportTestPeer::ExpireNextDatagram(transport, /*index=*/0);
  EXPECT_FALSE(send_future.Get());
  EXPECT_EQ(0u, WebTransportTestPeer::PendingDatagramCount(transport));

  base::test::TestFuture<mojom::WebTransportStatsPtr> stats_future;
  transport_remote->GetStats(stats_future.GetCallback());
  mojom::WebTransportStatsPtr stats = stats_future.Take();
  ASSERT_FALSE(stats.is_null());
  EXPECT_EQ(1u, stats->datagrams_expired_outgoing);
}

TEST_F(WebTransportTest, DatagramWritableQueueLimit) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"), origin(), std::move(handshake_client));
  run_loop_for_handshake.Run();

  mojo::Remote<mojom::WebTransport> transport_remote(
      test_handshake_client.PassTransport());
  TestClient client(test_handshake_client.PassClientReceiver());
  WebTransport* const transport =
      mutable_network_context().GetWebTransportForTesting();

  const size_t max_pending_datagrams =
      WebTransportTestPeer::MaxPendingDatagrams();
  mojo::Remote<mojom::WebTransportDatagramWritable> writable =
      CreateDatagramWritable(transport_remote, /*send_group_id=*/0,
                             /*send_order=*/0);
  transport_remote->SetOutgoingDatagramExpirationDuration(base::Minutes(1));
  transport_remote.FlushForTesting();
  WebTransportTestPeer::SetDatagramBlocked(transport, true);

  for (size_t i = 0; i < max_pending_datagrams; ++i) {
    writable->SendDatagram({}, base::DoNothing());
  }

  base::test::TestFuture<bool> rejected_send_future;
  writable->SendDatagram({}, rejected_send_future.GetCallback());
  EXPECT_FALSE(rejected_send_future.Get());
  EXPECT_EQ(max_pending_datagrams,
            WebTransportTestPeer::PendingDatagramCount(transport));

  // Dropping the writable discards everything it has queued.
  writable.reset();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return WebTransportTestPeer::RegisteredDatagramWritableCount(transport) ==
           0u;
  }));
  EXPECT_EQ(0u, WebTransportTestPeer::PendingDatagramCount(transport));
  WebTransportTestPeer::SetDatagramBlocked(transport, false);
}

TEST_F(WebTransportTest, DatagramWritableByteLimit) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"), origin(), std::move(handshake_client));
  run_loop_for_handshake.Run();

  mojo::Remote<mojom::WebTransport> transport_remote(
      test_handshake_client.PassTransport());
  TestClient client(test_handshake_client.PassClientReceiver());
  WebTransport* const transport =
      mutable_network_context().GetWebTransportForTesting();

  mojo::Remote<mojom::WebTransportDatagramWritable> writable =
      CreateDatagramWritable(transport_remote, /*send_group_id=*/0,
                             /*send_order=*/0);
  transport_remote->SetOutgoingDatagramExpirationDuration(base::Minutes(1));
  transport_remote.FlushForTesting();
  WebTransportTestPeer::SetDatagramBlocked(transport, true);

  std::vector<uint8_t> maximum_data(
      WebTransportTestPeer::MaxPendingDatagramBytes());
  base::test::TestFuture<bool> maximum_send_future;
  writable->SendDatagram(maximum_data, maximum_send_future.GetCallback());

  const std::array<uint8_t, 1> extra_data = {1};
  base::test::TestFuture<bool> rejected_send_future;
  writable->SendDatagram(extra_data, rejected_send_future.GetCallback());

  EXPECT_FALSE(rejected_send_future.Get());
  EXPECT_FALSE(maximum_send_future.IsReady());
  EXPECT_EQ(1u, WebTransportTestPeer::PendingDatagramCount(transport));

  writable.reset();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return WebTransportTestPeer::RegisteredDatagramWritableCount(transport) ==
           0u;
  }));
  EXPECT_EQ(0u, WebTransportTestPeer::PendingDatagramCount(transport));
  WebTransportTestPeer::SetDatagramBlocked(transport, false);
}

TEST_F(WebTransportTest, DisconnectedDatagramWritableResumesBlockedPump) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"), origin(), std::move(handshake_client));
  run_loop_for_handshake.Run();

  mojo::Remote<mojom::WebTransport> transport_remote(
      test_handshake_client.PassTransport());
  TestClient client(test_handshake_client.PassClientReceiver());
  WebTransport* const transport =
      mutable_network_context().GetWebTransportForTesting();
  transport_remote->SetOutgoingDatagramExpirationDuration(base::Minutes(1));

  // A writable whose remote is retained until its Datagram completes drains,
  // which is how the renderer implements a graceful close.
  mojo::Remote<mojom::WebTransportDatagramWritable> retained_writable =
      CreateDatagramWritable(transport_remote, /*send_group_id=*/0,
                             /*send_order=*/0);
  transport_remote.FlushForTesting();
  WebTransportTestPeer::SetDatagramBlocked(transport, true);

  base::test::TestFuture<bool> retained_send_future;
  const std::array<uint8_t, 1> retained_data = {1};
  retained_writable->SendDatagram(retained_data,
                                  retained_send_future.GetCallback());
  retained_writable.FlushForTesting();
  EXPECT_FALSE(retained_send_future.IsReady());
  EXPECT_EQ(1u, WebTransportTestPeer::PendingDatagramCount(transport));

  WebTransportTestPeer::SetDatagramBlocked(transport, false);
  EXPECT_TRUE(retained_send_future.Get());
  EXPECT_EQ(0u, WebTransportTestPeer::PendingDatagramCount(transport));
  retained_writable.reset();

  // A writable whose remote is dropped while a Datagram is queued discards it
  // and stops being scheduled.
  mojo::Remote<mojom::WebTransportDatagramWritable> discarded_writable =
      CreateDatagramWritable(transport_remote, /*send_group_id=*/0,
                             /*send_order=*/0);
  transport_remote.FlushForTesting();
  WebTransportTestPeer::SetDatagramBlocked(transport, true);

  const std::array<uint8_t, 1> discarded_data = {2};
  discarded_writable->SendDatagram(discarded_data, base::DoNothing());
  discarded_writable.FlushForTesting();
  EXPECT_EQ(1u, WebTransportTestPeer::PendingDatagramCount(transport));

  discarded_writable.reset();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return WebTransportTestPeer::RegisteredDatagramWritableCount(transport) ==
           0u;
  }));
  EXPECT_EQ(0u, WebTransportTestPeer::PendingDatagramCount(transport));

  // The pump is not stuck: the legacy path still completes its callback.
  // Datagram delivery is unreliable, so the result itself may be false.
  WebTransportTestPeer::SetDatagramBlocked(transport, false);
  base::test::TestFuture<bool> legacy_send_future;
  transport_remote->SendDatagram(std::array<uint8_t, 1>{3},
                                 legacy_send_future.GetCallback());
  ASSERT_TRUE(legacy_send_future.Wait());
}

TEST_F(WebTransportTest,
       DisconnectedInFlightDatagramWritablePreservesCallbackOrder) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"), origin(), std::move(handshake_client));
  run_loop_for_handshake.Run();

  mojo::Remote<mojom::WebTransport> transport_remote(
      test_handshake_client.PassTransport());
  TestClient client(test_handshake_client.PassClientReceiver());
  WebTransport* const transport =
      mutable_network_context().GetWebTransportForTesting();

  mojo::Remote<mojom::WebTransportDatagramWritable> first_writable =
      CreateDatagramWritable(transport_remote, /*send_group_id=*/0,
                             /*send_order=*/0);
  mojo::Remote<mojom::WebTransportDatagramWritable> second_writable =
      CreateDatagramWritable(transport_remote, /*send_group_id=*/0,
                             /*send_order=*/0);
  transport_remote->SetOutgoingDatagramExpirationDuration(base::Minutes(1));
  transport_remote.FlushForTesting();
  WebTransportTestPeer::SetDatagramBlocked(transport, true);

  base::test::TestFuture<bool> first_send_future;
  base::test::TestFuture<bool> second_send_future;
  first_writable->SendDatagram(std::array<uint8_t, 1>{1},
                               first_send_future.GetCallback());
  second_writable->SendDatagram(std::array<uint8_t, 1>{2},
                                second_send_future.GetCallback());
  first_writable.FlushForTesting();
  second_writable.FlushForTesting();
  ASSERT_EQ(2u, WebTransportTestPeer::PendingDatagramCount(transport));

  WebTransportTestPeer::MovePendingDatagramToInFlight(transport, /*index=*/0);
  WebTransportTestPeer::MovePendingDatagramToInFlight(transport, /*index=*/1);
  first_writable.reset();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return WebTransportTestPeer::RegisteredDatagramWritableCount(transport) ==
           1u;
  }));

  transport->OnDatagramProcessed(quic::DATAGRAM_STATUS_SUCCESS);
  EXPECT_FALSE(second_send_future.IsReady());

  WebTransportTestPeer::SetInFlightDatagramWritable(transport, /*index=*/0);
  transport->OnDatagramProcessed(quic::DATAGRAM_STATUS_SUCCESS);
  EXPECT_TRUE(second_send_future.Get());
}

TEST_F(WebTransportTest, BlockedWritableDoesNotSpinExpirationTimer) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"), origin(), std::move(handshake_client));
  run_loop_for_handshake.Run();

  mojo::Remote<mojom::WebTransport> transport_remote(
      test_handshake_client.PassTransport());
  TestClient client(test_handshake_client.PassClientReceiver());
  WebTransport* const transport =
      mutable_network_context().GetWebTransportForTesting();

  mojo::Remote<mojom::WebTransportDatagramWritable> writable =
      CreateDatagramWritable(transport_remote, /*send_group_id=*/0,
                             /*send_order=*/0);
  transport_remote.FlushForTesting();
  WebTransportTestPeer::SetDatagramBlocked(transport, true);

  base::test::TestFuture<bool> send_future;
  const std::array<uint8_t, 1> data = {1};
  writable->SendDatagram(data, send_future.GetCallback());
  writable.FlushForTesting();
  WebTransportTestPeer::SetInFlightDatagramWritable(transport, /*index=*/0);

  WebTransportTestPeer::ExpireNextDatagram(transport, /*index=*/0);
  EXPECT_FALSE(send_future.IsReady());
  EXPECT_EQ(1u, WebTransportTestPeer::PendingDatagramCount(transport));
  EXPECT_FALSE(
      WebTransportTestPeer::DatagramExpirationTimerIsRunning(transport));

  WebTransportTestPeer::ClearInFlightDatagramWritable(transport);
  WebTransportTestPeer::ExpireNextDatagram(transport, /*index=*/0);
  EXPECT_FALSE(send_future.Get());
  EXPECT_EQ(0u, WebTransportTestPeer::PendingDatagramCount(transport));
}

TEST_F(WebTransportTest, DatagramWritableLimitClosesExcessWritables) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"), origin(), std::move(handshake_client));
  run_loop_for_handshake.Run();

  mojo::Remote<mojom::WebTransport> transport_remote(
      test_handshake_client.PassTransport());
  TestClient client(test_handshake_client.PassClientReceiver());
  WebTransport* const transport =
      mutable_network_context().GetWebTransportForTesting();

  const size_t max_writables = WebTransportTestPeer::MaxDatagramWritables();
  std::vector<mojo::Remote<mojom::WebTransportDatagramWritable>> writables;
  for (size_t i = 0; i < max_writables; ++i) {
    writables.push_back(CreateDatagramWritable(
        transport_remote, /*send_group_id=*/0, /*send_order=*/0));
  }
  transport_remote.FlushForTesting();
  EXPECT_EQ(max_writables,
            WebTransportTestPeer::RegisteredDatagramWritableCount(transport));

  mojo::test::BadMessageObserver bad_message_observer;
  mojo::Remote<mojom::WebTransportDatagramWritable> refused_writable =
      CreateDatagramWritable(transport_remote, /*send_group_id=*/0,
                             /*send_order=*/0);
  uint32_t disconnect_reason = 0;
  base::RunLoop disconnect_run_loop;
  refused_writable.set_disconnect_with_reason_handler(
      base::BindLambdaForTesting(
          [&](uint32_t custom_reason, const std::string&) {
            disconnect_reason = custom_reason;
            disconnect_run_loop.Quit();
          }));

  // Exceeding the limit closes the writable's pipe instead of killing the
  // renderer.
  disconnect_run_loop.Run();
  EXPECT_EQ(
      mojom::WebTransportDatagramWritable::kCreationRejectedDisconnectReason,
      disconnect_reason);
  EXPECT_EQ(max_writables,
            WebTransportTestPeer::RegisteredDatagramWritableCount(transport));
  EXPECT_FALSE(bad_message_observer.got_bad_message());
}

TEST_F(WebTransportTest, SessionCloseClosesDatagramWritables) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"), origin(), std::move(handshake_client));
  run_loop_for_handshake.Run();

  mojo::Remote<mojom::WebTransport> transport_remote(
      test_handshake_client.PassTransport());
  TestClient client(test_handshake_client.PassClientReceiver());
  WebTransport* const transport =
      mutable_network_context().GetWebTransportForTesting();

  mojo::Remote<mojom::WebTransportDatagramWritable> writable =
      CreateDatagramWritable(transport_remote, /*send_group_id=*/0,
                             /*send_order=*/0);
  uint32_t disconnect_reason = 0;
  base::RunLoop disconnect_run_loop;
  writable.set_disconnect_with_reason_handler(base::BindLambdaForTesting(
      [&](uint32_t custom_reason, const std::string&) {
        disconnect_reason = custom_reason;
        disconnect_run_loop.Quit();
      }));
  transport_remote->SetOutgoingDatagramExpirationDuration(base::Minutes(1));
  transport_remote.FlushForTesting();
  WebTransportTestPeer::SetDatagramBlocked(transport, true);

  const std::array<uint8_t, 1> data = {1};
  writable->SendDatagram(data, base::DoNothing());
  writable.FlushForTesting();
  EXPECT_EQ(1u, WebTransportTestPeer::PendingDatagramCount(transport));

  // Closing the session closes the writable's pipe and drops the Datagrams it
  // still has queued. `transport` is destroyed as part of the close, so it must
  // not be used below.
  transport_remote->Close(nullptr);
  disconnect_run_loop.Run();
  EXPECT_EQ(mojom::WebTransportDatagramWritable::kSessionClosedDisconnectReason,
            disconnect_reason);
}

TEST_F(WebTransportTest, ExportKeyingMaterial) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"),
                     url::Origin::Create(GURL("https://example.org/")),
                     std::move(handshake_client));
  run_loop_for_handshake.Run();

  ASSERT_TRUE(test_handshake_client.has_seen_connection_establishment());
  mojo::Remote<mojom::WebTransport> transport_remote(
      test_handshake_client.PassTransport());

  const auto export_keying_material = [&transport_remote](
                                          std::vector<uint8_t> label,
                                          std::vector<uint8_t> context,
                                          uint32_t output_length) {
    std::optional<std::vector<uint8_t>> result;
    base::RunLoop run_loop;
    WebTransportKeyingMaterialParams params{std::move(label),
                                            std::move(context), output_length};
    transport_remote->ExportKeyingMaterial(
        params,
        base::BindOnce(
            [](std::optional<std::vector<uint8_t>>* result,
               base::RunLoop* run_loop,
               const std::optional<std::vector<uint8_t>>& keying_material) {
              *result = keying_material;
              run_loop->Quit();
            },
            &result, &run_loop));
    run_loop.Run();
    return result;
  };

  auto result = export_keying_material(std::vector<uint8_t>{1, 2, 3},
                                       std::vector<uint8_t>{4, 5}, 32);
  ASSERT_TRUE(result);
  EXPECT_EQ(result->size(), 32u);
}

TEST_F(WebTransportTest, ExportKeyingMaterialRejectsInvalidParameters) {
  const auto expect_bad_message = [this](std::vector<uint8_t> label,
                                         std::vector<uint8_t> context,
                                         uint32_t output_length) {
    mojo::FakeMessageDispatchContext dispatch_context;
    mojo::test::BadMessageObserver bad_message_observer;
    base::RunLoop run_loop_for_handshake;
    mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
    TestHandshakeClient test_handshake_client(
        handshake_client.InitWithNewPipeAndPassReceiver(),
        run_loop_for_handshake.QuitClosure());

    CreateWebTransport(GetURL("/echo"),
                       url::Origin::Create(GURL("https://example.org/")),
                       std::move(handshake_client));
    run_loop_for_handshake.Run();

    ASSERT_TRUE(test_handshake_client.has_seen_connection_establishment());
    mojo::Remote<mojom::WebTransport> transport_remote(
        test_handshake_client.PassTransport());
    WebTransportKeyingMaterialParams params{std::move(label),
                                            std::move(context), output_length};
    transport_remote->ExportKeyingMaterial(params, base::DoNothing());
    EXPECT_FALSE(bad_message_observer.WaitForBadMessage().empty());
  };

  expect_bad_message(std::vector<uint8_t>{1}, std::vector<uint8_t>{2}, 0);
  expect_bad_message(
      std::vector<uint8_t>(mojom::kWebTransportExporterMaxInputLength + 1),
      std::vector<uint8_t>{2}, 1);
  expect_bad_message(
      std::vector<uint8_t>{1},
      std::vector<uint8_t>(mojom::kWebTransportExporterMaxInputLength + 1), 1);
  expect_bad_message(std::vector<uint8_t>{1}, std::vector<uint8_t>{2},
                     mojom::kWebTransportExporterMaxOutputLength + 1);
}

TEST_F(WebTransportTest, SendToolargeDatagram) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"),
                     url::Origin::Create(GURL("https://example.org/")),
                     std::move(handshake_client));

  run_loop_for_handshake.Run();

  base::RunLoop run_loop_for_datagram;
  bool result;
  // The actual upper limit for one datagram is platform specific, but
  // 786kb should be large enough for any platform.
  std::vector<uint8_t> data(786 * 1024, 99);
  mojo::Remote<mojom::WebTransport> transport_remote(
      test_handshake_client.PassTransport());

  transport_remote->SendDatagram(base::span(data),
                                 base::BindLambdaForTesting([&](bool r) {
                                   result = r;
                                   run_loop_for_datagram.Quit();
                                 }));
  run_loop_for_datagram.Run();
  EXPECT_FALSE(result);
}

TEST_F(WebTransportTest, EchoOnUnidirectionalStreams) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"),
                     url::Origin::Create(GURL("https://example.org/")),
                     std::move(handshake_client));

  run_loop_for_handshake.Run();

  ASSERT_TRUE(test_handshake_client.has_seen_connection_establishment());

  TestClient client(test_handshake_client.PassClientReceiver());
  mojo::Remote<mojom::WebTransport> transport_remote(
      test_handshake_client.PassTransport());

  mojo::ScopedDataPipeConsumerHandle readable_for_outgoing;
  mojo::ScopedDataPipeProducerHandle writable_for_outgoing;
  const MojoCreateDataPipeOptions options = {
      sizeof(options), MOJO_CREATE_DATA_PIPE_FLAG_NONE, 1, 4 * 1024};
  ASSERT_EQ(MOJO_RESULT_OK,
            mojo::CreateDataPipe(&options, writable_for_outgoing,
                                 readable_for_outgoing));
  size_t actually_written_bytes = 0;
  ASSERT_EQ(MOJO_RESULT_OK,
            writable_for_outgoing->WriteData(
                base::byte_span_from_cstring("hello"),
                MOJO_WRITE_DATA_FLAG_NONE, actually_written_bytes));

  base::RunLoop run_loop_for_stream_creation;
  uint32_t stream_id;
  bool stream_created;
  transport_remote->CreateStream(
      std::move(readable_for_outgoing),
      /*writable=*/{}, /*priority=*/nullptr,
      base::BindLambdaForTesting([&](bool b, uint32_t id) {
        stream_created = b;
        stream_id = id;
        run_loop_for_stream_creation.Quit();
      }));
  run_loop_for_stream_creation.Run();
  ASSERT_TRUE(stream_created);

  transport_remote->SendFin(stream_id);
  writable_for_outgoing.reset();

  client.WaitUntilOutgoingStreamIsClosed(stream_id);

  EXPECT_EQ(client.final_send_stream_stats_for(stream_id),
            (net::WebTransportSendStreamStats{.bytes_sent = 5,
                                              .bytes_acknowledged = 5}));
  EXPECT_FALSE(GetSendStreamStats(transport_remote, stream_id).has_value());

  mojo::ScopedDataPipeConsumerHandle readable_for_incoming;
  uint32_t incoming_stream_id = stream_id;
  base::RunLoop run_loop_for_incoming_stream;
  transport_remote->AcceptUnidirectionalStream(base::BindLambdaForTesting(
      [&](uint32_t id, mojo::ScopedDataPipeConsumerHandle readable) {
        incoming_stream_id = id;
        readable_for_incoming = std::move(readable);
        run_loop_for_incoming_stream.Quit();
      }));

  run_loop_for_incoming_stream.Run();
  ASSERT_TRUE(readable_for_incoming);
  EXPECT_NE(stream_id, incoming_stream_id);

  std::string echo_back = Read(std::move(readable_for_incoming));
  EXPECT_EQ("hello", echo_back);

  client.WaitUntilIncomingStreamIsClosed(incoming_stream_id);

  EXPECT_FALSE(client.has_received_fin_for(stream_id));
  EXPECT_TRUE(client.has_received_fin_for(incoming_stream_id));
  EXPECT_FALSE(client.has_seen_mojo_connection_error());

  std::vector<net::NetLogEntry> resets_sent =
      net_log_observer().GetEntriesWithType(
          net::NetLogEventType::QUIC_SESSION_RST_STREAM_FRAME_SENT);
  EXPECT_EQ(0u, resets_sent.size());
}

TEST_F(WebTransportTest, SendStreamStatsUnavailableAfterLocalAbort) {
  base::test::TestFuture<void> handshake_future;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      handshake_future.GetCallback());

  CreateWebTransport(GetURL("/echo"), origin(), std::move(handshake_client));

  ASSERT_TRUE(handshake_future.Wait());
  ASSERT_TRUE(test_handshake_client.has_seen_connection_establishment());

  TestClient client(test_handshake_client.PassClientReceiver());
  mojo::Remote<mojom::WebTransport> transport_remote(
      test_handshake_client.PassTransport());

  mojo::ScopedDataPipeConsumerHandle readable;
  mojo::ScopedDataPipeProducerHandle writable;
  ASSERT_EQ(MOJO_RESULT_OK,
            mojo::CreateDataPipe(/*options=*/nullptr, writable, readable));

  base::test::TestFuture<bool, uint32_t> stream_creation_future;
  transport_remote->CreateStream(std::move(readable), /*writable=*/{},
                                 /*priority=*/nullptr,
                                 stream_creation_future.GetCallback());
  auto [stream_created, stream_id] = stream_creation_future.Take();
  ASSERT_TRUE(stream_created);

  constexpr std::string_view kData = "hello";
  ASSERT_EQ(MOJO_RESULT_OK, writable->WriteAllData(base::as_byte_span(kData)));

  std::optional<net::WebTransportSendStreamStats> stats;
  ASSERT_TRUE(base::test::RunUntil([&] {
    stats = GetSendStreamStats(transport_remote, stream_id);
    return stats && stats->bytes_sent == kData.size() &&
           stats->bytes_acknowledged == kData.size();
  }));
  EXPECT_EQ(stats->bytes_sent, kData.size());
  EXPECT_EQ(stats->bytes_acknowledged, kData.size());

  base::test::TestFuture<std::optional<net::WebTransportSendStreamStats>>
      abort_future;
  transport_remote->AbortStream(stream_id, /*code=*/0,
                                abort_future.GetCallback());
  auto final_stats = abort_future.Take();
  ASSERT_TRUE(final_stats);
  EXPECT_EQ(final_stats->bytes_sent, kData.size());
  EXPECT_EQ(final_stats->bytes_acknowledged, kData.size());

  EXPECT_FALSE(GetSendStreamStats(transport_remote, stream_id).has_value());

  base::test::TestFuture<std::optional<net::WebTransportSendStreamStats>>
      second_abort_future;
  transport_remote->AbortStream(stream_id, /*code=*/0,
                                second_abort_future.GetCallback());
  EXPECT_FALSE(second_abort_future.Take().has_value());
}

TEST_F(WebTransportTest, StopSendingDeliversFinalSendStreamStats) {
  base::test::TestFuture<void> handshake_future;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      handshake_future.GetCallback());

  CreateWebTransport(GetURL("/echo"), origin(), std::move(handshake_client));
  ASSERT_TRUE(handshake_future.Wait());

  TestClient client(test_handshake_client.PassClientReceiver());
  mojo::Remote<mojom::WebTransport> transport_remote(
      test_handshake_client.PassTransport());

  mojo::ScopedDataPipeConsumerHandle readable;
  mojo::ScopedDataPipeProducerHandle writable;
  ASSERT_EQ(MOJO_RESULT_OK,
            mojo::CreateDataPipe(/*options=*/nullptr, writable, readable));

  base::test::TestFuture<bool, uint32_t> stream_creation_future;
  transport_remote->CreateStream(std::move(readable), /*writable=*/{},
                                 /*priority=*/nullptr,
                                 stream_creation_future.GetCallback());
  auto [stream_created, stream_id] = stream_creation_future.Take();
  ASSERT_TRUE(stream_created);

  constexpr std::string_view kData = "hello";
  ASSERT_EQ(MOJO_RESULT_OK, writable->WriteAllData(base::as_byte_span(kData)));
  ASSERT_TRUE(base::test::RunUntil([&] {
    auto stats = GetSendStreamStats(transport_remote, stream_id);
    return stats && stats->bytes_sent == kData.size() &&
           stats->bytes_acknowledged == kData.size();
  }));
  WebTransportTestPeer::ReceiveStopSending(
      mutable_network_context().GetWebTransportForTesting(), stream_id,
      /*error=*/0);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return client.has_final_send_stream_stats_for(stream_id); }));
  const auto& final_stats = client.final_send_stream_stats_for(stream_id);
  ASSERT_TRUE(final_stats);
  EXPECT_EQ(final_stats->bytes_sent, kData.size());
  EXPECT_EQ(final_stats->bytes_acknowledged, kData.size());
}

TEST_F(WebTransportTest, SetStreamPriority) {
  base::test::TestFuture<void> handshake_future;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      handshake_future.GetCallback());

  CreateWebTransport(GetURL("/echo"),
                     url::Origin::Create(GURL("https://example.org/")),
                     std::move(handshake_client));

  ASSERT_TRUE(handshake_future.Wait());
  ASSERT_TRUE(test_handshake_client.has_seen_connection_establishment());

  TestClient client(test_handshake_client.PassClientReceiver());
  mojo::Remote<mojom::WebTransport> transport_remote(
      test_handshake_client.PassTransport());

  mojo::ScopedDataPipeConsumerHandle readable_for_outgoing;
  mojo::ScopedDataPipeProducerHandle writable_for_outgoing;
  const MojoCreateDataPipeOptions options = {
      sizeof(options), MOJO_CREATE_DATA_PIPE_FLAG_NONE, 1, 4 * 1024};
  ASSERT_EQ(MOJO_RESULT_OK,
            mojo::CreateDataPipe(&options, writable_for_outgoing,
                                 readable_for_outgoing));
  size_t actually_written_bytes = 0;
  ASSERT_EQ(MOJO_RESULT_OK,
            writable_for_outgoing->WriteData(
                base::byte_span_from_cstring("hello"),
                MOJO_WRITE_DATA_FLAG_NONE, actually_written_bytes));

  base::test::TestFuture<bool, uint32_t> stream_creation_future;
  transport_remote->CreateStream(std::move(readable_for_outgoing),
                                 /*writable=*/{}, /*priority=*/nullptr,
                                 stream_creation_future.GetCallback());
  ASSERT_TRUE(stream_creation_future.Get<0>());
  const uint32_t stream_id = stream_creation_future.Get<1>();

  // Update the stream's priority after creation. This mirrors the JavaScript
  // WebTransportSendStream.sendGroup / sendOrder setters and must not disrupt
  // the stream.
  transport_remote->SetStreamPriority(
      stream_id, mojom::WebTransportStreamPriority::New(
                     /*send_group_id=*/std::make_optional<uint32_t>(3),
                     /*send_order=*/42));
  // Setting priority on an unknown stream id must be a harmless no-op.
  transport_remote->SetStreamPriority(
      stream_id + 1234,
      mojom::WebTransportStreamPriority::New(std::nullopt, 0));

  transport_remote->SendFin(stream_id);
  writable_for_outgoing.reset();

  client.WaitUntilOutgoingStreamIsClosed(stream_id);

  base::test::TestFuture<uint32_t, mojo::ScopedDataPipeConsumerHandle>
      incoming_stream_future;
  transport_remote->AcceptUnidirectionalStream(
      incoming_stream_future.GetCallback());
  auto [incoming_stream_id, readable_for_incoming] =
      incoming_stream_future.Take();
  ASSERT_TRUE(readable_for_incoming);

  // The stream is unaffected by the priority updates and still echoes.
  std::string echo_back = Read(std::move(readable_for_incoming));
  EXPECT_EQ("hello", echo_back);

  client.WaitUntilIncomingStreamIsClosed(incoming_stream_id);
  EXPECT_FALSE(client.has_seen_mojo_connection_error());
}

TEST_F(WebTransportTest, SessionDraining) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  // The "/session-close" endpoint sends a DRAIN_WEBTRANSPORT_SESSION capsule
  // when it receives the string "DRAIN" on a unidirectional stream.
  CreateWebTransport(GetURL("/session-close"), origin(),
                     std::move(handshake_client));

  run_loop_for_handshake.Run();
  ASSERT_TRUE(test_handshake_client.has_seen_connection_establishment());

  TestClient client(test_handshake_client.PassClientReceiver());
  mojo::Remote<mojom::WebTransport> transport_remote(
      test_handshake_client.PassTransport());

  mojo::ScopedDataPipeConsumerHandle readable_for_outgoing;
  mojo::ScopedDataPipeProducerHandle writable_for_outgoing;
  const MojoCreateDataPipeOptions options = {
      sizeof(options), MOJO_CREATE_DATA_PIPE_FLAG_NONE, 1, 4 * 1024};
  ASSERT_EQ(MOJO_RESULT_OK,
            mojo::CreateDataPipe(&options, writable_for_outgoing,
                                 readable_for_outgoing));
  size_t actually_written_bytes = 0;
  ASSERT_EQ(MOJO_RESULT_OK,
            writable_for_outgoing->WriteData(
                base::byte_span_from_cstring("DRAIN"),
                MOJO_WRITE_DATA_FLAG_NONE, actually_written_bytes));

  base::test::TestFuture<bool, uint32_t> stream_creation_future;
  transport_remote->CreateStream(std::move(readable_for_outgoing),
                                 /*writable=*/{}, /*priority=*/nullptr,
                                 stream_creation_future.GetCallback());
  ASSERT_TRUE(stream_creation_future.Get<0>());

  transport_remote->SendFin(stream_creation_future.Get<1>());
  writable_for_outgoing.reset();

  client.WaitUntilDraining();
  EXPECT_TRUE(client.has_seen_draining());
  EXPECT_FALSE(client.has_seen_closed());
  EXPECT_FALSE(client.has_seen_mojo_connection_error());
  EXPECT_EQ(1u, network_context().NumOpenWebTransports());

  // Verify stream creation remains functional after entering draining state.
  mojo::ScopedDataPipeConsumerHandle post_draining_readable;
  mojo::ScopedDataPipeProducerHandle post_draining_writable;
  ASSERT_EQ(MOJO_RESULT_OK,
            mojo::CreateDataPipe(&options, post_draining_writable,
                                 post_draining_readable));

  base::test::TestFuture<bool, uint32_t> post_draining_stream_creation_future;
  transport_remote->CreateStream(
      std::move(post_draining_readable),
      /*writable=*/{}, /*priority=*/nullptr,
      post_draining_stream_creation_future.GetCallback());
  EXPECT_TRUE(post_draining_stream_creation_future.Get<0>());
}

TEST_F(WebTransportTest, CreateBidirectionalStreamAfterHttp3GoAway) {
  base::test::TestFuture<void> handshake_future;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      handshake_future.GetCallback());

  CreateWebTransport(GetURL("/echo"), origin(), std::move(handshake_client));

  ASSERT_TRUE(handshake_future.Wait());
  ASSERT_TRUE(test_handshake_client.has_seen_connection_establishment());

  TestClient client(test_handshake_client.PassClientReceiver());
  mojo::Remote<mojom::WebTransport> transport_remote(
      test_handshake_client.PassTransport());

  // Verify bidirectional stream creation succeeds before GOAWAY.
  mojo::ScopedDataPipeConsumerHandle pre_goaway_readable_for_outgoing;
  mojo::ScopedDataPipeProducerHandle pre_goaway_writable_for_outgoing;
  mojo::ScopedDataPipeConsumerHandle pre_goaway_readable_for_incoming;
  mojo::ScopedDataPipeProducerHandle pre_goaway_writable_for_incoming;
  ASSERT_EQ(MOJO_RESULT_OK,
            mojo::CreateDataPipe(/*options=*/nullptr,
                                 pre_goaway_writable_for_outgoing,
                                 pre_goaway_readable_for_outgoing));
  ASSERT_EQ(MOJO_RESULT_OK,
            mojo::CreateDataPipe(/*options=*/nullptr,
                                 pre_goaway_writable_for_incoming,
                                 pre_goaway_readable_for_incoming));
  base::test::TestFuture<bool, uint32_t> pre_goaway_stream_future;
  transport_remote->CreateStream(std::move(pre_goaway_readable_for_outgoing),
                                 std::move(pre_goaway_writable_for_incoming),
                                 /*priority=*/nullptr,
                                 pre_goaway_stream_future.GetCallback());
  ASSERT_TRUE(pre_goaway_stream_future.Get<0>());

  // Have the server send an HTTP/3 GOAWAY frame while keeping the WebTransport
  // session open, and wait until the client processes it.
  ASSERT_NO_FATAL_FAILURE(SendServerHttp3GoAway());
  client.WaitUntilDraining();
  EXPECT_TRUE(client.has_seen_draining());
  EXPECT_FALSE(client.has_seen_closed());
  EXPECT_FALSE(client.has_seen_mojo_connection_error());

  // After an HTTP/3 GOAWAY, `CanOpenNextOutgoingBidirectionalStream()` can
  // still return true while `OpenOutgoingBidirectionalStream()` returns
  // nullptr. Verify `CreateStream()` fails cleanly rather than dereferencing
  // nullptr, both with default and explicit stream priority.
  for (bool with_priority : {false, true}) {
    SCOPED_TRACE(with_priority ? "with priority" : "default priority");
    mojo::ScopedDataPipeConsumerHandle readable_for_outgoing;
    mojo::ScopedDataPipeProducerHandle writable_for_outgoing;
    mojo::ScopedDataPipeConsumerHandle readable_for_incoming;
    mojo::ScopedDataPipeProducerHandle writable_for_incoming;
    ASSERT_EQ(MOJO_RESULT_OK,
              mojo::CreateDataPipe(/*options=*/nullptr, writable_for_outgoing,
                                   readable_for_outgoing));
    ASSERT_EQ(MOJO_RESULT_OK,
              mojo::CreateDataPipe(/*options=*/nullptr, writable_for_incoming,
                                   readable_for_incoming));

    mojom::WebTransportStreamPriorityPtr priority;
    if (with_priority) {
      priority = mojom::WebTransportStreamPriority::New(
          /*send_group_id=*/1u, /*send_order=*/10);
    }

    base::test::TestFuture<bool, uint32_t> stream_creation_future;
    transport_remote->CreateStream(
        std::move(readable_for_outgoing), std::move(writable_for_incoming),
        std::move(priority), stream_creation_future.GetCallback());
    auto [stream_created, stream_id] = stream_creation_future.Take();
    EXPECT_FALSE(stream_created);
    EXPECT_EQ(stream_id, 0u);
  }

  // Unidirectional stream creation should remain functional and the session
  // should still be alive without a Mojo disconnect.
  mojo::ScopedDataPipeConsumerHandle uni_readable;
  mojo::ScopedDataPipeProducerHandle uni_writable;
  ASSERT_EQ(MOJO_RESULT_OK, mojo::CreateDataPipe(/*options=*/nullptr,
                                                 uni_writable, uni_readable));
  base::test::TestFuture<bool, uint32_t> uni_stream_creation_future;
  transport_remote->CreateStream(std::move(uni_readable), /*writable=*/{},
                                 /*priority=*/nullptr,
                                 uni_stream_creation_future.GetCallback());
  EXPECT_TRUE(uni_stream_creation_future.Get<0>());
  EXPECT_FALSE(client.has_seen_mojo_connection_error());
  EXPECT_EQ(1u, network_context().NumOpenWebTransports());
}

TEST_F(WebTransportTest, PendingDrainingDispatchOnConnection) {
  base::test::TestFuture<void> handshake_future;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      handshake_future.GetCallback());

  CreateWebTransport(GetURL("/echo"), origin(), std::move(handshake_client));

  mutable_network_context().GetWebTransportForTesting()->OnDraining();

  ASSERT_TRUE(handshake_future.Wait());
  ASSERT_TRUE(test_handshake_client.has_seen_connection_establishment());

  TestClient client(test_handshake_client.PassClientReceiver());

  client.FlushForTesting();
  EXPECT_TRUE(client.has_seen_draining());
  EXPECT_FALSE(client.has_seen_closed());
  EXPECT_FALSE(client.has_seen_mojo_connection_error());
}

TEST_F(WebTransportTest, DeleteClientWithStreamsOpen) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"),
                     url::Origin::Create(GURL("https://example.org/")),
                     std::move(handshake_client));

  run_loop_for_handshake.Run();

  ASSERT_TRUE(test_handshake_client.has_seen_connection_establishment());

  TestClient client(test_handshake_client.PassClientReceiver());
  mojo::Remote<mojom::WebTransport> transport_remote(
      test_handshake_client.PassTransport());

  constexpr int kNumStreams = 10;
  auto writable_for_outgoing =
      std::make_unique<mojo::ScopedDataPipeProducerHandle[]>(kNumStreams);
  for (int i = 0; i < kNumStreams; i++) {
    const MojoCreateDataPipeOptions options = {
        sizeof(options), MOJO_CREATE_DATA_PIPE_FLAG_NONE, 1, 4 * 1024};
    mojo::ScopedDataPipeConsumerHandle readable_for_outgoing;
    ASSERT_EQ(
        MOJO_RESULT_OK,
        mojo::CreateDataPipe(&options, UNSAFE_TODO(writable_for_outgoing[i]),
                             readable_for_outgoing));
    base::RunLoop run_loop_for_stream_creation;
    bool stream_created;
    transport_remote->CreateStream(
        std::move(readable_for_outgoing),
        /*writable=*/{},
        /*priority=*/nullptr,
        base::BindLambdaForTesting([&](bool b, uint32_t /*id*/) {
          stream_created = b;
          run_loop_for_stream_creation.Quit();
        }));
    run_loop_for_stream_creation.Run();
    ASSERT_TRUE(stream_created);
  }

  // Keep the streams open so that they are closed via destructor.
}

// crbug.com/1129847: disabled because it is flaky.
TEST_F(WebTransportTest, DISABLED_EchoOnBidirectionalStream) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"),
                     url::Origin::Create(GURL("https://example.org/")),
                     std::move(handshake_client));

  run_loop_for_handshake.Run();

  ASSERT_TRUE(test_handshake_client.has_seen_connection_establishment());

  TestClient client(test_handshake_client.PassClientReceiver());
  mojo::Remote<mojom::WebTransport> transport_remote(
      test_handshake_client.PassTransport());

  mojo::ScopedDataPipeConsumerHandle readable_for_outgoing;
  mojo::ScopedDataPipeProducerHandle writable_for_outgoing;
  mojo::ScopedDataPipeConsumerHandle readable_for_incoming;
  mojo::ScopedDataPipeProducerHandle writable_for_incoming;
  const MojoCreateDataPipeOptions options = {
      sizeof(options), MOJO_CREATE_DATA_PIPE_FLAG_NONE, 1, 4 * 1024};
  ASSERT_EQ(MOJO_RESULT_OK,
            mojo::CreateDataPipe(&options, writable_for_outgoing,
                                 readable_for_outgoing));
  ASSERT_EQ(MOJO_RESULT_OK,
            mojo::CreateDataPipe(&options, writable_for_incoming,
                                 readable_for_incoming));
  size_t actually_written_bytes = 0;
  ASSERT_EQ(MOJO_RESULT_OK,
            writable_for_outgoing->WriteData(
                base::byte_span_from_cstring("hello"),
                MOJO_WRITE_DATA_FLAG_NONE, actually_written_bytes));

  base::RunLoop run_loop_for_stream_creation;
  uint32_t stream_id;
  bool stream_created;
  transport_remote->CreateStream(
      std::move(readable_for_outgoing), std::move(writable_for_incoming),
      /*priority=*/nullptr,
      base::BindLambdaForTesting([&](bool b, uint32_t id) {
        stream_created = b;
        stream_id = id;
        run_loop_for_stream_creation.Quit();
      }));
  run_loop_for_stream_creation.Run();
  ASSERT_TRUE(stream_created);

  // Signal the end-of-data.
  writable_for_outgoing.reset();
  transport_remote->SendFin(stream_id);

  std::string echo_back = Read(std::move(readable_for_incoming));
  EXPECT_EQ("hello", echo_back);

  client.WaitUntilIncomingStreamIsClosed(stream_id);
  EXPECT_FALSE(client.has_seen_mojo_connection_error());
  EXPECT_TRUE(client.has_received_fin_for(stream_id));
  EXPECT_TRUE(client.stream_is_closed_as_incoming_stream(stream_id));
}

TEST_F(WebTransportTest, Stats) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"), origin(), std::move(handshake_client));

  run_loop_for_handshake.Run();
  ASSERT_TRUE(test_handshake_client.has_seen_connection_establishment());

  TestClient client(test_handshake_client.PassClientReceiver());
  mojo::Remote<mojom::WebTransport> transport_remote(
      test_handshake_client.PassTransport());

  base::test::TestFuture<mojom::WebTransportStatsPtr> future;
  transport_remote->GetStats(future.GetCallback());
  mojom::WebTransportStatsPtr stats = future.Take();
  ASSERT_FALSE(stats.is_null());
  EXPECT_GT(stats->min_rtt, base::Microseconds(0));
  EXPECT_LT(stats->min_rtt, base::Seconds(5));
}

TEST_F(WebTransportTest, ReceiveStreamStats) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"),
                     url::Origin::Create(GURL("https://example.org/")),
                     std::move(handshake_client));

  run_loop_for_handshake.Run();
  ASSERT_TRUE(test_handshake_client.has_seen_connection_establishment());

  TestClient client(test_handshake_client.PassClientReceiver());
  mojo::Remote<mojom::WebTransport> transport_remote(
      test_handshake_client.PassTransport());

  ASSERT_TRUE(WaitForDatagramRoundTrip(transport_remote, client));

  auto [stream_id, readable_for_incoming, writable_for_outgoing] =
      AcceptBidirectionalStream(transport_remote);
  ASSERT_TRUE(readable_for_incoming);
  ASSERT_TRUE(writable_for_outgoing);

  constexpr std::string_view kLiveData = "hello";
  ASSERT_EQ(MOJO_RESULT_OK,
            writable_for_outgoing->WriteAllData(base::as_byte_span(kLiveData)));

  std::string echo_back(kLiveData.size(), '\0');
  size_t total_read_bytes = 0;
  MojoResult read_result = MOJO_RESULT_SHOULD_WAIT;
  ASSERT_TRUE(base::test::RunUntil([&] {
    size_t actually_read_bytes = 0;
    read_result = readable_for_incoming->ReadData(
        MOJO_READ_DATA_FLAG_NONE,
        base::as_writable_byte_span(echo_back).subspan(total_read_bytes),
        actually_read_bytes);
    if (read_result == MOJO_RESULT_OK) {
      total_read_bytes += actually_read_bytes;
      return total_read_bytes >= echo_back.size();
    }
    return read_result != MOJO_RESULT_SHOULD_WAIT;
  }));
  ASSERT_EQ(MOJO_RESULT_OK, read_result);
  EXPECT_EQ(kLiveData.size(), total_read_bytes);
  EXPECT_EQ(kLiveData, echo_back);

  base::test::TestFuture<mojom::WebTransportReceiveStreamStatsPtr> stats_future;
  transport_remote->GetReceiveStreamStats(stream_id,
                                          stats_future.GetCallback());
  auto stats = stats_future.Take();
  ASSERT_FALSE(stats.is_null());
  EXPECT_EQ(stats->bytes_received, kLiveData.size());

  constexpr std::string_view kFinalData = "world";
  ASSERT_EQ(MOJO_RESULT_OK, writable_for_outgoing->WriteAllData(
                                base::as_byte_span(kFinalData)));
  transport_remote->SendFin(stream_id);
  writable_for_outgoing.reset();
  EXPECT_EQ(Read(std::move(readable_for_incoming)), kFinalData);

  client.WaitUntilIncomingStreamIsClosed(stream_id);
  EXPECT_EQ(client.final_bytes_received_for(stream_id),
            kLiveData.size() + kFinalData.size());
}

TEST_F(WebTransportTest, ReceiveStreamStatsAfterDataPipeClosed) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"),
                     url::Origin::Create(GURL("https://example.org/")),
                     std::move(handshake_client));

  run_loop_for_handshake.Run();
  ASSERT_TRUE(test_handshake_client.has_seen_connection_establishment());

  TestClient client(test_handshake_client.PassClientReceiver());
  mojo::Remote<mojom::WebTransport> transport_remote(
      test_handshake_client.PassTransport());

  ASSERT_TRUE(WaitForDatagramRoundTrip(transport_remote, client));

  auto [stream_id, readable_for_incoming, writable_for_outgoing] =
      AcceptBidirectionalStream(transport_remote);
  ASSERT_TRUE(readable_for_incoming);
  ASSERT_TRUE(writable_for_outgoing);

  constexpr std::string_view kData = "hello";
  readable_for_incoming.reset();
  ASSERT_EQ(MOJO_RESULT_OK,
            writable_for_outgoing->WriteAllData(base::as_byte_span(kData)));

  transport_remote->SendFin(stream_id);
  writable_for_outgoing.reset();
  client.WaitUntilOutgoingStreamIsClosed(stream_id);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return mutable_network_context()
        .GetWebTransportForTesting()
        ->HasFinalReceiveStreamStatsForTesting(stream_id);
  }));

  base::test::TestFuture<mojom::WebTransportReceiveStreamStatsPtr> stats_future;
  transport_remote->GetReceiveStreamStats(stream_id,
                                          stats_future.GetCallback());
  auto stats = stats_future.Take();
  ASSERT_FALSE(stats.is_null());
  // Pipe closure races with delivery of the echo. The cancellation snapshot
  // includes the contiguous prefix received when closure is observed, but is
  // not required to include bytes that arrive afterward.
  EXPECT_GT(stats->bytes_received, 0u);
  EXPECT_LE(stats->bytes_received, kData.size());
}

// Test that Dispose() handles properly when transport exists but session is
// null. This validates the transport_->session() check in Dispose().
TEST_F(WebTransportTest, DisposeWithNullSession) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"), origin(), std::move(handshake_client));

  RunPendingTasks();

  // Close the handshake receiver immediately before session establishment.
  // This simulates scenarios like:
  // - Network context shutdown during early connection phase.
  // - Tab close before QUIC session is fully established.
  // - Process termination during handshake.
  test_handshake_client.CloseReceiver();

  // Should see no connection establishment due to early receiver closure.
  EXPECT_FALSE(test_handshake_client.has_seen_connection_establishment());

  // This is where Dispose() gets called with transport_ != null.
  RunPendingTasks();

  // Verify connection closed properly with clean shutdown.
  EXPECT_EQ(0u, network_context().NumOpenWebTransports());
}

// Test that tab close scenario handles cleanup properly and shuts down
// cleanly.
TEST_F(WebTransportTest, TabCloseCleanShutdown) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"), origin(), std::move(handshake_client));
  run_loop_for_handshake.Run();

  EXPECT_TRUE(test_handshake_client.has_seen_connection_establishment());
  EXPECT_EQ(1u, network_context().NumOpenWebTransports());

  mojo::Remote<mojom::WebTransport> transport_remote(
      test_handshake_client.PassTransport());
  TestClient client(test_handshake_client.PassClientReceiver());

  // Simulate tab close by resetting the transport remote (disconnects the
  // pipe). This triggers the disconnect handler which calls Dispose() directly.
  transport_remote.reset();

  // Wait for mojo connection error which should happen due to pipe disconnect.
  client.WaitUntilMojoConnectionError();
  EXPECT_TRUE(client.has_seen_mojo_connection_error());

  RunPendingTasks();

  // Verify connection closed properly with clean shutdown.
  EXPECT_EQ(0u, network_context().NumOpenWebTransports());
}

// This test verifies that calling WebTransport::Close() explicitly (e.g.,
// user-initiated disconnect) and then performing internal cleanup through
// Dispose() does not result in multiple close frames being sent or undefined
// behavior.
TEST_F(WebTransportTest, ExplicitConnectionClose) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo"), origin(), std::move(handshake_client));
  run_loop_for_handshake.Run();

  EXPECT_TRUE(test_handshake_client.has_seen_connection_establishment());
  EXPECT_EQ(1u, network_context().NumOpenWebTransports());

  mojo::Remote<mojom::WebTransport> transport_remote(
      test_handshake_client.PassTransport());
  TestClient client(test_handshake_client.PassClientReceiver());

  // Simulate explicit connection close.
  auto close_info = mojom::WebTransportCloseInfo::New();
  close_info->code = 1000;
  close_info->reason = "User exit";
  transport_remote->Close(std::move(close_info));

  base::RunLoop run_loop_for_close;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, run_loop_for_close.QuitClosure(), base::Milliseconds(100));
  run_loop_for_close.Run();

  // The torn_down_ flag should prevent double Close() when Dispose() is called.
  EXPECT_EQ(0u, network_context().NumOpenWebTransports());
}

TEST_F(WebTransportTest, AllowsBenignAdditionalHeader) {
  mojo::FakeMessageDispatchContext dispatch_context;
  mojo::test::BadMessageObserver bad_message_observer;

  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  std::vector<net::HttpRequestHeaders::HeaderKeyValuePair> headers;
  headers.push_back({"x-custom", "value"});

  CreateWebTransportWithHeaders(GetURL("/echo"), origin(), std::move(headers),
                                std::move(handshake_client));

  run_loop_for_handshake.Run();

  EXPECT_FALSE(bad_message_observer.got_bad_message());
  EXPECT_TRUE(test_handshake_client.has_seen_connection_establishment());
  EXPECT_FALSE(test_handshake_client.has_seen_handshake_failure());
  EXPECT_EQ(1u, network_context().NumOpenWebTransports());
}

// https://fetch.spec.whatwg.org/#forbidden-response-header-name — the
// network service must strip Set-Cookie and Set-Cookie2 from the response
// header list so they are never visible to the renderer, regardless of
// what the server sent.

TEST_F(WebTransportTest, StripsSetCookieResponseHeader) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo?set-header=set-cookie:probe=1"), origin(),
                     std::move(handshake_client));
  run_loop_for_handshake.Run();

  ASSERT_TRUE(test_handshake_client.has_seen_connection_establishment());
  ASSERT_TRUE(test_handshake_client.response_headers());
  EXPECT_FALSE(
      test_handshake_client.response_headers()->HasHeader("Set-Cookie"))
      << "Set-Cookie must be stripped at the network service layer";
}

TEST_F(WebTransportTest, StripsSetCookie2ResponseHeader) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo?set-header=set-cookie2:probe=1"), origin(),
                     std::move(handshake_client));
  run_loop_for_handshake.Run();

  ASSERT_TRUE(test_handshake_client.has_seen_connection_establishment());
  ASSERT_TRUE(test_handshake_client.response_headers());
  EXPECT_FALSE(
      test_handshake_client.response_headers()->HasHeader("Set-Cookie2"))
      << "Set-Cookie2 must be stripped at the network service layer";
}

TEST_F(WebTransportTest, AllowsBenignResponseHeader) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  CreateWebTransport(GetURL("/echo?set-header=x-custom:value"), origin(),
                     std::move(handshake_client));
  run_loop_for_handshake.Run();

  ASSERT_TRUE(test_handshake_client.has_seen_connection_establishment());
  ASSERT_TRUE(test_handshake_client.response_headers());
  std::optional<std::string> value =
      test_handshake_client.response_headers()->GetNormalizedHeader("x-custom");
  ASSERT_TRUE(value.has_value())
      << "benign response headers must pass through the network service";
  EXPECT_EQ(*value, "value");
}

class WebTransportWithCustomCertificateTest : public WebTransportTest {
 public:
  WebTransportWithCustomCertificateTest()
      : WebTransportTest(CreateProofSource()) {
    auto helper = std::make_unique<TestConnectionHelper>();
    // Set clock to a time in which quic-short-lived.pem is valid
    // (2020-06-05T20:35:00.000Z).
    helper->clock().set_wall_now(
        quic::QuicWallTime::FromUNIXSeconds(1591389300));
    mutable_network_context()
        .url_request_context()
        ->quic_context()
        ->SetHelperForTesting(std::move(helper));
  }
  ~WebTransportWithCustomCertificateTest() override = default;

  static std::unique_ptr<quic::ProofSource> CreateProofSource() {
    base::FilePath certs_dir = net::GetTestCertsDirectory();
    base::FilePath cert_path = certs_dir.AppendASCII("quic-short-lived.pem");
    base::FilePath key_path = certs_dir.AppendASCII("quic-ecdsa-leaf.key");

    std::string cert_pem, key_raw;
    if (!base::ReadFileToString(cert_path, &cert_pem)) {
      ADD_FAILURE() << "Failed to load the certificate from " << cert_path;
      return nullptr;
    }
    if (!base::ReadFileToString(key_path, &key_raw)) {
      ADD_FAILURE() << "Failed to load the private key from " << key_path;
      return nullptr;
    }

    bssl::PEMTokenizer pem_tokenizer(cert_pem, {"CERTIFICATE"});
    if (!pem_tokenizer.GetNext()) {
      ADD_FAILURE() << "No certificates found in " << cert_path;
      return nullptr;
    }
    auto chain =
        quiche::QuicheReferenceCountedPointer<quic::ProofSource::Chain>(
            new quic::ProofSource::Chain(
                std::vector<std::string>{pem_tokenizer.data()}));
    std::unique_ptr<quic::CertificatePrivateKey> key =
        quic::CertificatePrivateKey::LoadFromDer(key_raw);
    if (!key) {
      ADD_FAILURE() << "Failed to parse the key file " << key_path;
      return nullptr;
    }

    return quic::ProofSourceX509::Create(std::move(chain), std::move(*key));
  }
};

TEST_F(WebTransportWithCustomCertificateTest, WithValidFingerprint) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  auto fingerprint = mojom::WebTransportCertificateFingerprint::New(
      "sha-256",
      "6E:8E:7B:43:2A:30:B2:A8:5F:59:56:85:64:C2:48:E9:35:"
      "CB:63:B0:7A:E9:F5:CA:3C:35:6F:CB:CC:E8:8D:1B");
  std::vector<mojom::WebTransportCertificateFingerprintPtr> fingerprints;
  fingerprints.push_back(std::move(fingerprint));

  CreateWebTransport(GetURL("/echo"), origin(), std::move(fingerprints),
                     std::move(handshake_client));

  run_loop_for_handshake.Run();

  EXPECT_TRUE(test_handshake_client.has_seen_connection_establishment());
  EXPECT_FALSE(test_handshake_client.has_seen_handshake_failure());
  EXPECT_FALSE(test_handshake_client.has_seen_mojo_connection_error());
  EXPECT_EQ(1u, network_context().NumOpenWebTransports());
}

TEST_F(WebTransportWithCustomCertificateTest, WithInvalidFingerprint) {
  base::RunLoop run_loop_for_handshake;
  mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client;
  TestHandshakeClient test_handshake_client(
      handshake_client.InitWithNewPipeAndPassReceiver(),
      run_loop_for_handshake.QuitClosure());

  auto fingerprint = network::mojom::WebTransportCertificateFingerprint::New(
      "sha-256",
      "00:00:00:00:00:00:00:00:00:00:00:00:00:00:00:00:00:"
      "00:00:00:00:00:00:00:00:00:00:00:00:00:00:00");

  std::vector<mojom::WebTransportCertificateFingerprintPtr> fingerprints;
  fingerprints.push_back(std::move(fingerprint));

  CreateWebTransport(GetURL("/echo"), origin(), std::move(fingerprints),
                     std::move(handshake_client));

  run_loop_for_handshake.Run();

  EXPECT_FALSE(test_handshake_client.has_seen_connection_establishment());
  EXPECT_TRUE(test_handshake_client.has_seen_handshake_failure());
  EXPECT_FALSE(test_handshake_client.has_seen_mojo_connection_error());
  EXPECT_EQ(0u, network_context().NumOpenWebTransports());
}

}  // namespace
}  // namespace network
