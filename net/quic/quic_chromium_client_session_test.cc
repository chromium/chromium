// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/quic/quic_chromium_client_session.h"

#include <optional>
#include <string>
#include <string_view>

#include "base/base64.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/rand_util.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/simple_test_tick_clock.h"
#include "base/test/test_future.h"
#include "base/time/default_tick_clock.h"
#include "build/build_config.h"
#include "net/base/address_family.h"
#include "net/base/connection_endpoint_metadata.h"
#include "net/base/connection_migration_information.h"
#include "net/base/ech_mode.h"
#include "net/base/features.h"
#include "net/base/net_errors.h"
#include "net/base/network_anonymization_key.h"
#include "net/base/privacy_mode.h"
#include "net/base/proxy_chain.h"
#include "net/base/proxy_server.h"
#include "net/base/schemeful_site.h"
#include "net/base/session_usage.h"
#include "net/base/test_completion_callback.h"
#include "net/cert/cert_verify_result.h"
#include "net/dns/public/host_resolver_results.h"
#include "net/dns/public/secure_dns_policy.h"
#include "net/http/transport_security_state.h"
#include "net/log/net_log.h"
#include "net/log/net_log_source.h"
#include "net/net_buildflags.h"
#include "net/quic/address_utils.h"
#include "net/quic/crypto/proof_verifier_chromium.h"
#include "net/quic/mock_crypto_client_stream_factory.h"
#include "net/quic/mock_quic_data.h"
#include "net/quic/quic_chromium_alarm_factory.h"
#include "net/quic/quic_chromium_client_session_peer.h"
#include "net/quic/quic_chromium_connection_helper.h"
#include "net/quic/quic_chromium_packet_reader.h"
#include "net/quic/quic_chromium_packet_writer.h"
#include "net/quic/quic_connectivity_monitor.h"
#include "net/quic/quic_context.h"
#include "net/quic/quic_crypto_client_config_handle.h"
#include "net/quic/quic_crypto_client_stream_factory.h"
#include "net/quic/quic_http_utils.h"
#include "net/quic/quic_migration_attempt_context.h"
#include "net/quic/quic_server_info.h"
#include "net/quic/quic_session_alias_key.h"
#include "net/quic/quic_session_key.h"
#include "net/quic/quic_socket_config_step.h"
#include "net/quic/quic_test_packet_maker.h"
#include "net/quic/quic_zero_rtt_no_ticket_reason.h"
#include "net/quic/test_quic_crypto_client_config_handle.h"
#include "net/socket/datagram_client_socket.h"
#include "net/socket/socket_test_util.h"
#include "net/spdy/multiplexed_session_creation_initiator.h"
#include "net/spdy/spdy_test_util_common.h"
#include "net/ssl/ssl_config_service_defaults.h"
#include "net/ssl/test_static_ech_mode_getter.h"
#include "net/test/cert_test_util.h"
#include "net/test/gtest_util.h"
#include "net/test/ssl_test_util.h"
#include "net/test/test_data_directory.h"
#include "net/test/test_with_task_environment.h"
#include "net/third_party/quiche/src/quiche/common/http/http_header_block.h"
#include "net/third_party/quiche/src/quiche/http2/test_tools/spdy_test_utils.h"
#include "net/third_party/quiche/src/quiche/quic/core/crypto/aes_128_gcm_12_encrypter.h"
#include "net/third_party/quiche/src/quiche/quic/core/crypto/crypto_protocol.h"
#include "net/third_party/quiche/src/quiche/quic/core/crypto/quic_decrypter.h"
#include "net/third_party/quiche/src/quiche/quic/core/crypto/quic_encrypter.h"
#include "net/third_party/quiche/src/quiche/quic/core/http/http_constants.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_connection_id.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_packet_writer.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_tag.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_utils.h"
#include "net/third_party/quiche/src/quiche/quic/platform/api/quic_flags.h"
#include "net/third_party/quiche/src/quiche/quic/platform/api/quic_test.h"
#include "net/third_party/quiche/src/quiche/quic/test_tools/crypto_test_utils.h"
#include "net/third_party/quiche/src/quiche/quic/test_tools/mock_connection_id_generator.h"
#include "net/third_party/quiche/src/quiche/quic/test_tools/qpack/qpack_test_utils.h"
#include "net/third_party/quiche/src/quiche/quic/test_tools/quic_connection_peer.h"
#include "net/third_party/quiche/src/quiche/quic/test_tools/quic_session_peer.h"
#include "net/third_party/quiche/src/quiche/quic/test_tools/quic_stream_peer.h"
#include "net/third_party/quiche/src/quiche/quic/test_tools/quic_test_utils.h"
#include "net/third_party/quiche/src/quiche/quic/test_tools/simple_quic_framer.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/boringssl/src/include/openssl/ssl.h"
#include "url/gurl.h"
#include "url/scheme_host_port.h"
#include "url/url_constants.h"

#if BUILDFLAG(ENABLE_WEBSOCKETS)
#include "net/websockets/websocket_quic_spdy_stream.h"
#endif  // BUILDFLAG(ENABLE_WEBSOCKETS)

#if BUILDFLAG(CHROME_KEY_PINNING_SUPPORTED)
#include "net/cert/key_pinning_state_chrome_test_util.h"
#endif

using testing::_;

namespace net::test {
namespace {

const IPEndPoint kIpEndPoint = IPEndPoint(IPAddress::IPv4AllZeros(), 0);
const char kServerHostname[] = "test.example.com";
const uint16_t kServerPort = 443;
const size_t kMaxReadersPerQuicSession = 5;

const handles::NetworkHandle kDefaultNetworkForTests = 1;
const handles::NetworkHandle kNewNetworkForTests = 2;

#if BUILDFLAG(ENABLE_WEBSOCKETS)
quic::QuicStreamId ActivateWebSocketStream(QuicChromiumClientSession* session) {
  quic::QuicStreamId stream_id =
      quic::test::QuicSessionPeer::GetNextOutgoingBidirectionalStreamId(
          session);
  auto websocket_stream = std::make_unique<WebSocketQuicSpdyStream>(
      stream_id, session, quic::BIDIRECTIONAL);
  quic::test::QuicSessionPeer::ActivateStream(session,
                                              std::move(websocket_stream));
  return stream_id;
}
#endif  // BUILDFLAG(ENABLE_WEBSOCKETS)

class TestingQuicConnection : public quic::QuicConnection {
 public:
  using quic::QuicConnection::QuicConnection;

  void OnKeepAliveTimeout() override {
    keep_alive_timeout_callback_.Run();
    quic::QuicConnection::OnKeepAliveTimeout();
  }

  void SetKeepAliveTimeoutCallback(base::RepeatingCallback<void()> callback) {
    keep_alive_timeout_callback_ = std::move(callback);
  }

 private:
  base::RepeatingCallback<void()> keep_alive_timeout_callback_;
};

class TestSSLConfigServiceDefaults : public SSLConfigServiceDefaults {
 public:
  EchMode GetEchMode(std::string_view hostname) const override {
    if (ech_mode_getter_) {
      return ech_mode_getter_->GetEchMode(hostname);
    }
    return EchMode::kOpportunistic;
  }

  void SetEchModeGetter(std::unique_ptr<EchModeGetter> ech_mode_getter) {
    ech_mode_getter_ = std::move(ech_mode_getter);
  }

 private:
  std::unique_ptr<EchModeGetter> ech_mode_getter_;
};

// A subclass of QuicChromiumClientSession that allows OnPathDegrading to be
// mocked.
class TestingQuicChromiumClientSession : public QuicChromiumClientSession {
 public:
  using QuicChromiumClientSession::QuicChromiumClientSession;

  MOCK_METHOD(void, OnPathDegrading, (), (override));
  MOCK_METHOD(void, RegisterQuicConnectionClosePayload, (), (override));
  MOCK_METHOD(void, UnregisterQuicConnectionClosePayload, (), (override));

  void ReallyOnPathDegrading() { QuicChromiumClientSession::OnPathDegrading(); }

  bool OnPacket(const quic::QuicReceivedPacket& packet,
                const quic::QuicSocketAddress& local_address,
                const quic::QuicSocketAddress& peer_address) override {
    bool result = QuicChromiumClientSession::OnPacket(packet, local_address,
                                                      peer_address);
    if (on_packet_callback_) {
      on_packet_callback_.Run();
    }
    return result;
  }

  void set_on_packet_callback(base::RepeatingClosure callback) {
    on_packet_callback_ = std::move(callback);
  }

 private:
  base::RepeatingClosure on_packet_callback_;
};

class QuicChromiumClientSessionTest
    : public ::testing::TestWithParam<quic::ParsedQuicVersion>,
      public WithTaskEnvironment {
 public:
  QuicChromiumClientSessionTest()
      : version_(GetParam()),
        config_(quic::test::DefaultQuicConfig()),
        crypto_config_(
            quic::test::crypto_test_utils::ProofVerifierForTesting()),
        default_read_(
            std::make_unique<MockRead>(SYNCHRONOUS, ERR_IO_PENDING, 0)),
        socket_data_(std::make_unique<SequencedSocketData>(
            base::span_from_ref(*default_read_),
            base::span<MockWrite>())),
        helper_(&clock_, &random_),
        transport_security_state_(std::make_unique<TransportSecurityState>()),
        session_key_(kServerHostname,
                     kServerPort,
                     PRIVACY_MODE_DISABLED,
                     ProxyChain::Direct(),
                     SessionUsage::kDestination,
                     SocketTag(),
                     NetworkAnonymizationKey(),
                     SecureDnsPolicy::kAllow,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/false,
                     handles::kInvalidNetworkHandle),
        destination_(url::kHttpsScheme, kServerHostname, kServerPort),
        default_network_(handles::kInvalidNetworkHandle),
        client_maker_(version_,
                      quic::QuicUtils::CreateRandomConnectionId(&random_),
                      &clock_,
                      kServerHostname,
                      quic::Perspective::IS_CLIENT),
        server_maker_(version_,
                      quic::QuicUtils::CreateRandomConnectionId(&random_),
                      &clock_,
                      kServerHostname,
                      quic::Perspective::IS_SERVER,
                      false) {
    FLAGS_quic_enable_http3_grease_randomness = false;
    quic::QuicEnableVersion(version_);
    // Advance the time, because timers do not like uninitialized times.
    clock_.AdvanceTime(quic::QuicTime::Delta::FromSeconds(1));
  }

  void ResetHandleOnError(
      std::unique_ptr<QuicChromiumClientSession::Handle>* handle,
      int net_error) {
    EXPECT_NE(OK, net_error);
    handle->reset();
  }

 protected:
  void SetSessionKeyHost(std::string_view host) {
    session_key_ = QuicSessionKey(
        std::string(host), kServerPort, PRIVACY_MODE_DISABLED,
        ProxyChain::Direct(), SessionUsage::kDestination, SocketTag(),
        NetworkAnonymizationKey(), SecureDnsPolicy::kAllow,
        /*require_dns_https_alpn=*/false,
        /*disable_cert_verification_network_fetches=*/false,
        handles::kInvalidNetworkHandle);
  }

  // Configures a 0-RTT mock handshake with the given ticket creation time and
  // early-data reason, returning the mock crypto stream after Initialize().
  // Caller owns `quic_data`, which must outlive `session_`.
  MockCryptoClientStream* InitializeZeroRttSession(
      MockQuicData& quic_data,
      quic::QuicWallTime ticket_creation_time,
      ssl_early_data_reason_t early_data_reason) {
    crypto_client_stream_factory_.set_handshake_mode(
        MockCryptoClientStream::ZERO_RTT);
    client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);

    quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
    quic_data.AddRead(ASYNC, ERR_IO_PENDING);
    quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
    quic_data.AddSocketDataToFactory(&socket_factory_);

    Initialize();

    auto* crypto_stream = crypto_client_stream_factory_.last_stream();
    crypto_stream->SetTicketCreationTime(ticket_creation_time);
    crypto_stream->SetEarlyDataReason(early_data_reason);
    return crypto_stream;
  }

  void Initialize() {
    InitializeInternal(&crypto_client_stream_factory_,
                       /*migrate_session_on_network_change_v2=*/false,
                       MultiplexedSessionCreationInitiator::kUnknown,
                       QuicConnectionReuseDetails(), kQuicYieldAfterPacketsRead,
                       quic::QuicTime::Delta::FromMilliseconds(
                           kQuicYieldAfterDurationMilliseconds));
  }

  void Initialize(bool migrate_session_on_network_change_v2) {
    InitializeInternal(&crypto_client_stream_factory_,
                       migrate_session_on_network_change_v2,
                       MultiplexedSessionCreationInitiator::kUnknown,
                       QuicConnectionReuseDetails(), kQuicYieldAfterPacketsRead,
                       quic::QuicTime::Delta::FromMilliseconds(
                           kQuicYieldAfterDurationMilliseconds));
  }

  void Initialize(
      MultiplexedSessionCreationInitiator session_creation_initiator,
      QuicConnectionReuseDetails reuse_details) {
    InitializeInternal(&crypto_client_stream_factory_,
                       /*migrate_session_on_network_change_v2=*/false,
                       session_creation_initiator, reuse_details,
                       kQuicYieldAfterPacketsRead,
                       quic::QuicTime::Delta::FromMilliseconds(
                           kQuicYieldAfterDurationMilliseconds));
  }

  void InitializeWithoutMockCrypto() {
    InitializeInternal(QuicCryptoClientStreamFactory::GetDefaultFactory(),
                       /*migrate_session_on_network_change_v2=*/false,
                       MultiplexedSessionCreationInitiator::kUnknown,
                       QuicConnectionReuseDetails(), kQuicYieldAfterPacketsRead,
                       quic::QuicTime::Delta::FromMilliseconds(
                           kQuicYieldAfterDurationMilliseconds));
  }

  void InitializeInternal(
      QuicCryptoClientStreamFactory* crypto_client_stream_factory,
      bool migrate_session_on_network_change_v2,
      MultiplexedSessionCreationInitiator session_creation_initiator,
      QuicConnectionReuseDetails reuse_details,
      int yield_after_packets,
      quic::QuicTime::Delta yield_after_duration) {
    if (socket_data_) {
      socket_factory_.AddSocketDataProvider(socket_data_.get());
    }
    std::unique_ptr<DatagramClientSocket> socket =
        socket_factory_.CreateDatagramClientSocket(
            DatagramSocket::DEFAULT_BIND, handles::kInvalidNetworkHandle,
            NetLog::Get(), NetLogSource());
    socket->AllowEmulatedConnect(true);
    if (default_network_ != handles::kInvalidNetworkHandle) {
      socket->ConnectUsingNetwork(default_network_, peer_ip_endpoint_);
    } else {
      socket->Connect(peer_ip_endpoint_);
    }
    QuicChromiumPacketWriter* writer = new net::QuicChromiumPacketWriter(
        socket.get(), base::SingleThreadTaskRunner::GetCurrentDefault().get());
    auto* connection = new TestingQuicConnection(
        quic::QuicUtils::CreateRandomConnectionId(&random_),
        quic::QuicSocketAddress(), ToQuicSocketAddress(peer_ip_endpoint_),
        &helper_, &alarm_factory_, writer, true, quic::Perspective::IS_CLIENT,
        quic::test::SupportedVersions(version_), connection_id_generator_);
    ping_alarm_ = quic::test::QuicTestAlarmProxy(
        quic::test::QuicConnectionPeer::GetPingAlarm(connection));
    connection->SetKeepAliveTimeoutCallback(
        base::BindRepeating(&QuicChromiumClientSessionTest::OnKeepAliveTimeout,
                            base::Unretained(this)));
    session_ = std::make_unique<TestingQuicChromiumClientSession>(
        connection, std::move(socket),
        /*stream_factory=*/nullptr, crypto_client_stream_factory, &clock_,
        transport_security_state_.get(), &ssl_config_service_,
        base::WrapUnique(static_cast<QuicServerInfo*>(nullptr)),
        QuicSessionAliasKey(url::SchemeHostPort(), session_key_),
        /*require_confirmation=*/false, migrate_session_early_v2_,
        migrate_session_on_network_change_v2, default_network_,
        quic::QuicTime::Delta::FromMilliseconds(
            kDefaultRetransmittableOnWireTimeout.InMilliseconds()),
        /*migrate_idle_session=*/false, allow_port_migration_,
        kDefaultIdleSessionMigrationPeriod, /*multi_port_probing_interval=*/0,
        kMaxTimeOnNonDefaultNetwork,
        kMaxMigrationsToNonDefaultNetworkOnWriteError,
        kMaxMigrationsToNonDefaultNetworkOnPathDegrading, yield_after_packets,
        yield_after_duration,
        /*cert_verify_flags=*/0, config_,
        std::make_unique<TestQuicCryptoClientConfigHandle>(&crypto_config_,
                                                           no_ticket_reason_),
        "CONNECTION_UNKNOWN", base::TimeTicks::Now(), base::TimeTicks::Now(),
        /*resolution_details=*/std::nullopt, tick_clock_,
        base::SingleThreadTaskRunner::GetCurrentDefault().get(),
        /*socket_performance_watcher=*/nullptr, ConnectionEndpointMetadata(),
        /*enable_origin_frame=*/true, allow_server_preferred_address_,
        session_creation_initiator,
        NetLogWithSource::Make(NetLogSourceType::NONE), reuse_details);
    if (connectivity_monitor_) {
      connectivity_monitor_->SetInitialDefaultNetwork(default_network_);
      session_->AddConnectivityObserver(connectivity_monitor_.get());
    }

    scoped_refptr<X509Certificate> cert(
        ImportCertFromFile(GetTestCertsDirectory(), "spdy_pooling.pem"));
    verify_details_.cert_verify_result.verified_cert = cert;
    verify_details_.cert_verify_result.is_issued_by_known_root = true;
    session_->Initialize();
    // Blackhole QPACK decoder stream instead of constructing mock writes.
    session_->qpack_decoder()->set_qpack_stream_sender_delegate(
        &noop_qpack_stream_sender_delegate_);
    session_->StartReading();
    writer->set_delegate(session_.get());
  }

  void TearDown() override {
    if (session_) {
      if (connectivity_monitor_) {
        session_->RemoveConnectivityObserver(connectivity_monitor_.get());
      }
      if (session_->connection()->connected()) {
        EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
      }
      session_->CloseSessionOnError(
          ERR_ABORTED, quic::QUIC_INTERNAL_ERROR,
          quic::ConnectionCloseBehavior::SILENT_CLOSE);
    }
  }

  void CompleteCryptoHandshake() {
    ASSERT_THAT(session_->CryptoConnect(callback_.callback()), IsOk());
  }

  void OnKeepAliveTimeout() { keep_alive_timeouts_++; }

  std::unique_ptr<QuicChromiumPacketWriter> CreateQuicChromiumPacketWriter(
      DatagramClientSocket* socket,
      QuicChromiumClientSession* session) const {
    auto writer = std::make_unique<QuicChromiumPacketWriter>(
        socket, base::SingleThreadTaskRunner::GetCurrentDefault().get());
    writer->set_delegate(session);
    return writer;
  }

  std::unique_ptr<QuicMigrationAttemptContext> CreateMigrationAttemptContext(
      QuicMigrationAttemptCause cause,
      SocketDataProvider* socket_data,
      base::RepeatingCallback<bool()> is_session_alive = base::NullCallback(),
      bool is_google_host = false) {
    return CreateMigrationAttemptContextForPath(
        cause, session_->GetCurrentNetwork(), ToQuicSocketAddress(kIpEndPoint),
        socket_data, std::move(is_session_alive), is_google_host);
  }

  std::unique_ptr<QuicMigrationAttemptContext>
  CreateMigrationAttemptContextForPath(
      QuicMigrationAttemptCause cause,
      handles::NetworkHandle target_network,
      const quic::QuicSocketAddress& target_peer_address,
      SocketDataProvider* socket_data,
      base::RepeatingCallback<bool()> is_session_alive = base::NullCallback(),
      bool is_google_host = false) {
    if (socket_data) {
      socket_factory_.AddSocketDataProvider(socket_data);
    }
    std::unique_ptr<DatagramClientSocket> new_socket =
        socket_factory_.CreateDatagramClientSocket(
            DatagramSocket::RANDOM_BIND, handles::kInvalidNetworkHandle,
            NetLog::Get(), NetLogSource());
    EXPECT_THAT(new_socket->Connect(ToIPEndPoint(target_peer_address)), IsOk());
    auto new_reader = std::make_unique<QuicChromiumPacketReader>(
        std::move(new_socket), &clock_, session_.get(),
        kQuicYieldAfterPacketsRead,
        quic::QuicTime::Delta::FromMilliseconds(
            kQuicYieldAfterDurationMilliseconds),
        net_log_with_source_);
    new_reader->StartReading();
    std::unique_ptr<QuicChromiumPacketWriter> new_writer(
        CreateQuicChromiumPacketWriter(new_reader->socket(), session_.get()));
    if (!is_session_alive) {
      is_session_alive = session_->CreateSessionAliveCallback();
    }
    return std::make_unique<QuicMigrationAttemptContext>(
        cause, session_->GetCurrentNetwork(), target_network,
        target_peer_address, std::move(new_reader), std::move(new_writer),
        std::move(is_session_alive), is_google_host);
  }

  quic::QuicStreamId GetNthClientInitiatedBidirectionalStreamId(int n) {
    return quic::test::GetNthClientInitiatedBidirectionalStreamId(
        version_.transport_version, n);
  }

  quic::QuicStreamId GetNthServerInitiatedUnidirectionalStreamId(int n) {
    return quic::test::GetNthServerInitiatedUnidirectionalStreamId(
        version_.transport_version, n);
  }

  size_t GetMaxAllowedOutgoingBidirectionalStreams() {
    return quic::test::QuicSessionPeer::ietf_streamid_manager(session_.get())
        ->max_outgoing_bidirectional_streams();
  }

  // Activates a session that has 0-RTT keys only, as `QuicSessionPool` does,
  // closes it before the handshake is confirmed, and checks the activation and
  // close histograms. `peer_endpoint` is the peer address of the session.
  void VerifyClosedBeforeConfirmationAfterActivation(
      const IPEndPoint& peer_endpoint,
      AddressFamily expected_family,
      std::string_view expected_family_suffix) {
    constexpr base::TimeDelta kTimeSinceActivation = base::Milliseconds(30);
    base::HistogramTester histogram_tester;
    test_tick_clock_.Advance(base::Milliseconds(5));
    tick_clock_ = &test_tick_clock_;
    peer_ip_endpoint_ = peer_endpoint;
    crypto_client_stream_factory_.set_handshake_mode(
        MockCryptoClientStream::ZERO_RTT);
    client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);

    MockQuicData quic_data(version_);
    quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
    quic_data.AddRead(ASYNC, ERR_IO_PENDING);
    quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
    quic_data.AddSocketDataToFactory(&socket_factory_);

    Initialize();
    CompleteCryptoHandshake();
    ASSERT_FALSE(session_->OneRttKeysAvailable());
    // `CryptoConnect()` completing with 0-RTT keys is not an activation.
    histogram_tester.ExpectTotalCount(
        "Net.QuicSession.ActivatedBeforeConfirmation.AddressFamily", 0);

    session_->OnActivated();
    histogram_tester.ExpectUniqueSample(
        "Net.QuicSession.ActivatedBeforeConfirmation.AddressFamily",
        expected_family, 1);

    test_tick_clock_.Advance(kTimeSinceActivation);
    EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
    session_->connection()->CloseConnection(
        quic::QUIC_INTERNAL_ERROR, "Close before confirmation",
        quic::ConnectionCloseBehavior::SILENT_CLOSE);

    const std::string error_histogram =
        base::StrCat({"Net.QuicSession.ClosedBeforeConfirmation.Activated.",
                      expected_family_suffix});
    const std::string time_histogram =
        base::StrCat({"Net.QuicSession.ClosedBeforeConfirmation.Activated."
                      "TimeSinceActivation.",
                      expected_family_suffix});
    histogram_tester.ExpectTotalCount(
        "Net.QuicSession.ActivatedBeforeConfirmation.AddressFamily", 1);
    EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                    "Net.QuicSession.ClosedBeforeConfirmation."),
                testing::ElementsAre(testing::Pair(error_histogram, 1),
                                     testing::Pair(time_histogram, 1)));
    histogram_tester.ExpectUniqueSample(error_histogram,
                                        quic::QUIC_INTERNAL_ERROR, 1);
    histogram_tester.ExpectUniqueTimeSample(time_histogram,
                                            kTimeSinceActivation, 1);
    // The close is also counted by the existing unconfirmed-handshake metrics.
    histogram_tester.ExpectTotalCount(
        "Net.QuicSession.ConnectionClose.HandshakeNotConfirmed.Reason", 1);
  }

  const quic::ParsedQuicVersion version_;
  quic::test::QuicFlagSaver flags_;  // Save/restore all QUIC flag values.
  quic::QuicConfig config_;
  quic::QuicCryptoClientConfig crypto_config_;
  // Handed to the session through its crypto config handle by Initialize().
  std::optional<QuicZeroRttNoTicketReason> no_ticket_reason_;
  NetLogWithSource net_log_with_source_{
      NetLogWithSource::Make(NetLog::Get(), NetLogSourceType::NONE)};
  MockClientSocketFactory socket_factory_;
  std::unique_ptr<MockRead> default_read_;
  std::unique_ptr<SequencedSocketData> socket_data_;
  quic::MockClock clock_;
  quic::test::MockRandom random_{0};
  QuicChromiumConnectionHelper helper_;
  quic::test::MockAlarmFactory alarm_factory_;
  std::unique_ptr<TransportSecurityState> transport_security_state_;
  MockCryptoClientStreamFactory crypto_client_stream_factory_;
  TestSSLConfigServiceDefaults ssl_config_service_;
  QuicSessionKey session_key_;
  url::SchemeHostPort destination_;
  std::unique_ptr<TestingQuicChromiumClientSession> session_;
  handles::NetworkHandle default_network_;
  std::unique_ptr<QuicConnectivityMonitor> connectivity_monitor_;
  raw_ptr<quic::QuicConnectionVisitorInterface> visitor_;
  TestCompletionCallback callback_;
  QuicTestPacketMaker client_maker_;
  QuicTestPacketMaker server_maker_;
  ProofVerifyDetailsChromium verify_details_;
  // The peer address of the session created by Initialize().
  IPEndPoint peer_ip_endpoint_ = kIpEndPoint;
  bool migrate_session_early_v2_ = false;
  bool allow_port_migration_ = false;
  bool allow_server_preferred_address_ = true;
  quic::test::MockConnectionIdGenerator connection_id_generator_;
  quic::test::NoopQpackStreamSenderDelegate noop_qpack_stream_sender_delegate_;
  int keep_alive_timeouts_ = 0;
  std::optional<quic::test::QuicTestAlarmProxy> ping_alarm_;
  base::SimpleTestTickClock test_tick_clock_;
  raw_ptr<const base::TickClock> tick_clock_ =
      base::DefaultTickClock::GetInstance();
};

INSTANTIATE_TEST_SUITE_P(VersionIncludeStreamDependencySequence,
                         QuicChromiumClientSessionTest,
                         ::testing::ValuesIn(AllSupportedQuicVersions()),
                         ::testing::PrintToStringParamName());

// Basic test of ProofVerifyDetailsChromium is converted to SSLInfo retrieved
// through QuicChromiumClientSession::GetSSLInfo(). Doesn't test some of the
// more complicated fields.
TEST_P(QuicChromiumClientSessionTest, GetSSLInfo1) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();

  ProofVerifyDetailsChromium details;
  details.is_fatal_cert_error = false;
  details.cert_verify_result.verified_cert =
      ImportCertFromFile(GetTestCertsDirectory(), "spdy_pooling.pem");
  details.cert_verify_result.is_issued_by_known_root = true;
  details.cert_verify_result.policy_compliance =
      ct::CTPolicyCompliance::CT_POLICY_COMPLIES_VIA_SCTS;

  CompleteCryptoHandshake();
  session_->OnProofVerifyDetailsAvailable(details);

  SSLInfo ssl_info;
  ASSERT_TRUE(session_->GetSSLInfo(&ssl_info));
  EXPECT_TRUE(ssl_info.is_valid());

  EXPECT_EQ(details.is_fatal_cert_error, ssl_info.is_fatal_cert_error);
  EXPECT_TRUE(ssl_info.cert->EqualsIncludingChain(
      details.cert_verify_result.verified_cert.get()));
  EXPECT_EQ(details.cert_verify_result.cert_status, ssl_info.cert_status);
  EXPECT_EQ(details.cert_verify_result.is_issued_by_known_root,
            ssl_info.is_issued_by_known_root);
  EXPECT_EQ(details.cert_verify_result.policy_compliance,
            ssl_info.ct_policy_compliance);
}

// Just like GetSSLInfo1, but uses different values.
TEST_P(QuicChromiumClientSessionTest, GetSSLInfo2) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();

  ProofVerifyDetailsChromium details;
  details.is_fatal_cert_error = false;
  details.cert_verify_result.verified_cert =
      ImportCertFromFile(GetTestCertsDirectory(), "spdy_pooling.pem");
  details.cert_verify_result.is_issued_by_known_root = false;
  details.cert_verify_result.policy_compliance =
      ct::CTPolicyCompliance::CT_POLICY_NOT_ENOUGH_SCTS;

  CompleteCryptoHandshake();
  session_->OnProofVerifyDetailsAvailable(details);

  SSLInfo ssl_info;
  ASSERT_TRUE(session_->GetSSLInfo(&ssl_info));
  EXPECT_TRUE(ssl_info.is_valid());

  EXPECT_EQ(details.is_fatal_cert_error, ssl_info.is_fatal_cert_error);
  EXPECT_TRUE(ssl_info.cert->EqualsIncludingChain(
      details.cert_verify_result.verified_cert.get()));
  EXPECT_EQ(details.cert_verify_result.cert_status, ssl_info.cert_status);
  EXPECT_EQ(details.cert_verify_result.is_issued_by_known_root,
            ssl_info.is_issued_by_known_root);
  EXPECT_EQ(details.cert_verify_result.policy_compliance,
            ssl_info.ct_policy_compliance);
}

TEST_P(QuicChromiumClientSessionTest, IsFatalErrorNotSetForNonFatalError) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();

  SSLInfo ssl_info;
  ProofVerifyDetailsChromium details;
  details.cert_verify_result.verified_cert =
      ImportCertFromFile(GetTestCertsDirectory(), "spdy_pooling.pem");
  details.cert_verify_result.cert_status = CERT_STATUS_DATE_INVALID;
  details.is_fatal_cert_error = false;
  CompleteCryptoHandshake();
  session_->OnProofVerifyDetailsAvailable(details);

  ASSERT_TRUE(session_->GetSSLInfo(&ssl_info));
  EXPECT_FALSE(ssl_info.is_fatal_cert_error);
}

TEST_P(QuicChromiumClientSessionTest, IsFatalErrorSetForFatalError) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();

  SSLInfo ssl_info;
  ProofVerifyDetailsChromium details;
  details.cert_verify_result.verified_cert =
      ImportCertFromFile(GetTestCertsDirectory(), "spdy_pooling.pem");
  details.cert_verify_result.cert_status = CERT_STATUS_DATE_INVALID;
  details.is_fatal_cert_error = true;
  CompleteCryptoHandshake();
  session_->OnProofVerifyDetailsAvailable(details);
  ASSERT_TRUE(session_->GetSSLInfo(&ssl_info));
  EXPECT_TRUE(ssl_info.is_fatal_cert_error);
}

TEST_P(QuicChromiumClientSessionTest, CryptoConnect) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();
}

TEST_P(QuicChromiumClientSessionTest, Handle) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();

  NetLogWithSource session_net_log = session_->net_log();
  EXPECT_EQ(NetLogSourceType::QUIC_SESSION, session_net_log.source().type);
  EXPECT_EQ(NetLog::Get(), session_net_log.net_log());

  // Set Migration information to the session so that it will be propagated to
  // the handler on init.
  auto migration_info = ConnectionMigrationInformation(
      ConnectionMigrationInformation::NetworkEventCount(
          /*default_network_change=*/1, /*network_disconnected=*/1,
          /*network_connected=*/1, /*path_degrading=*/1));
  session_->SetConnectionMigrationInformationForTesting(migration_info);

  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      session_->CreateHandle(destination_);
  EXPECT_TRUE(handle->IsConnected());
  EXPECT_FALSE(handle->OneRttKeysAvailable());
  EXPECT_EQ(version_, handle->GetQuicVersion());
  EXPECT_EQ(session_key_.server_id(), handle->server_id());
  EXPECT_EQ(session_net_log.source().type, handle->net_log().source().type);
  EXPECT_EQ(session_net_log.source().id, handle->net_log().source().id);
  EXPECT_EQ(session_net_log.net_log(), handle->net_log().net_log());
  IPEndPoint address;
  EXPECT_EQ(OK, handle->GetPeerAddress(&address));
  EXPECT_EQ(kIpEndPoint, address);
  EXPECT_TRUE(handle->CreatePacketBundler().get() != nullptr);

  auto base_migration_info = migration_info;
  EXPECT_EQ(handle->GetConnectionMigrationInfoSinceInit(),
            migration_info - base_migration_info);

  migration_info.event_count.network_connected_num++;
  session_->OnNetworkConnected(kDefaultNetworkForTests);
  EXPECT_EQ(handle->GetConnectionMigrationInfoSinceInit(),
            migration_info - base_migration_info);

  CompleteCryptoHandshake();

  EXPECT_TRUE(handle->OneRttKeysAvailable());

  // Request a stream and verify that a stream was created.
  TestCompletionCallback callback;
  ASSERT_EQ(OK, handle->RequestStream(/*requires_confirmation=*/false,
                                      callback.callback(),
                                      TRAFFIC_ANNOTATION_FOR_TESTS));
  EXPECT_TRUE(handle->ReleaseStream() != nullptr);

  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  quic_data.Resume();
  EXPECT_TRUE(quic_data.AllReadDataConsumed());
  EXPECT_TRUE(quic_data.AllWriteDataConsumed());

  // Veirfy that the handle works correctly after the session is closed.
  EXPECT_FALSE(handle->IsConnected());
  EXPECT_TRUE(handle->OneRttKeysAvailable());
  EXPECT_EQ(version_, handle->GetQuicVersion());
  EXPECT_EQ(session_key_.server_id(), handle->server_id());
  EXPECT_EQ(session_net_log.source().type, handle->net_log().source().type);
  EXPECT_EQ(session_net_log.source().id, handle->net_log().source().id);
  EXPECT_EQ(session_net_log.net_log(), handle->net_log().net_log());
  EXPECT_EQ(ERR_CONNECTION_CLOSED, handle->GetPeerAddress(&address));
  EXPECT_TRUE(handle->CreatePacketBundler().get() == nullptr);
  EXPECT_EQ(handle->GetConnectionMigrationInfoSinceInit(),
            migration_info - base_migration_info);
  {
    // Verify that CreateHandle() works even after the session is closed.
    std::unique_ptr<QuicChromiumClientSession::Handle> handle2 =
        session_->CreateHandle(destination_);
    EXPECT_FALSE(handle2->IsConnected());
    EXPECT_TRUE(handle2->OneRttKeysAvailable());
    ASSERT_EQ(ERR_CONNECTION_CLOSED,
              handle2->RequestStream(/*requires_confirmation=*/false,
                                     callback.callback(),
                                     TRAFFIC_ANNOTATION_FOR_TESTS));
  }

  session_.reset();

  // Verify that the handle works correctly after the session is deleted.
  EXPECT_FALSE(handle->IsConnected());
  EXPECT_TRUE(handle->OneRttKeysAvailable());
  EXPECT_EQ(version_, handle->GetQuicVersion());
  EXPECT_EQ(session_key_.server_id(), handle->server_id());
  EXPECT_EQ(session_net_log.source().type, handle->net_log().source().type);
  EXPECT_EQ(session_net_log.source().id, handle->net_log().source().id);
  EXPECT_EQ(session_net_log.net_log(), handle->net_log().net_log());
  EXPECT_EQ(ERR_CONNECTION_CLOSED, handle->GetPeerAddress(&address));
  EXPECT_TRUE(handle->CreatePacketBundler().get() == nullptr);
  ASSERT_EQ(
      ERR_CONNECTION_CLOSED,
      handle->RequestStream(/*requires_confirmation=*/false,
                            callback.callback(), TRAFFIC_ANNOTATION_FOR_TESTS));
  EXPECT_EQ(handle->GetConnectionMigrationInfoSinceInit(),
            migration_info - base_migration_info);
}

TEST_P(QuicChromiumClientSessionTest, StreamRequest) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();

  // Request a stream and verify that a stream was created.
  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      session_->CreateHandle(destination_);
  TestCompletionCallback callback;
  ASSERT_EQ(OK, handle->RequestStream(/*requires_confirmation=*/false,
                                      callback.callback(),
                                      TRAFFIC_ANNOTATION_FOR_TESTS));
  EXPECT_TRUE(handle->ReleaseStream() != nullptr);

  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  quic_data.Resume();
  EXPECT_TRUE(quic_data.AllReadDataConsumed());
  EXPECT_TRUE(quic_data.AllWriteDataConsumed());
}

TEST_P(QuicChromiumClientSessionTest, ConfirmationRequiredStreamRequest) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();

  // Request a stream and verify that a stream was created.
  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      session_->CreateHandle(destination_);
  TestCompletionCallback callback;
  ASSERT_EQ(OK, handle->RequestStream(/*requires_confirmation=*/true,
                                      callback.callback(),
                                      TRAFFIC_ANNOTATION_FOR_TESTS));
  EXPECT_TRUE(handle->ReleaseStream() != nullptr);

  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  quic_data.Resume();
  EXPECT_TRUE(quic_data.AllReadDataConsumed());
  EXPECT_TRUE(quic_data.AllWriteDataConsumed());
}

TEST_P(QuicChromiumClientSessionTest, StreamRequestBeforeConfirmation) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();

  // Request a stream and verify that a stream was created.
  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      session_->CreateHandle(destination_);
  TestCompletionCallback callback;
  ASSERT_EQ(
      ERR_IO_PENDING,
      handle->RequestStream(/*requires_confirmation=*/true, callback.callback(),
                            TRAFFIC_ANNOTATION_FOR_TESTS));

  CompleteCryptoHandshake();

  EXPECT_THAT(callback.WaitForResult(), IsOk());

  EXPECT_TRUE(handle->ReleaseStream() != nullptr);

  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  quic_data.Resume();
  EXPECT_TRUE(quic_data.AllReadDataConsumed());
  EXPECT_TRUE(quic_data.AllWriteDataConsumed());
}

TEST_P(QuicChromiumClientSessionTest, CancelStreamRequestBeforeRelease) {
  MockQuicData quic_data(version_);
  int packet_num = 1;
  quic_data.AddWrite(SYNCHRONOUS,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(packet_num++)
          .AddStopSendingFrame(GetNthClientInitiatedBidirectionalStreamId(0),
                               quic::QUIC_STREAM_CANCELLED)
          .AddRstStreamFrame(GetNthClientInitiatedBidirectionalStreamId(0),
                             quic::QUIC_STREAM_CANCELLED)
          .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();

  // Request a stream and cancel it without releasing the stream.
  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      session_->CreateHandle(destination_);
  TestCompletionCallback callback;
  ASSERT_EQ(OK, handle->RequestStream(/*requires_confirmation=*/false,
                                      callback.callback(),
                                      TRAFFIC_ANNOTATION_FOR_TESTS));
  handle.reset();

  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  quic_data.Resume();
  EXPECT_TRUE(quic_data.AllReadDataConsumed());
  EXPECT_TRUE(quic_data.AllWriteDataConsumed());
}

TEST_P(QuicChromiumClientSessionTest, AsyncStreamRequest) {
  MockQuicData quic_data(version_);
  uint64_t packet_num = 1;
  quic_data.AddWrite(SYNCHRONOUS,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  // The open stream limit is set to 50 by
  // MockCryptoClientStream::SetConfigNegotiated() so when the 51st stream is
  // requested, a STREAMS_BLOCKED will be sent, indicating that it's blocked
  // at the limit of 50.
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(packet_num++)
          .AddStreamsBlockedFrame(/*control_frame_id=*/1, /*stream_count=*/50,
                                  /*unidirectional=*/false)
          .Build());
  // Similarly, requesting the 52nd stream will also send a STREAMS_BLOCKED.
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(packet_num++)
          .AddStreamsBlockedFrame(/*control_frame_id=*/1, /*stream_count=*/50,
                                  /*unidirectional=*/false)
          .Build());
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(packet_num++)
          .AddRstStreamFrame(GetNthClientInitiatedBidirectionalStreamId(0),
                             quic::QUIC_STREAM_CANCELLED)
          .Build());
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(packet_num++)
          .AddRstStreamFrame(GetNthClientInitiatedBidirectionalStreamId(1),
                             quic::QUIC_STREAM_CANCELLED)
          .Build());
  // After the STREAMS_BLOCKED is sent, receive a MAX_STREAMS to increase
  // the limit to 100.
  quic_data.AddRead(ASYNC, server_maker_.Packet(1)
                               .AddMaxStreamsFrame(/*control_frame_id=*/1,
                                                   /*stream_count=*/100,
                                                   /*unidirectional=*/false)
                               .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  // Open the maximum number of streams so that subsequent requests cannot
  // proceed immediately.
  EXPECT_EQ(GetMaxAllowedOutgoingBidirectionalStreams(), 50u);
  for (size_t i = 0; i < 50; i++) {
    QuicChromiumClientSessionPeer::CreateOutgoingStream(session_.get());
  }
  EXPECT_EQ(session_->GetNumActiveStreams(), 50u);

  // Request a stream and verify that it's pending.
  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      session_->CreateHandle(destination_);
  TestCompletionCallback callback;
  ASSERT_EQ(
      ERR_IO_PENDING,
      handle->RequestStream(/*requires_confirmation=*/false,
                            callback.callback(), TRAFFIC_ANNOTATION_FOR_TESTS));
  // Request a second stream and verify that it's also pending.
  std::unique_ptr<QuicChromiumClientSession::Handle> handle2 =
      session_->CreateHandle(destination_);
  TestCompletionCallback callback2;
  ASSERT_EQ(ERR_IO_PENDING,
            handle2->RequestStream(/*requires_confirmation=*/false,
                                   callback2.callback(),
                                   TRAFFIC_ANNOTATION_FOR_TESTS));

  // Close two stream to open up sending credits.
  quic::QuicRstStreamFrame rst(quic::kInvalidControlFrameId,
                               GetNthClientInitiatedBidirectionalStreamId(0),
                               quic::QUIC_STREAM_CANCELLED, 0);
  session_->OnRstStream(rst);
  quic::QuicRstStreamFrame rst2(quic::kInvalidControlFrameId,
                                GetNthClientInitiatedBidirectionalStreamId(1),
                                quic::QUIC_STREAM_CANCELLED, 0);
  session_->OnRstStream(rst2);
  // To close the streams completely, we need to also receive STOP_SENDING
  // frames.
  quic::QuicStopSendingFrame stop_sending(
      quic::kInvalidControlFrameId,
      GetNthClientInitiatedBidirectionalStreamId(0),
      quic::QUIC_STREAM_CANCELLED);
  session_->OnStopSendingFrame(stop_sending);
  quic::QuicStopSendingFrame stop_sending2(
      quic::kInvalidControlFrameId,
      GetNthClientInitiatedBidirectionalStreamId(1),
      quic::QUIC_STREAM_CANCELLED);
  session_->OnStopSendingFrame(stop_sending2);

  EXPECT_FALSE(callback.have_result());
  EXPECT_FALSE(callback2.have_result());

  // Pump the message loop to read the packet containing the MAX_STREAMS frame.
  base::RunLoop().RunUntilIdle();

  // Make sure that both requests were unblocked.
  ASSERT_TRUE(callback.have_result());
  EXPECT_THAT(callback.WaitForResult(), IsOk());
  EXPECT_TRUE(handle->ReleaseStream() != nullptr);
  ASSERT_TRUE(callback2.have_result());
  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  EXPECT_TRUE(handle2->ReleaseStream() != nullptr);

  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  quic_data.Resume();
  EXPECT_TRUE(quic_data.AllReadDataConsumed());
  EXPECT_TRUE(quic_data.AllWriteDataConsumed());
}

// Regression test for https://crbug.com/1021938.
// When the connection is closed, there may be tasks queued in the message loop
// to read the last packet, reading that packet should not crash.
TEST_P(QuicChromiumClientSessionTest, ReadAfterConnectionClose) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  // The open stream limit is set to 50 by
  // MockCryptoClientStream::SetConfigNegotiated() so when the 51st stream is
  // requested, a STREAMS_BLOCKED will be sent, indicating that it's blocked
  // at the limit of 50.
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(2)
          .AddStreamsBlockedFrame(/*control_frame_id=*/1, /*stream_count=*/50,
                                  /*unidirectional=*/false)
          .Build());
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(3)
          .AddStreamsBlockedFrame(/*control_frame_id=*/1, /*stream_count=*/50,
                                  /*unidirectional=*/false)
          .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  // This packet will be read after connection is closed.
  quic_data.AddRead(
      ASYNC, server_maker_.Packet(1)
                 .AddConnectionCloseFrame(
                     quic::QUIC_CRYPTO_VERSION_NOT_SUPPORTED, "Time to panic!")
                 .Build());
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();

  // Open the maximum number of streams so that a subsequent request
  // can not proceed immediately.
  const size_t kMaxOpenStreams = GetMaxAllowedOutgoingBidirectionalStreams();
  for (size_t i = 0; i < kMaxOpenStreams; i++) {
    QuicChromiumClientSessionPeer::CreateOutgoingStream(session_.get());
  }
  EXPECT_EQ(kMaxOpenStreams, session_->GetNumActiveStreams());

  // Request two streams which will both be pending.
  // In V99 each will generate a max stream id for each attempt.
  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      session_->CreateHandle(destination_);
  std::unique_ptr<QuicChromiumClientSession::Handle> handle2 =
      session_->CreateHandle(destination_);

  ASSERT_EQ(
      ERR_IO_PENDING,
      handle->RequestStream(
          /*requires_confirmation=*/false,
          base::BindOnce(&QuicChromiumClientSessionTest::ResetHandleOnError,
                         base::Unretained(this), &handle2),
          TRAFFIC_ANNOTATION_FOR_TESTS));

  TestCompletionCallback callback2;
  ASSERT_EQ(ERR_IO_PENDING,
            handle2->RequestStream(/*requires_confirmation=*/false,
                                   callback2.callback(),
                                   TRAFFIC_ANNOTATION_FOR_TESTS));

  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  session_->connection()->CloseConnection(
      quic::QUIC_NETWORK_IDLE_TIMEOUT, "Timed out",
      quic::ConnectionCloseBehavior::SILENT_CLOSE);

  // Pump the message loop to read the connection close packet.
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(handle2.get());
  quic_data.Resume();
  EXPECT_TRUE(quic_data.AllReadDataConsumed());
  EXPECT_TRUE(quic_data.AllWriteDataConsumed());
}

TEST_P(QuicChromiumClientSessionTest, ClosedWithAsyncStreamRequest) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  // The open stream limit is set to 50 by
  // MockCryptoClientStream::SetConfigNegotiated() so when the 51st stream is
  // requested, a STREAMS_BLOCKED will be sent, indicating that it's blocked
  // at the limit of 50.
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(2)
          .AddStreamsBlockedFrame(/*control_frame_id=*/1, /*stream_count=*/50,
                                  /*unidirectional=*/false)
          .Build());
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(3)
          .AddStreamsBlockedFrame(/*control_frame_id=*/1, /*stream_count=*/50,
                                  /*unidirectional=*/false)
          .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();

  // Open the maximum number of streams so that a subsequent request
  // can not proceed immediately.
  const size_t kMaxOpenStreams = GetMaxAllowedOutgoingBidirectionalStreams();
  for (size_t i = 0; i < kMaxOpenStreams; i++) {
    QuicChromiumClientSessionPeer::CreateOutgoingStream(session_.get());
  }
  EXPECT_EQ(kMaxOpenStreams, session_->GetNumActiveStreams());

  // Request two streams which will both be pending.
  // In V99 each will generate a max stream id for each attempt.
  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      session_->CreateHandle(destination_);
  std::unique_ptr<QuicChromiumClientSession::Handle> handle2 =
      session_->CreateHandle(destination_);

  ASSERT_EQ(
      ERR_IO_PENDING,
      handle->RequestStream(
          /*requires_confirmation=*/false,
          base::BindOnce(&QuicChromiumClientSessionTest::ResetHandleOnError,
                         base::Unretained(this), &handle2),
          TRAFFIC_ANNOTATION_FOR_TESTS));

  TestCompletionCallback callback2;
  ASSERT_EQ(ERR_IO_PENDING,
            handle2->RequestStream(/*requires_confirmation=*/false,
                                   callback2.callback(),
                                   TRAFFIC_ANNOTATION_FOR_TESTS));

  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload);
  session_->connection()->CloseConnection(
      quic::QUIC_NETWORK_IDLE_TIMEOUT, "Timed out",
      quic::ConnectionCloseBehavior::SILENT_CLOSE);

  // Pump the message loop to read the connection close packet.
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(handle2.get());
  quic_data.Resume();
  EXPECT_TRUE(quic_data.AllReadDataConsumed());
  EXPECT_TRUE(quic_data.AllWriteDataConsumed());
}

// Tests that the stream wait time is correctly calculated when the
// MAX_STREAMS frame increases the limit.
TEST_P(QuicChromiumClientSessionTest, PendingStreamWaitTime) {
  constexpr size_t kMaxStreams = 50;
  constexpr size_t kIncreasedMaxStreams = 100;
  constexpr base::TimeDelta kPendingWaitTime = base::Milliseconds(50);

  test_tick_clock_.Advance(base::Milliseconds(5));
  tick_clock_ = &test_tick_clock_;
  MockQuicData quic_data(version_);
  uint64_t packet_num = 1;
  quic_data.AddWrite(SYNCHRONOUS,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  // The open stream limit is set to kMaxStreams, so when the 51st stream is
  // requested, a STREAMS_BLOCKED will be sent.
  quic_data.AddWrite(SYNCHRONOUS,
                     client_maker_.Packet(packet_num++)
                         .AddStreamsBlockedFrame(/*control_frame_id=*/1,
                                                 /*stream_count=*/kMaxStreams,
                                                 /*unidirectional=*/false)
                         .Build());
  // This node receives the RST_STREAM+STOP_SENDING.
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(packet_num++)
          .AddRstStreamFrame(GetNthClientInitiatedBidirectionalStreamId(0),
                             quic::QUIC_STREAM_CANCELLED)
          .Build());
  // After the STREAMS_BLOCKED is sent, receive a MAX_STREAMS to increase
  // the limit to kIncreasedMaxStreams.
  quic_data.AddRead(
      ASYNC, server_maker_.Packet(1)
                 .AddMaxStreamsFrame(/*control_frame_id=*/1,
                                     /*stream_count=*/kIncreasedMaxStreams,
                                     /*unidirectional=*/false)
                 .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  // Open the maximum number of streams so that subsequent requests cannot
  // proceed immediately.
  EXPECT_EQ(GetMaxAllowedOutgoingBidirectionalStreams(), kMaxStreams);
  for (size_t i = 0; i < kMaxStreams; i++) {
    QuicChromiumClientSessionPeer::CreateOutgoingStream(session_.get());
  }
  EXPECT_EQ(session_->GetNumActiveStreams(), kMaxStreams);

  // Request a stream and verify that it's pending.
  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      session_->CreateHandle(destination_);
  TestCompletionCallback callback;
  ASSERT_EQ(
      ERR_IO_PENDING,
      handle->RequestStream(/*requires_confirmation=*/false,
                            callback.callback(), TRAFFIC_ANNOTATION_FOR_TESTS));

  // Advance the clock by kPendingWaitTime to simulate wait time.
  test_tick_clock_.Advance(kPendingWaitTime);

  quic::QuicRstStreamFrame rst(quic::kInvalidControlFrameId,
                               GetNthClientInitiatedBidirectionalStreamId(0),
                               quic::QUIC_STREAM_CANCELLED, 0);
  session_->OnRstStream(rst);
  quic::QuicStopSendingFrame stop_sending(
      quic::kInvalidControlFrameId,
      GetNthClientInitiatedBidirectionalStreamId(0),
      quic::QUIC_STREAM_CANCELLED);
  session_->OnStopSendingFrame(stop_sending);

  EXPECT_FALSE(callback.have_result());

  // Wait for the request to be unblocked.
  EXPECT_THAT(callback.WaitForResult(), IsOk());
  std::unique_ptr<QuicChromiumClientStream::Handle> stream =
      handle->ReleaseStream();
  ASSERT_TRUE(stream);
  EXPECT_EQ(kPendingWaitTime, stream->max_stream_limit_pending_delay());

  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  quic_data.Resume();
  EXPECT_TRUE(quic_data.AllReadDataConsumed());
  EXPECT_TRUE(quic_data.AllWriteDataConsumed());
}

TEST_P(QuicChromiumClientSessionTest, CancelPendingStreamRequest) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  // The open stream limit is set to 50 by
  // MockCryptoClientStream::SetConfigNegotiated() so when the 51st stream is
  // requested, a STREAMS_BLOCKED will be sent.
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(2)
          .AddStreamsBlockedFrame(/*control_frame_id=*/1, /*stream_count=*/50,
                                  /*unidirectional=*/false)
          .Build());
  // This node receives the RST_STREAM+STOP_SENDING, it responds
  // with only a RST_STREAM.
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(3)
          .AddRstStreamFrame(GetNthClientInitiatedBidirectionalStreamId(0),
                             quic::QUIC_STREAM_CANCELLED)
          .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();

  // Open the maximum number of streams so that a subsequent request
  // can not proceed immediately.
  const size_t kMaxOpenStreams = GetMaxAllowedOutgoingBidirectionalStreams();
  for (size_t i = 0; i < kMaxOpenStreams; i++) {
    QuicChromiumClientSessionPeer::CreateOutgoingStream(session_.get());
  }
  EXPECT_EQ(kMaxOpenStreams, session_->GetNumActiveStreams());

  // Request a stream and verify that it's pending.
  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      session_->CreateHandle(destination_);
  TestCompletionCallback callback;
  ASSERT_EQ(
      ERR_IO_PENDING,
      handle->RequestStream(/*requires_confirmation=*/false,
                            callback.callback(), TRAFFIC_ANNOTATION_FOR_TESTS));

  // Cancel the pending stream request.
  handle.reset();

  // Close a stream and ensure that no new stream is created.
  quic::QuicRstStreamFrame rst(quic::kInvalidControlFrameId,
                               GetNthClientInitiatedBidirectionalStreamId(0),
                               quic::QUIC_STREAM_CANCELLED, 0);
  session_->OnRstStream(rst);
  // We require a STOP_SENDING as well as a RESET_STREAM to fully close the
  // stream.
  quic::QuicStopSendingFrame stop_sending(
      quic::kInvalidControlFrameId,
      GetNthClientInitiatedBidirectionalStreamId(0),
      quic::QUIC_STREAM_CANCELLED);
  session_->OnStopSendingFrame(stop_sending);
  EXPECT_EQ(kMaxOpenStreams - 1, session_->GetNumActiveStreams());

  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload);
  quic_data.Resume();
  EXPECT_TRUE(quic_data.AllReadDataConsumed());
  EXPECT_TRUE(quic_data.AllWriteDataConsumed());
}

TEST_P(QuicChromiumClientSessionTest, ConnectionCloseBeforeStreamRequest) {
  MockQuicData quic_data(version_);
  int packet_num = 1;
  quic_data.AddWrite(SYNCHRONOUS,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  quic_data.AddWrite(SYNCHRONOUS,
                     client_maker_.Packet(packet_num++).AddPingFrame().Build());
  quic_data.AddRead(
      ASYNC, server_maker_.Packet(1)
                 .AddConnectionCloseFrame(
                     quic::QUIC_CRYPTO_VERSION_NOT_SUPPORTED, "Time to panic!")
                 .Build());

  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();

  // Send a ping so that client has outgoing traffic before receiving packets.
  session_->connection()->SendPing();

  // Pump the message loop to read the connection close packet.
  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload);
  base::RunLoop().RunUntilIdle();

  // Request a stream and verify that it failed.
  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      session_->CreateHandle(destination_);
  TestCompletionCallback callback;
  ASSERT_EQ(
      ERR_CONNECTION_CLOSED,
      handle->RequestStream(/*requires_confirmation=*/false,
                            callback.callback(), TRAFFIC_ANNOTATION_FOR_TESTS));

  EXPECT_TRUE(quic_data.AllReadDataConsumed());
  EXPECT_TRUE(quic_data.AllWriteDataConsumed());
}

TEST_P(QuicChromiumClientSessionTest, ConnectionCloseBeforeHandshakeConfirmed) {
  // Force the connection close packet to use long headers with connection ID.
  server_maker_.SetEncryptionLevel(quic::ENCRYPTION_INITIAL);

  MockQuicData quic_data(version_);
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(
      ASYNC, server_maker_.Packet(1)
                 .AddConnectionCloseFrame(
                     quic::QUIC_CRYPTO_VERSION_NOT_SUPPORTED, "Time to panic!")
                 .Build());
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();

  // Request a stream and verify that it's pending.
  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      session_->CreateHandle(destination_);
  TestCompletionCallback callback;
  ASSERT_EQ(
      ERR_IO_PENDING,
      handle->RequestStream(/*requires_confirmation=*/true, callback.callback(),
                            TRAFFIC_ANNOTATION_FOR_TESTS));

  // Close the connection and verify that the StreamRequest completes with
  // an error.
  quic_data.Resume();
  base::RunLoop().RunUntilIdle();

  EXPECT_THAT(callback.WaitForResult(), IsError(ERR_CONNECTION_CLOSED));

  EXPECT_TRUE(quic_data.AllReadDataConsumed());
  EXPECT_TRUE(quic_data.AllWriteDataConsumed());
}

TEST_P(QuicChromiumClientSessionTest, ConnectionCloseWithPendingStreamRequest) {
  MockQuicData quic_data(version_);
  int packet_num = 1;
  quic_data.AddWrite(SYNCHRONOUS,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  quic_data.AddWrite(SYNCHRONOUS,
                     client_maker_.Packet(packet_num++).AddPingFrame().Build());
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(packet_num++)
          .AddStreamsBlockedFrame(/*control_frame_id=*/1, /*stream_count=*/50,
                                  /*unidirectional=*/false)
          .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(
      ASYNC, server_maker_.Packet(1)
                 .AddConnectionCloseFrame(
                     quic::QUIC_CRYPTO_VERSION_NOT_SUPPORTED, "Time to panic!")
                 .Build());
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();

  // Send a ping so that client has outgoing traffic before receiving packets.
  session_->connection()->SendPing();

  // Open the maximum number of streams so that a subsequent request
  // can not proceed immediately.
  const size_t kMaxOpenStreams = GetMaxAllowedOutgoingBidirectionalStreams();
  for (size_t i = 0; i < kMaxOpenStreams; i++) {
    QuicChromiumClientSessionPeer::CreateOutgoingStream(session_.get());
  }
  EXPECT_EQ(kMaxOpenStreams, session_->GetNumActiveStreams());

  // Request a stream and verify that it's pending.
  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      session_->CreateHandle(destination_);
  TestCompletionCallback callback;
  ASSERT_EQ(
      ERR_IO_PENDING,
      handle->RequestStream(/*requires_confirmation=*/false,
                            callback.callback(), TRAFFIC_ANNOTATION_FOR_TESTS));

  // Close the connection and verify that the StreamRequest completes with
  // an error.
  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  quic_data.Resume();
  base::RunLoop().RunUntilIdle();

  EXPECT_THAT(callback.WaitForResult(), IsError(ERR_CONNECTION_CLOSED));

  EXPECT_TRUE(quic_data.AllReadDataConsumed());
  EXPECT_TRUE(quic_data.AllWriteDataConsumed());
}

TEST_P(QuicChromiumClientSessionTest, MaxNumStreams) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  // Initial configuration is 50 dynamic streams. Taking into account
  // the static stream (headers), expect to block on when hitting the limit
  // of 50 streams
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(2)
          .AddStreamsBlockedFrame(/*control_frame_id=*/1, /*stream_count=*/50,
                                  /*unidirectional=*/false)
          .Build());
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(3)
          .AddStopSendingFrame(GetNthClientInitiatedBidirectionalStreamId(0),
                               quic::QUIC_RST_ACKNOWLEDGEMENT)
          .AddRstStreamFrame(GetNthClientInitiatedBidirectionalStreamId(0),
                             quic::QUIC_RST_ACKNOWLEDGEMENT)
          .Build());
  // For the second CreateOutgoingStream that fails because of hitting the
  // stream count limit.
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(4)
          .AddStreamsBlockedFrame(/*control_frame_id=*/1, /*stream_count=*/50,
                                  /*unidirectional=*/false)
          .Build());
  quic_data.AddRead(ASYNC, server_maker_.Packet(1)
                               .AddMaxStreamsFrame(/*control_frame_id=*/1,
                                                   /*stream_count=*/50 + 2,
                                                   /*unidirectional=*/false)
                               .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();
  const size_t kMaxOpenStreams = GetMaxAllowedOutgoingBidirectionalStreams();

  std::vector<QuicChromiumClientStream*> streams;
  for (size_t i = 0; i < kMaxOpenStreams; i++) {
    QuicChromiumClientStream* stream =
        QuicChromiumClientSessionPeer::CreateOutgoingStream(session_.get());
    EXPECT_TRUE(stream);
    streams.push_back(stream);
  }
  // This stream, the 51st dynamic stream, can not be opened.
  EXPECT_FALSE(
      QuicChromiumClientSessionPeer::CreateOutgoingStream(session_.get()));

  EXPECT_EQ(kMaxOpenStreams, session_->GetNumActiveStreams());

  // Close a stream and ensure I can now open a new one.
  quic::QuicStreamId stream_id = streams[0]->id();
  session_->ResetStream(stream_id, quic::QUIC_RST_ACKNOWLEDGEMENT);

  // Pump data, bringing in the max-stream-id
  base::RunLoop().RunUntilIdle();

  EXPECT_FALSE(
      QuicChromiumClientSessionPeer::CreateOutgoingStream(session_.get()));
  quic::QuicRstStreamFrame rst1(quic::kInvalidControlFrameId, stream_id,
                                quic::QUIC_STREAM_NO_ERROR, 0);
  session_->OnRstStream(rst1);
  EXPECT_EQ(kMaxOpenStreams - 1, session_->GetNumActiveStreams());
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(
      QuicChromiumClientSessionPeer::CreateOutgoingStream(session_.get()));
}

// Regression test for crbug.com/968621.
TEST_P(QuicChromiumClientSessionTest, PendingStreamOnRst) {
  MockQuicData quic_data(version_);
  int packet_num = 1;
  quic_data.AddWrite(ASYNC,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  quic_data.AddWrite(
      ASYNC,
      client_maker_.Packet(packet_num++)
          .AddStopSendingFrame(GetNthServerInitiatedUnidirectionalStreamId(0),
                               quic::QUIC_RST_ACKNOWLEDGEMENT)
          .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();

  quic::QuicStreamFrame data(GetNthServerInitiatedUnidirectionalStreamId(0),
                             false, 1, std::string_view("SP"));
  session_->OnStreamFrame(data);
  EXPECT_EQ(0u, session_->GetNumActiveStreams());
  quic::QuicRstStreamFrame rst(quic::kInvalidControlFrameId,
                               GetNthServerInitiatedUnidirectionalStreamId(0),
                               quic::QUIC_STREAM_CANCELLED, 0);
  session_->OnRstStream(rst);
}

// Regression test for crbug.com/971361.
TEST_P(QuicChromiumClientSessionTest, ClosePendingStream) {
  MockQuicData quic_data(version_);
  int packet_num = 1;
  quic_data.AddWrite(ASYNC,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  quic_data.AddWrite(
      ASYNC,
      client_maker_.Packet(packet_num++)
          .AddStopSendingFrame(GetNthServerInitiatedUnidirectionalStreamId(0),
                               quic::QUIC_RST_ACKNOWLEDGEMENT)
          .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();

  quic::QuicStreamId id = GetNthServerInitiatedUnidirectionalStreamId(0);
  quic::QuicStreamFrame data(id, false, 1, std::string_view("SP"));
  session_->OnStreamFrame(data);
  EXPECT_EQ(0u, session_->GetNumActiveStreams());
  session_->ResetStream(id, quic::QUIC_STREAM_NO_ERROR);
}

TEST_P(QuicChromiumClientSessionTest, MaxNumStreamsViaRequest) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(2)
          .AddStreamsBlockedFrame(/*control_frame_id=*/1, /*stream_count=*/50,
                                  /*unidirectional=*/false)
          .Build());
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(3)
          .AddStopSendingFrame(GetNthClientInitiatedBidirectionalStreamId(0),
                               quic::QUIC_RST_ACKNOWLEDGEMENT)
          .AddRstStreamFrame(GetNthClientInitiatedBidirectionalStreamId(0),
                             quic::QUIC_RST_ACKNOWLEDGEMENT)
          .Build());
  quic_data.AddRead(ASYNC, server_maker_.Packet(1)
                               .AddMaxStreamsFrame(/*control_frame_id=*/1,
                                                   /*stream_count=*/52,
                                                   /*unidirectional=*/false)
                               .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();
  const size_t kMaxOpenStreams = GetMaxAllowedOutgoingBidirectionalStreams();
  std::vector<QuicChromiumClientStream*> streams;
  for (size_t i = 0; i < kMaxOpenStreams; i++) {
    QuicChromiumClientStream* stream =
        QuicChromiumClientSessionPeer::CreateOutgoingStream(session_.get());
    EXPECT_TRUE(stream);
    streams.push_back(stream);
  }

  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      session_->CreateHandle(destination_);
  TestCompletionCallback callback;
  ASSERT_EQ(
      ERR_IO_PENDING,
      handle->RequestStream(/*requires_confirmation=*/false,
                            callback.callback(), TRAFFIC_ANNOTATION_FOR_TESTS));

  // Close a stream and ensure I can now open a new one.
  quic::QuicStreamId stream_id = streams[0]->id();
  session_->ResetStream(stream_id, quic::QUIC_RST_ACKNOWLEDGEMENT);
  quic::QuicRstStreamFrame rst1(quic::kInvalidControlFrameId, stream_id,
                                quic::QUIC_STREAM_NO_ERROR, 0);
  session_->OnRstStream(rst1);
  // Pump data, bringing in the max-stream-id
  base::RunLoop().RunUntilIdle();
  ASSERT_TRUE(callback.have_result());
  EXPECT_THAT(callback.WaitForResult(), IsOk());
  EXPECT_TRUE(handle->ReleaseStream() != nullptr);
}

TEST_P(QuicChromiumClientSessionTest, GoAwayReceived) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  // After receiving a GoAway, I should no longer be able to create outgoing
  // streams.
  session_->OnHttp3GoAway(0);
  EXPECT_EQ(nullptr, QuicChromiumClientSessionPeer::CreateOutgoingStream(
                         session_.get()));
}

TEST_P(QuicChromiumClientSessionTest,
       RequestStreamAfterGoAwayReturnsRetryableError) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  std::unique_ptr<QuicChromiumClientSession::Handle> handle_before_goaway =
      session_->CreateHandle(destination_);
  std::unique_ptr<QuicChromiumClientSession::Handle>
      handle_before_goaway_and_close = session_->CreateHandle(destination_);

  session_->OnHttp3GoAway(0);

  TestCompletionCallback callback1;
  EXPECT_THAT(handle_before_goaway->RequestStream(
                  /*requires_confirmation=*/false, callback1.callback(),
                  TRAFFIC_ANNOTATION_FOR_TESTS),
              IsError(ERR_QUIC_GOAWAY_REQUEST_CAN_BE_RETRIED));

  // A handle created after `OnHttp3GoAway()` also preserves GOAWAY state.
  std::unique_ptr<QuicChromiumClientSession::Handle> handle_after_goaway =
      session_->CreateHandle(destination_);
  TestCompletionCallback callback2;
  EXPECT_THAT(handle_after_goaway->RequestStream(
                  /*requires_confirmation=*/false, callback2.callback(),
                  TRAFFIC_ANNOTATION_FOR_TESTS),
              IsError(ERR_QUIC_GOAWAY_REQUEST_CAN_BE_RETRIED));

  // Closing the connection after a valid GOAWAY keeps
  // `was_http3_goaway_received_` on pre-existing handles.
  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  session_->connection()->CloseConnection(
      quic::QUIC_NO_ERROR, "Graceful shutdown",
      quic::ConnectionCloseBehavior::SILENT_CLOSE);
  TestCompletionCallback callback3;
  EXPECT_THAT(handle_before_goaway_and_close->RequestStream(
                  /*requires_confirmation=*/false, callback3.callback(),
                  TRAFFIC_ANNOTATION_FOR_TESTS),
              IsError(ERR_QUIC_GOAWAY_REQUEST_CAN_BE_RETRIED));
}

TEST_P(QuicChromiumClientSessionTest,
       RequestStreamAfterGoAwayWithKillSwitchDisabledReturnsConnectionClosed) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kQuicRetryPreStreamRequestsOnHttp3GoAway);

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      session_->CreateHandle(destination_);
  session_->OnHttp3GoAway(0);

  TestCompletionCallback callback;
  EXPECT_THAT(
      handle->RequestStream(/*requires_confirmation=*/false,
                            callback.callback(), TRAFFIC_ANNOTATION_FOR_TESTS),
      IsError(ERR_CONNECTION_CLOSED));
}

TEST_P(QuicChromiumClientSessionTest,
       RequestStreamWhenGoingAwayWithoutGoAwayReturnsConnectionClosed) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      session_->CreateHandle(destination_);
  session_->SetGoingAwayForTesting(true);

  TestCompletionCallback callback;
  EXPECT_THAT(
      handle->RequestStream(/*requires_confirmation=*/false,
                            callback.callback(), TRAFFIC_ANNOTATION_FOR_TESTS),
      IsError(ERR_CONNECTION_CLOSED));
}

TEST_P(QuicChromiumClientSessionTest, CloseGoingAwaySessionWhenIdle) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.Packet(2)
                                      .AddConnectionCloseFrame(
                                          quic::QUIC_PEER_GOING_AWAY,
                                          "Going away with no active streams")
                                      .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  session_->OnHttp3GoAway(0);
  // Closing is posted asynchronously so GOAWAY handling completes first.
  EXPECT_TRUE(session_->connection()->connected());

  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !session_->connection()->connected(); }));
  EXPECT_EQ(quic::QUIC_PEER_GOING_AWAY, session_->error());
  quic_data.ExpectAllWriteDataConsumed();
}

TEST_P(QuicChromiumClientSessionTest,
       CloseGoingAwaySessionWhenLastStreamCloses) {
  const quic::QuicStreamId stream_id_0 =
      GetNthClientInitiatedBidirectionalStreamId(0);
  const quic::QuicStreamId stream_id_1 =
      GetNthClientInitiatedBidirectionalStreamId(1);
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(2)
          .AddStopSendingFrame(stream_id_0, quic::QUIC_RST_ACKNOWLEDGEMENT)
          .AddRstStreamFrame(stream_id_0, quic::QUIC_RST_ACKNOWLEDGEMENT)
          .Build());
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(3)
          .AddStopSendingFrame(stream_id_1, quic::QUIC_RST_ACKNOWLEDGEMENT)
          .AddRstStreamFrame(stream_id_1, quic::QUIC_RST_ACKNOWLEDGEMENT)
          .Build());
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.Packet(4)
                                      .AddConnectionCloseFrame(
                                          quic::QUIC_PEER_GOING_AWAY,
                                          "Going away with no active streams")
                                      .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  QuicChromiumClientStream* stream_0 =
      QuicChromiumClientSessionPeer::CreateOutgoingStream(session_.get());
  ASSERT_TRUE(stream_0);
  EXPECT_EQ(stream_id_0, stream_0->id());

  QuicChromiumClientStream* stream_1 =
      QuicChromiumClientSessionPeer::CreateOutgoingStream(session_.get());
  ASSERT_TRUE(stream_1);
  EXPECT_EQ(stream_id_1, stream_1->id());

  // GOAWAY for a later stream ID leaves existing streams active, so the
  // session must remain open until all of them close.
  session_->OnHttp3GoAway(GetNthClientInitiatedBidirectionalStreamId(2));
  // Flush pending tasks to assert that the session stays connected.
  RunUntilIdle();
  EXPECT_TRUE(session_->connection()->connected());
  EXPECT_EQ(2u, session_->GetNumActiveStreams());

  // Closing the first stream leaves one active stream, so the session stays
  // open.
  session_->ResetStream(stream_id_0, quic::QUIC_RST_ACKNOWLEDGEMENT);
  quic::QuicRstStreamFrame rst_0(quic::kInvalidControlFrameId, stream_id_0,
                                 quic::QUIC_STREAM_NO_ERROR, 0);
  session_->OnRstStream(rst_0);
  EXPECT_EQ(1u, session_->GetNumActiveStreams());
  // Flush pending tasks to assert that the session stays connected.
  RunUntilIdle();
  EXPECT_TRUE(session_->connection()->connected());

  // Closing the last active stream triggers asynchronous connection close.
  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  session_->ResetStream(stream_id_1, quic::QUIC_RST_ACKNOWLEDGEMENT);
  quic::QuicRstStreamFrame rst_1(quic::kInvalidControlFrameId, stream_id_1,
                                 quic::QUIC_STREAM_NO_ERROR, 0);
  session_->OnRstStream(rst_1);
  EXPECT_EQ(0u, session_->GetNumActiveStreams());

  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !session_->connection()->connected(); }));
  EXPECT_EQ(quic::QUIC_PEER_GOING_AWAY, session_->error());
  quic_data.ExpectAllWriteDataConsumed();
}

TEST_P(QuicChromiumClientSessionTest,
       GoingAwayIdleSessionNotClosedWhenFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kQuicCloseGoingAwayIdleSessions);

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  session_->OnHttp3GoAway(0);
  // Flush pending tasks to assert that the idle session stays connected.
  RunUntilIdle();
  EXPECT_TRUE(session_->connection()->connected());
  quic_data.ExpectAllWriteDataConsumed();
}

TEST_P(QuicChromiumClientSessionTest,
       MarkGoingAwaySetsGoingAwayAndClosesWhenIdle) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.Packet(2)
                                      .AddConnectionCloseFrame(
                                          quic::QUIC_PEER_GOING_AWAY,
                                          "Going away with no active streams")
                                      .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      session_->CreateHandle(destination_);

  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  session_->MarkGoingAway();
  EXPECT_TRUE(
      QuicChromiumClientSessionPeer::GetSessionGoingAway(session_.get()));
  EXPECT_TRUE(session_->local_going_away());
  EXPECT_TRUE(handle->LocalGoingAway());

  TestCompletionCallback callback;
  EXPECT_THAT(
      handle->RequestStream(/*requires_confirmation=*/false,
                            callback.callback(), TRAFFIC_ANNOTATION_FOR_TESTS),
      IsError(ERR_CONNECTION_CLOSED));

  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !session_->connection()->connected(); }));
  EXPECT_EQ(quic::QUIC_PEER_GOING_AWAY, session_->error());
  session_.reset();
  EXPECT_TRUE(handle->LocalGoingAway());
  quic_data.ExpectAllWriteDataConsumed();
}

TEST_P(QuicChromiumClientSessionTest,
       MarkGoingAwayCancelsPendingStreamRequests) {
  base::HistogramTester histogram_tester;
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(2)
          .AddStreamsBlockedFrame(/*control_frame_id=*/1, /*stream_count=*/50,
                                  /*unidirectional=*/false)
          .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();
  const size_t kMaxOpenStreams = GetMaxAllowedOutgoingBidirectionalStreams();
  for (size_t i = 0; i < kMaxOpenStreams; i++) {
    EXPECT_TRUE(
        QuicChromiumClientSessionPeer::CreateOutgoingStream(session_.get()));
  }

  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      session_->CreateHandle(destination_);
  TestCompletionCallback callback;
  ASSERT_THAT(
      handle->RequestStream(/*requires_confirmation=*/false,
                            callback.callback(), TRAFFIC_ANNOTATION_FOR_TESTS),
      IsError(ERR_IO_PENDING));

  session_->MarkGoingAway();
  EXPECT_THAT(callback.WaitForResult(), IsError(ERR_CONNECTION_CLOSED));
  // Active streams remain open, so the session stays connected, while new
  // handshake confirmation checks reject the going-away session.
  EXPECT_TRUE(session_->connection()->connected());
  EXPECT_EQ(kMaxOpenStreams, session_->GetNumActiveStreams());
  TestCompletionCallback confirm_callback;
  EXPECT_THAT(
      session_->WaitForHandshakeConfirmation(confirm_callback.callback()),
      IsError(ERR_CONNECTION_CLOSED));
  quic_data.ExpectAllWriteDataConsumed();

  // Closing the session later must not count the already-canceled pending
  // stream request as aborted.
  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  session_->CloseSessionOnError(ERR_ABORTED, quic::QUIC_INTERNAL_ERROR,
                                quic::ConnectionCloseBehavior::SILENT_CLOSE);
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.AbortedPendingStreamRequests", 0, 1);
}

TEST_P(QuicChromiumClientSessionTest,
       MarkGoingAwayCancelsRequestWaitingForConfirmation) {
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.Packet(2)
                                      .AddConnectionCloseFrame(
                                          quic::QUIC_PEER_GOING_AWAY,
                                          "Going away with no active streams")
                                      .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();
  ASSERT_FALSE(session_->OneRttKeysAvailable());

  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      session_->CreateHandle(destination_);
  TestCompletionCallback callback;
  ASSERT_THAT(
      handle->RequestStream(/*requires_confirmation=*/true, callback.callback(),
                            TRAFFIC_ANNOTATION_FOR_TESTS),
      IsError(ERR_IO_PENDING));

  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  session_->MarkGoingAway();
  EXPECT_THAT(callback.WaitForResult(), IsError(ERR_CONNECTION_CLOSED));
  EXPECT_FALSE(session_->connection()->connected());
  quic_data.ExpectAllWriteDataConsumed();
}

TEST_P(QuicChromiumClientSessionTest,
       MalformedGoAwayClosesConnectionWithoutRetryableError) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(2)
          .AddConnectionCloseFrame(quic::QUIC_HTTP_GOAWAY_INVALID_STREAM_ID,
                                   "GOAWAY with invalid stream ID")
          .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      session_->CreateHandle(destination_);

  // Stream ID 1 is not a client-initiated bidirectional stream ID, so
  // `QuicSpdySession::OnHttp3GoAway()` closes the connection with
  // `QUIC_HTTP_GOAWAY_INVALID_STREAM_ID`.
  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  session_->OnHttp3GoAway(/*id=*/1);

  EXPECT_FALSE(session_->connection()->connected());
  EXPECT_FALSE(session_->http3_goaway_received());
  EXPECT_FALSE(handle->Http3GoAwayReceived());

  TestCompletionCallback callback;
  EXPECT_THAT(
      handle->RequestStream(/*requires_confirmation=*/false,
                            callback.callback(), TRAFFIC_ANNOTATION_FOR_TESTS),
      IsError(ERR_CONNECTION_CLOSED));
}

TEST_P(QuicChromiumClientSessionTest, GoAwayCancelsPendingStreamRequests) {
  base::HistogramTester histogram_tester;
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(2)
          .AddStreamsBlockedFrame(/*control_frame_id=*/1, /*stream_count=*/50,
                                  /*unidirectional=*/false)
          .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();
  const size_t kMaxOpenStreams = GetMaxAllowedOutgoingBidirectionalStreams();
  for (size_t i = 0; i < kMaxOpenStreams; i++) {
    EXPECT_TRUE(
        QuicChromiumClientSessionPeer::CreateOutgoingStream(session_.get()));
  }

  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      session_->CreateHandle(destination_);
  TestCompletionCallback callback;
  ASSERT_THAT(
      handle->RequestStream(/*requires_confirmation=*/false,
                            callback.callback(), TRAFFIC_ANNOTATION_FOR_TESTS),
      IsError(ERR_IO_PENDING));

  session_->OnHttp3GoAway(0);
  EXPECT_THAT(callback.WaitForResult(),
              IsError(ERR_QUIC_GOAWAY_REQUEST_CAN_BE_RETRIED));
  // `Net.QuicSession.AbortedPendingStreamRequests` is only recorded on session
  // close, not on GOAWAY.
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.AbortedPendingStreamRequests", 0);
}

TEST_P(QuicChromiumClientSessionTest,
       GoAwayCancelsRequestWaitingForConfirmation) {
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.Packet(2)
                                      .AddConnectionCloseFrame(
                                          quic::QUIC_PEER_GOING_AWAY,
                                          "Going away with no active streams")
                                      .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();
  ASSERT_FALSE(session_->OneRttKeysAvailable());

  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      session_->CreateHandle(destination_);
  TestCompletionCallback callback;
  ASSERT_THAT(
      handle->RequestStream(/*requires_confirmation=*/true, callback.callback(),
                            TRAFFIC_ANNOTATION_FOR_TESTS),
      IsError(ERR_IO_PENDING));

  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  session_->OnHttp3GoAway(0);
  EXPECT_THAT(callback.WaitForResult(),
              IsError(ERR_QUIC_GOAWAY_REQUEST_CAN_BE_RETRIED));
}

// A GOAWAY that arrives after the handshake is confirmed but before the posted
// confirmation callback runs fails the stream request with the retryable
// error.
TEST_P(QuicChromiumClientSessionTest,
       GoAwayAfterConfirmationPostedReturnsRetryableError) {
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();
  ASSERT_FALSE(session_->OneRttKeysAvailable());

  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      session_->CreateHandle(destination_);
  TestCompletionCallback callback;
  ASSERT_THAT(
      handle->RequestStream(/*requires_confirmation=*/true, callback.callback(),
                            TRAFFIC_ANNOTATION_FOR_TESTS),
      IsError(ERR_IO_PENDING));

  // Posts the confirmation callback, which runs after the GOAWAY.
  crypto_client_stream_factory_.last_stream()
      ->NotifySessionOneRttKeyAvailable();
  session_->OnHttp3GoAway(0);
  EXPECT_THAT(callback.WaitForResult(),
              IsError(ERR_QUIC_GOAWAY_REQUEST_CAN_BE_RETRIED));
}

// Same as above, but the session also closes before the posted confirmation
// callback runs, so the handle uses its cached GOAWAY state.
TEST_P(QuicChromiumClientSessionTest,
       GoAwayAndCloseAfterConfirmationPostedReturnsRetryableError) {
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();
  ASSERT_FALSE(session_->OneRttKeysAvailable());

  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      session_->CreateHandle(destination_);
  TestCompletionCallback callback;
  ASSERT_THAT(
      handle->RequestStream(/*requires_confirmation=*/true, callback.callback(),
                            TRAFFIC_ANNOTATION_FOR_TESTS),
      IsError(ERR_IO_PENDING));

  crypto_client_stream_factory_.last_stream()
      ->NotifySessionOneRttKeyAvailable();
  session_->OnHttp3GoAway(0);
  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  session_->connection()->CloseConnection(
      quic::QUIC_NO_ERROR, "Graceful shutdown",
      quic::ConnectionCloseBehavior::SILENT_CLOSE);
  ASSERT_FALSE(handle->IsConnected());
  EXPECT_THAT(callback.WaitForResult(),
              IsError(ERR_QUIC_GOAWAY_REQUEST_CAN_BE_RETRIED));
}

TEST_P(QuicChromiumClientSessionTest,
       WaitForHandshakeConfirmationAfterGoAwayReturnsRetryableError) {
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();
  ASSERT_FALSE(session_->OneRttKeysAvailable());

  session_->OnHttp3GoAway(0);

  TestCompletionCallback callback;
  EXPECT_THAT(session_->WaitForHandshakeConfirmation(callback.callback()),
              IsError(ERR_QUIC_GOAWAY_REQUEST_CAN_BE_RETRIED));
}

// A malformed GOAWAY following a valid one closes the connection, but requests
// that have not been sent remain safe to retry, so the handle keeps reporting
// the retryable error.
TEST_P(QuicChromiumClientSessionTest,
       MalformedGoAwayAfterValidGoAwayKeepsRetryableError) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(2)
          .AddConnectionCloseFrame(
              quic::QUIC_HTTP_GOAWAY_ID_LARGER_THAN_PREVIOUS,
              "GOAWAY received with ID 4 greater than previously received ID 0")
          .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      session_->CreateHandle(destination_);

  session_->OnHttp3GoAway(/*id=*/0);
  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  session_->OnHttp3GoAway(/*id=*/4);

  EXPECT_FALSE(session_->connection()->connected());
  EXPECT_TRUE(handle->Http3GoAwayReceived());

  TestCompletionCallback callback;
  EXPECT_THAT(
      handle->RequestStream(/*requires_confirmation=*/false,
                            callback.callback(), TRAFFIC_ANNOTATION_FOR_TESTS),
      IsError(ERR_QUIC_GOAWAY_REQUEST_CAN_BE_RETRIED));
}

TEST_P(QuicChromiumClientSessionTest,
       ConnectionCloseRecordsAbortedPendingStreamRequests) {
  base::HistogramTester histogram_tester;
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(2)
          .AddStreamsBlockedFrame(/*control_frame_id=*/1, /*stream_count=*/50,
                                  /*unidirectional=*/false)
          .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();
  const size_t kMaxOpenStreams = GetMaxAllowedOutgoingBidirectionalStreams();
  for (size_t i = 0; i < kMaxOpenStreams; i++) {
    EXPECT_TRUE(
        QuicChromiumClientSessionPeer::CreateOutgoingStream(session_.get()));
  }

  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      session_->CreateHandle(destination_);
  TestCompletionCallback callback;
  ASSERT_THAT(
      handle->RequestStream(/*requires_confirmation=*/false,
                            callback.callback(), TRAFFIC_ANNOTATION_FOR_TESTS),
      IsError(ERR_IO_PENDING));

  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  session_->connection()->CloseConnection(
      quic::QUIC_NO_ERROR, "Graceful shutdown",
      quic::ConnectionCloseBehavior::SILENT_CLOSE);
  EXPECT_THAT(callback.WaitForResult(), IsError(ERR_CONNECTION_CLOSED));
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.AbortedPendingStreamRequests", /*sample=*/1,
      /*expected_bucket_count=*/1);
}

// A session that QuicSessionPool activates before the handshake is confirmed,
// and that is then closed while still unconfirmed, records the activation and
// the close.
TEST_P(QuicChromiumClientSessionTest, ClosedBeforeConfirmationAfterActivation) {
  VerifyClosedBeforeConfirmationAfterActivation(kIpEndPoint,
                                                ADDRESS_FAMILY_IPV4, "IPv4");
}

// Same as above, but the peer address is IPv6.
TEST_P(QuicChromiumClientSessionTest,
       ClosedBeforeConfirmationAfterActivationIPv6) {
  VerifyClosedBeforeConfirmationAfterActivation(
      IPEndPoint(IPAddress::IPv6Localhost(), kServerPort), ADDRESS_FAMILY_IPV6,
      "IPv6");
}

// Same as above, but when the peer address family is unspecified, the
// activation histogram records ADDRESS_FAMILY_UNSPECIFIED and the
// family-specific close histograms are not recorded.
TEST_P(QuicChromiumClientSessionTest,
       ClosedBeforeConfirmationAfterActivationUnspecifiedAddressFamily) {
  base::HistogramTester histogram_tester;
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();
  ASSERT_FALSE(session_->OneRttKeysAvailable());

  quic::test::QuicConnectionPeer::SetDirectPeerAddress(
      session_->connection(), quic::QuicSocketAddress());
  session_->OnActivated();
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.ActivatedBeforeConfirmation.AddressFamily",
      ADDRESS_FAMILY_UNSPECIFIED, 1);

  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  session_->connection()->CloseConnection(
      quic::QUIC_INTERNAL_ERROR, "Close before confirmation",
      quic::ConnectionCloseBehavior::SILENT_CLOSE);

  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.ActivatedBeforeConfirmation.AddressFamily",
      ADDRESS_FAMILY_UNSPECIFIED, 1);
  EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                  "Net.QuicSession.ClosedBeforeConfirmation."),
              testing::IsEmpty());
}

// A session that was activated before confirmation but is closed after the
// handshake was confirmed records the activation only.
TEST_P(QuicChromiumClientSessionTest,
       ClosedAfterConfirmationRecordsActivationOnly) {
  base::HistogramTester histogram_tester;
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();
  ASSERT_FALSE(session_->OneRttKeysAvailable());
  session_->OnActivated();

  crypto_client_stream_factory_.last_stream()
      ->NotifySessionOneRttKeyAvailable();
  ASSERT_TRUE(session_->OneRttKeysAvailable());

  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  session_->connection()->CloseConnection(
      quic::QUIC_INTERNAL_ERROR, "Close after confirmation",
      quic::ConnectionCloseBehavior::SILENT_CLOSE);

  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.ActivatedBeforeConfirmation.AddressFamily",
      ADDRESS_FAMILY_IPV4, 1);
  EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                  "Net.QuicSession.ClosedBeforeConfirmation."),
              testing::IsEmpty());
}

// A session that is activated after the handshake was confirmed records
// neither the activation nor the close.
TEST_P(QuicChromiumClientSessionTest, ActivatedAfterConfirmationNotRecorded) {
  base::HistogramTester histogram_tester;

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();
  ASSERT_TRUE(session_->OneRttKeysAvailable());
  session_->OnActivated();

  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  session_->connection()->CloseConnection(
      quic::QUIC_INTERNAL_ERROR, "Close after confirmation",
      quic::ConnectionCloseBehavior::SILENT_CLOSE);

  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.ActivatedBeforeConfirmation.AddressFamily", 0);
  EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                  "Net.QuicSession.ClosedBeforeConfirmation."),
              testing::IsEmpty());
}

// A session whose CryptoConnect() completed with 0-RTT keys but that was never
// activated, as when its attempt is discarded in favor of an existing session,
// records neither the activation nor the close. Only the existing
// unconfirmed-handshake metrics record the close.
TEST_P(QuicChromiumClientSessionTest,
       ClosedBeforeConfirmationWithoutActivation) {
  base::HistogramTester histogram_tester;
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();
  ASSERT_FALSE(session_->OneRttKeysAvailable());

  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  session_->connection()->CloseConnection(
      quic::QUIC_INTERNAL_ERROR, "Close before confirmation",
      quic::ConnectionCloseBehavior::SILENT_CLOSE);

  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.ActivatedBeforeConfirmation.AddressFamily", 0);
  EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                  "Net.QuicSession.ClosedBeforeConfirmation."),
              testing::IsEmpty());
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.ConnectionClose.HandshakeNotConfirmed.Reason", 1);
}

TEST_P(QuicChromiumClientSessionTest, CanPool) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  // Load a cert that is valid for:
  //   www.example.org
  //   mail.example.org
  //   www.example.com

  ProofVerifyDetailsChromium details;
  details.cert_verify_result.verified_cert =
      ImportCertFromFile(GetTestCertsDirectory(), "spdy_pooling.pem");
  ASSERT_TRUE(details.cert_verify_result.verified_cert.get());

  CompleteCryptoHandshake();
  session_->OnProofVerifyDetailsAvailable(details);

  EXPECT_TRUE(session_->CanPool(
      "www.example.org",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
                     SessionUsage::kDestination, SocketTag(),
                     NetworkAnonymizationKey(), SecureDnsPolicy::kAllow,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/false,
                     handles::kInvalidNetworkHandle)));
  EXPECT_FALSE(session_->CanPool(
      "www.example.org",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
                     SessionUsage::kDestination, SocketTag(),
                     NetworkAnonymizationKey(), SecureDnsPolicy::kAllow,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/false,
                     /*target_network=*/1)));
  EXPECT_FALSE(session_->CanPool(
      "www.example.org",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_ENABLED, ProxyChain::Direct(),
                     SessionUsage::kDestination, SocketTag(),
                     NetworkAnonymizationKey(), SecureDnsPolicy::kAllow,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/false,
                     handles::kInvalidNetworkHandle)));
  EXPECT_FALSE(session_->CanPool(
      "www.example.org",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
                     SessionUsage::kDestination, SocketTag(),
                     NetworkAnonymizationKey(), SecureDnsPolicy::kDisable,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/false,
                     handles::kInvalidNetworkHandle)));
#if BUILDFLAG(IS_ANDROID)
  SocketTag tag1(SocketTag::UNSET_UID, 0x12345678);
  SocketTag tag2(getuid(), 0x87654321);
  EXPECT_FALSE(session_->CanPool(
      "www.example.org",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
                     SessionUsage::kDestination, tag1,
                     NetworkAnonymizationKey(), SecureDnsPolicy::kAllow,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/false,
                     handles::kInvalidNetworkHandle)));
  EXPECT_FALSE(session_->CanPool(
      "www.example.org",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
                     SessionUsage::kDestination, tag2,
                     NetworkAnonymizationKey(), SecureDnsPolicy::kAllow,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/false,
                     handles::kInvalidNetworkHandle)));
#endif
  EXPECT_FALSE(session_->CanPool(
      "www.example.org",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED,
                     ProxyChain::FromSchemeHostAndPort(ProxyServer::SCHEME_QUIC,
                                                       "bar", 443),
                     SessionUsage::kDestination, SocketTag(),
                     NetworkAnonymizationKey(), SecureDnsPolicy::kAllow,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/false,
                     handles::kInvalidNetworkHandle)));
  // Note that this isn't a session key we would actually use because if the
  // session usage is `kProxy` then `disable_cert_verification_network_fetches`
  // should be true to prevent possible deadlocks, but we use it here for
  // testing.
  EXPECT_FALSE(session_->CanPool(
      "www.example.org",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
                     SessionUsage::kProxy, SocketTag(),
                     NetworkAnonymizationKey(), SecureDnsPolicy::kAllow,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/false,
                     handles::kInvalidNetworkHandle)));

  EXPECT_TRUE(session_->CanPool(
      "mail.example.org",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
                     SessionUsage::kDestination, SocketTag(),
                     NetworkAnonymizationKey(), SecureDnsPolicy::kAllow,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/false,
                     handles::kInvalidNetworkHandle)));
  EXPECT_TRUE(session_->CanPool(
      "mail.example.com",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
                     SessionUsage::kDestination, SocketTag(),
                     NetworkAnonymizationKey(), SecureDnsPolicy::kAllow,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/false,
                     handles::kInvalidNetworkHandle)));
  EXPECT_FALSE(session_->CanPool(
      "mail.google.com",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
                     SessionUsage::kDestination, SocketTag(),
                     NetworkAnonymizationKey(), SecureDnsPolicy::kAllow,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/false,
                     handles::kInvalidNetworkHandle)));

  const SchemefulSite kSiteFoo(GURL("http://foo.test/"));

  // Check that NetworkAnonymizationKey is respected when feature is enabled.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        features::kPartitionConnectionsByNetworkIsolationKey);
    EXPECT_TRUE(session_->CanPool(
        "mail.example.com",
        QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
                       SessionUsage::kDestination, SocketTag(),
                       NetworkAnonymizationKey::CreateSameSite(kSiteFoo),
                       SecureDnsPolicy::kAllow,
                       /*require_dns_https_alpn=*/false,
                       /*disable_cert_verification_network_fetches=*/false,
                       handles::kInvalidNetworkHandle)));
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(
        features::kPartitionConnectionsByNetworkIsolationKey);
    EXPECT_FALSE(session_->CanPool(
        "mail.example.com",
        QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
                       SessionUsage::kDestination, SocketTag(),
                       NetworkAnonymizationKey::CreateSameSite(kSiteFoo),
                       SecureDnsPolicy::kAllow,
                       /*require_dns_https_alpn=*/false,
                       /*disable_cert_verification_network_fetches=*/false,
                       handles::kInvalidNetworkHandle)));
  }

  EXPECT_FALSE(session_->CanPool(
      "www.example.org",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
                     SessionUsage::kDestination, SocketTag(),
                     NetworkAnonymizationKey(), SecureDnsPolicy::kDisable,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/false,
                     handles::kInvalidNetworkHandle)));
  EXPECT_FALSE(session_->CanPool(
      "www.example.org",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
                     SessionUsage::kDestination, SocketTag(),
                     NetworkAnonymizationKey(), SecureDnsPolicy::kAllow,
                     /*require_dns_https_alpn=*/true,
                     /*disable_cert_verification_network_fetches=*/false,
                     handles::kInvalidNetworkHandle)));
  EXPECT_FALSE(session_->CanPool(
      "www.example.org",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
                     SessionUsage::kDestination, SocketTag(),
                     NetworkAnonymizationKey(), SecureDnsPolicy::kAllow,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/true,
                     handles::kInvalidNetworkHandle)));
}

// Much as above, but uses a non-empty NetworkAnonymizationKey.
TEST_P(QuicChromiumClientSessionTest, CanPoolWithNetworkAnonymizationKey) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kPartitionConnectionsByNetworkIsolationKey);

  SchemefulSite site_foo(GURL("http://foo.test/"));
  SchemefulSite site_bar(GURL("http://bar.test/"));
  const auto kNetworkAnonymizationKey1 =
      NetworkAnonymizationKey::CreateSameSite(std::move(site_foo));
  const auto kNetworkAnonymizationKey2 =
      NetworkAnonymizationKey::CreateSameSite(std::move(site_bar));

  session_key_ = QuicSessionKey(
      kServerHostname, kServerPort, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
      SessionUsage::kDestination, SocketTag(), kNetworkAnonymizationKey1,
      SecureDnsPolicy::kAllow,
      /*require_dns_https_alpn=*/false,
      /*disable_cert_verification_network_fetches=*/false,
      handles::kInvalidNetworkHandle);

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  // Load a cert that is valid for:
  //   www.example.org
  //   mail.example.org
  //   www.example.com

  ProofVerifyDetailsChromium details;
  details.cert_verify_result.verified_cert =
      ImportCertFromFile(GetTestCertsDirectory(), "spdy_pooling.pem");
  ASSERT_TRUE(details.cert_verify_result.verified_cert.get());

  CompleteCryptoHandshake();
  session_->OnProofVerifyDetailsAvailable(details);

  EXPECT_TRUE(session_->CanPool(
      "www.example.org",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
                     SessionUsage::kDestination, SocketTag(),
                     kNetworkAnonymizationKey1, SecureDnsPolicy::kAllow,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/false,
                     handles::kInvalidNetworkHandle)));
  EXPECT_FALSE(session_->CanPool(
      "www.example.org",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_ENABLED, ProxyChain::Direct(),
                     SessionUsage::kDestination, SocketTag(),
                     kNetworkAnonymizationKey1, SecureDnsPolicy::kAllow,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/false,
                     handles::kInvalidNetworkHandle)));
  EXPECT_FALSE(session_->CanPool(
      "www.example.org",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED,
                     ProxyChain::FromSchemeHostAndPort(ProxyServer::SCHEME_QUIC,
                                                       "bar", 443),
                     SessionUsage::kDestination, SocketTag(),
                     kNetworkAnonymizationKey1, SecureDnsPolicy::kAllow,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/false,
                     handles::kInvalidNetworkHandle)));
  // Note that this isn't a session key we would actually use because if the
  // session usage is `kProxy` then `disable_cert_verification_network_fetches`
  // should be true to prevent possible deadlocks, but we use it here for
  // testing.
  EXPECT_FALSE(session_->CanPool(
      "www.example.org",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
                     SessionUsage::kProxy, SocketTag(),
                     kNetworkAnonymizationKey1, SecureDnsPolicy::kAllow,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/false,
                     handles::kInvalidNetworkHandle)));
#if BUILDFLAG(IS_ANDROID)
  SocketTag tag1(SocketTag::UNSET_UID, 0x12345678);
  SocketTag tag2(getuid(), 0x87654321);
  EXPECT_FALSE(session_->CanPool(
      "www.example.org",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
                     SessionUsage::kDestination, tag1,
                     kNetworkAnonymizationKey1, SecureDnsPolicy::kAllow,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/false,
                     handles::kInvalidNetworkHandle)));
  EXPECT_FALSE(session_->CanPool(
      "www.example.org",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
                     SessionUsage::kDestination, tag2,
                     kNetworkAnonymizationKey1, SecureDnsPolicy::kAllow,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/false,
                     handles::kInvalidNetworkHandle)));
#endif
  EXPECT_TRUE(session_->CanPool(
      "mail.example.org",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
                     SessionUsage::kDestination, SocketTag(),
                     kNetworkAnonymizationKey1, SecureDnsPolicy::kAllow,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/false,
                     handles::kInvalidNetworkHandle)));
  EXPECT_TRUE(session_->CanPool(
      "mail.example.com",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
                     SessionUsage::kDestination, SocketTag(),
                     kNetworkAnonymizationKey1, SecureDnsPolicy::kAllow,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/false,
                     handles::kInvalidNetworkHandle)));
  EXPECT_FALSE(session_->CanPool(
      "mail.google.com",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
                     SessionUsage::kDestination, SocketTag(),
                     kNetworkAnonymizationKey1, SecureDnsPolicy::kAllow,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/false,
                     handles::kInvalidNetworkHandle)));

  EXPECT_FALSE(session_->CanPool(
      "mail.example.com",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
                     SessionUsage::kDestination, SocketTag(),
                     kNetworkAnonymizationKey2, SecureDnsPolicy::kAllow,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/false,
                     handles::kInvalidNetworkHandle)));
  EXPECT_FALSE(session_->CanPool(
      "mail.example.com",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
                     SessionUsage::kDestination, SocketTag(),
                     NetworkAnonymizationKey(), SecureDnsPolicy::kAllow,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/false,
                     handles::kInvalidNetworkHandle)));

  EXPECT_FALSE(session_->CanPool(
      "www.example.org",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
                     SessionUsage::kDestination, SocketTag(),
                     kNetworkAnonymizationKey1, SecureDnsPolicy::kDisable,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/false,
                     handles::kInvalidNetworkHandle)));
  EXPECT_FALSE(session_->CanPool(
      "www.example.org",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
                     SessionUsage::kDestination, SocketTag(),
                     kNetworkAnonymizationKey1, SecureDnsPolicy::kAllow,
                     /*require_dns_https_alpn=*/true,
                     /*disable_cert_verification_network_fetches=*/false,
                     handles::kInvalidNetworkHandle)));
  EXPECT_FALSE(session_->CanPool(
      "www.example.org",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
                     SessionUsage::kDestination, SocketTag(),
                     kNetworkAnonymizationKey1, SecureDnsPolicy::kAllow,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/true,
                     handles::kInvalidNetworkHandle)));
}

// The PKP tests depend on ScopedKeyPinningStateChromeDefaults and
// KeyPinningStateChrome which are only available when the builtin pin list is
// compiled in. We could also make a separate version of these tests that use
// the dynamic PKP path for testing on cronet, but it's not really worth the
// effort, especially since this is only a temporary state. Once PKP refactor
// is complete and pinning is only done in cert verification, then these tests
// can just configure the mock cert verifier to test the desired pkp results.
#if BUILDFLAG(CHROME_KEY_PINNING_SUPPORTED)
TEST_P(QuicChromiumClientSessionTest, ConnectionNotPooledWithDifferentPin) {
  base::test::ScopedFeatureList scoped_feature_list_;
  scoped_feature_list_.InitAndEnableFeature(
      net::features::kStaticKeyPinningEnforcement);
  // Configure the TransportSecurityStateSource so that kPreloadedPKPHost will
  // have static PKP pins set.
  ScopedKeyPinningStateChromeDefaults scoped_key_pinning_enable;

  // |net::test_default::kHSTSSource| defines pins for kPreloadedPKPHost.
  // (This hostname must be in the spdy_pooling.pem SAN.)
  const char kPreloadedPKPHost[] = "www.example.org";
  // A hostname without any static state.  (This hostname isn't in
  // spdy_pooling.pem SAN, but that's okay because the
  // ProofVerifyDetailsChromium are faked.)
  const char kNoPinsHost[] = "no-pkp.example.org";

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();

  transport_security_state_->ReinitializePinningForTesting();

  ProofVerifyDetailsChromium details;
  details.cert_verify_result.verified_cert =
      ImportCertFromFile(GetTestCertsDirectory(), "spdy_pooling.pem");
  details.cert_verify_result.is_issued_by_known_root = true;
  uint8_t bad_pin = 3;
  details.cert_verify_result.public_key_hashes.push_back(
      GetTestHashValue(bad_pin));

  ASSERT_TRUE(details.cert_verify_result.verified_cert.get());

  CompleteCryptoHandshake();
  session_->OnProofVerifyDetailsAvailable(details);
  QuicChromiumClientSessionPeer::SetHostname(session_.get(), kNoPinsHost);

  EXPECT_FALSE(session_->CanPool(
      kPreloadedPKPHost,
      QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
                     SessionUsage::kDestination, SocketTag(),
                     NetworkAnonymizationKey(), SecureDnsPolicy::kAllow,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/false,
                     handles::kInvalidNetworkHandle)));
}

TEST_P(QuicChromiumClientSessionTest, ConnectionPooledWithMatchingPin) {
  ScopedKeyPinningStateChromeDefaults scoped_key_pinning_enable;

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();

  transport_security_state_->ReinitializePinningForTesting();

  ProofVerifyDetailsChromium details;
  details.cert_verify_result.verified_cert =
      ImportCertFromFile(GetTestCertsDirectory(), "spdy_pooling.pem");
  details.cert_verify_result.is_issued_by_known_root = true;
  std::optional<HashValue> primary_pin = HashValue::FromString(
      "sha256/Nn8jk5By4Vkq6BeOVZ7R7AC6XUUBZsWmUbJR1f1Y5FY=");
  ASSERT_TRUE(primary_pin.has_value());
  details.cert_verify_result.public_key_hashes.push_back(
      primary_pin->sha256hashvalue());

  ASSERT_TRUE(details.cert_verify_result.verified_cert.get());

  CompleteCryptoHandshake();
  session_->OnProofVerifyDetailsAvailable(details);
  QuicChromiumClientSessionPeer::SetHostname(session_.get(), "www.example.org");

  EXPECT_TRUE(session_->CanPool(
      "mail.example.org",
      QuicSessionKey("foo", 1234, PRIVACY_MODE_DISABLED, ProxyChain::Direct(),
                     SessionUsage::kDestination, SocketTag(),
                     NetworkAnonymizationKey(), SecureDnsPolicy::kAllow,
                     /*require_dns_https_alpn=*/false,
                     /*disable_cert_verification_network_fetches=*/false,
                     handles::kInvalidNetworkHandle)));
}
#endif  // BUILDFLAG(CHROME_KEY_PINNING_SUPPORTED)

TEST_P(QuicChromiumClientSessionTest, MigrateToSocket) {
  quic::QuicConnectionId cid_on_new_path =
      quic::test::TestConnectionId(12345678);
  MockQuicData quic_data(version_);
  int packet_num = 1;
  int peer_packet_num = 1;
  socket_data_.reset();
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddWrite(ASYNC,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  quic_data.AddRead(ASYNC, server_maker_.Packet(peer_packet_num++)
                               .AddNewConnectionIdFrame(cid_on_new_path,
                                                        /*sequence_number=*/1u,
                                                        /*retire_prior_to=*/0u)
                               .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  // Make new connection ID available after handshake completion.
  quic_data.Resume();
  base::RunLoop().RunUntilIdle();

  char data[] = "ABCD";
  MockQuicData quic_data2(version_);
  client_maker_.set_connection_id(cid_on_new_path);
  quic_data2.AddRead(SYNCHRONOUS, ERR_IO_PENDING);
  quic_data2.AddWrite(SYNCHRONOUS,
                      client_maker_.Packet(packet_num++)
                          .AddAckFrame(/*first_received=*/1,
                                       /*largest_received=*/peer_packet_num - 1,
                                       /*smallest_received=*/1)
                          .AddPingFrame()
                          .Build());
  quic_data2.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(packet_num++)
          .AddStreamFrame(GetNthClientInitiatedBidirectionalStreamId(0), false,
                          std::string_view(data))
          .Build());
  quic_data2.AddSocketDataToFactory(&socket_factory_);
  // Create connected socket.
  std::unique_ptr<DatagramClientSocket> new_socket =
      socket_factory_.CreateDatagramClientSocket(DatagramSocket::RANDOM_BIND,
                                                 handles::kInvalidNetworkHandle,
                                                 NetLog::Get(), NetLogSource());
  EXPECT_THAT(new_socket->Connect(kIpEndPoint), IsOk());

  // Create reader and writer.
  auto new_reader = std::make_unique<QuicChromiumPacketReader>(
      std::move(new_socket), &clock_, session_.get(),
      kQuicYieldAfterPacketsRead,
      quic::QuicTime::Delta::FromMilliseconds(
          kQuicYieldAfterDurationMilliseconds),
      net_log_with_source_);
  new_reader->StartReading();
  std::unique_ptr<QuicChromiumPacketWriter> new_writer(
      CreateQuicChromiumPacketWriter(new_reader->socket(), session_.get()));

  IPEndPoint peer_address;
  new_reader->socket()->GetPeerAddress(&peer_address);
  base::HistogramTester histogram_tester;
  // Migrate session.
  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  EXPECT_CALL(*session_, RegisterQuicConnectionClosePayload());
  auto migration_context = std::make_unique<QuicMigrationAttemptContext>(
      QuicMigrationAttemptCause::kOnNetworkDisconnected,
      session_->GetCurrentNetwork(), session_->GetCurrentNetwork(),
      ToQuicSocketAddress(peer_address), std::move(new_reader),
      std::move(new_writer), session_->CreateSessionAliveCallback(),
      /*is_google_host=*/false);
  EXPECT_TRUE(session_->CommitMigration(std::move(migration_context)));
  histogram_tester.ExpectUniqueSample("Net.Quic.Migration.Attempt.Eligible",
                                      true, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.Eligible.ByTrigger.OnNetworkDisconnected",
      true, 1);
  histogram_tester.ExpectTotalCount("Net.Quic.Migration.Attempt.FailureReason",
                                    0);
  // Spin message loop to complete migration.
  base::RunLoop().RunUntilIdle();

  // Write data to session.
  QuicChromiumClientStream* stream =
      QuicChromiumClientSessionPeer::CreateOutgoingStream(session_.get());
  quic::test::QuicStreamPeer::SendBuffer(stream).SaveStreamData(data);
  quic::test::QuicStreamPeer::SetStreamBytesWritten(4, stream);
  session_->WritevData(stream->id(), 4, 0, quic::NO_FIN,
                       quic::NOT_RETRANSMISSION,
                       quic::ENCRYPTION_FORWARD_SECURE);

  EXPECT_TRUE(quic_data2.AllReadDataConsumed());
  EXPECT_TRUE(quic_data2.AllWriteDataConsumed());
}

TEST_P(QuicChromiumClientSessionTest, MigrateToSocketMaxReaders) {
  MockQuicData quic_data(version_);
  socket_data_.reset();
  int packet_num = 1;
  int peer_packet_num = 1;
  quic::QuicConnectionId next_cid = quic::QuicUtils::CreateRandomConnectionId(
      quiche::QuicheRandom::GetInstance());
  uint64_t next_cid_sequence_number = 1u;
  quic_data.AddWrite(SYNCHRONOUS,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC,
                    server_maker_.Packet(peer_packet_num++)
                        .AddNewConnectionIdFrame(
                            next_cid, next_cid_sequence_number,
                            /*retire_prior_to=*/next_cid_sequence_number - 1)
                        .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  // Make connection ID available for the first migration.
  quic_data.Resume();

  /* Migration succeeds when maximum number of readers is not reached.*/
  for (size_t i = 0; i < kMaxReadersPerQuicSession - 1; ++i) {
    MockQuicData quic_data2(version_);
    client_maker_.set_connection_id(next_cid);
    quic_data2.AddWrite(
        SYNCHRONOUS, client_maker_.Packet(packet_num++)
                         .AddAckFrame(/*first_received=*/1,
                                      /*largest_received=*/peer_packet_num - 1,
                                      /*smallest_received=*/1)
                         .AddPingFrame()
                         .Build());
    quic_data2.AddRead(ASYNC, ERR_IO_PENDING);
    quic_data2.AddWrite(
        ASYNC, client_maker_.Packet(packet_num++)
                   .AddRetireConnectionIdFrame(
                       /*sequence_number=*/next_cid_sequence_number - 1)
                   .Build());
    next_cid = quic::QuicUtils::CreateRandomConnectionId(
        quiche::QuicheRandom::GetInstance());
    ++next_cid_sequence_number;
    quic_data2.AddRead(ASYNC,
                       server_maker_.Packet(peer_packet_num++)
                           .AddNewConnectionIdFrame(
                               next_cid, next_cid_sequence_number,
                               /*retire_prior_to=*/next_cid_sequence_number - 1)
                           .Build());
    quic_data2.AddRead(SYNCHRONOUS, ERR_IO_PENDING);  // Hanging read.
    quic_data2.AddSocketDataToFactory(&socket_factory_);

    // Create connected socket.
    std::unique_ptr<DatagramClientSocket> new_socket =
        socket_factory_.CreateDatagramClientSocket(
            DatagramSocket::RANDOM_BIND, handles::kInvalidNetworkHandle,
            NetLog::Get(), NetLogSource());
    EXPECT_THAT(new_socket->Connect(kIpEndPoint), IsOk());

    // Create reader and writer.
    auto new_reader = std::make_unique<QuicChromiumPacketReader>(
        std::move(new_socket), &clock_, session_.get(),
        kQuicYieldAfterPacketsRead,
        quic::QuicTime::Delta::FromMilliseconds(
            kQuicYieldAfterDurationMilliseconds),
        net_log_with_source_);
    new_reader->StartReading();
    std::unique_ptr<QuicChromiumPacketWriter> new_writer(
        CreateQuicChromiumPacketWriter(new_reader->socket(), session_.get()));

    IPEndPoint peer_address;
    new_reader->socket()->GetPeerAddress(&peer_address);
    // Migrate session.
    EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
    EXPECT_CALL(*session_, RegisterQuicConnectionClosePayload());
    auto migration_context = std::make_unique<QuicMigrationAttemptContext>(
        QuicMigrationAttemptCause::kUnknown, session_->GetCurrentNetwork(),
        session_->GetCurrentNetwork(), ToQuicSocketAddress(peer_address),
        std::move(new_reader), std::move(new_writer),
        session_->CreateSessionAliveCallback(),
        /*is_google_host=*/false);
    EXPECT_TRUE(session_->CommitMigration(std::move(migration_context)));
    // Spin message loop to complete migration.
    base::RunLoop().RunUntilIdle();
    EXPECT_CALL(*session_, RegisterQuicConnectionClosePayload());
    alarm_factory_.FireAlarm(
        quic::test::QuicConnectionPeer::GetRetirePeerIssuedConnectionIdAlarm(
            session_->connection()));
    // Make new connection ID available for subsequent migration.
    quic_data2.Resume();
    base::RunLoop().RunUntilIdle();
    EXPECT_TRUE(quic_data2.AllReadDataConsumed());
    EXPECT_TRUE(quic_data2.AllWriteDataConsumed());
  }

  /* Migration fails when maximum number of readers is reached.*/
  MockQuicData quic_data2(version_);
  quic_data2.AddRead(SYNCHRONOUS, ERR_IO_PENDING);  // Hanging read.
  quic_data2.AddSocketDataToFactory(&socket_factory_);
  // Create connected socket.
  std::unique_ptr<DatagramClientSocket> new_socket =
      socket_factory_.CreateDatagramClientSocket(DatagramSocket::RANDOM_BIND,
                                                 handles::kInvalidNetworkHandle,
                                                 NetLog::Get(), NetLogSource());
  EXPECT_THAT(new_socket->Connect(kIpEndPoint), IsOk());

  // Create reader and writer.
  auto new_reader = std::make_unique<QuicChromiumPacketReader>(
      std::move(new_socket), &clock_, session_.get(),
      kQuicYieldAfterPacketsRead,
      quic::QuicTime::Delta::FromMilliseconds(
          kQuicYieldAfterDurationMilliseconds),
      net_log_with_source_);
  new_reader->StartReading();
  std::unique_ptr<QuicChromiumPacketWriter> new_writer(
      CreateQuicChromiumPacketWriter(new_reader->socket(), session_.get()));

  base::HistogramTester histogram_tester;
  IPEndPoint peer_address;
  new_reader->socket()->GetPeerAddress(&peer_address);
  auto migration_context = std::make_unique<QuicMigrationAttemptContext>(
      QuicMigrationAttemptCause::kUnknown, session_->GetCurrentNetwork(),
      session_->GetCurrentNetwork(), ToQuicSocketAddress(peer_address),
      std::move(new_reader), std::move(new_writer),
      session_->CreateSessionAliveCallback(),
      /*is_google_host=*/false);
  EXPECT_FALSE(session_->CommitMigration(std::move(migration_context)));
  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.Ineligible",
      QuicMigrationAttemptIneligibleReason::kTooManyPacketReaders, 1);
  EXPECT_TRUE(quic_data2.AllReadDataConsumed());
  EXPECT_TRUE(quic_data2.AllWriteDataConsumed());
}

TEST_P(QuicChromiumClientSessionTest, MigrateToSocketReadError) {
  MockQuicData quic_data(version_);
  socket_data_.reset();
  int packet_num = 1;
  int peer_packet_num = 1;

  quic::QuicConnectionId cid_on_new_path =
      quic::test::TestConnectionId(12345678);
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddWrite(ASYNC,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  quic_data.AddRead(ASYNC, server_maker_.Packet(peer_packet_num++)
                               .AddNewConnectionIdFrame(cid_on_new_path,
                                                        /*sequence_number=*/1u,
                                                        /*retire_prior_to=*/0u)
                               .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_NETWORK_CHANGED);

  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  // Make new connection ID available after handshake completion.
  quic_data.Resume();
  base::RunLoop().RunUntilIdle();

  MockQuicData quic_data2(version_);
  client_maker_.set_connection_id(cid_on_new_path);
  quic_data2.AddWrite(SYNCHRONOUS,
                      client_maker_.Packet(packet_num++)
                          .AddAckFrame(/*first_received=*/1,
                                       /*largest_received=*/peer_packet_num - 1,
                                       /*smallest_received=*/1)
                          .AddPingFrame()
                          .Build());
  quic_data2.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data2.AddRead(ASYNC, server_maker_.Packet(1).AddPingFrame().Build());
  quic_data2.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data2.AddRead(ASYNC, ERR_NETWORK_CHANGED);
  quic_data2.AddSocketDataToFactory(&socket_factory_);

  // Create connected socket.
  std::unique_ptr<DatagramClientSocket> new_socket =
      socket_factory_.CreateDatagramClientSocket(DatagramSocket::RANDOM_BIND,
                                                 handles::kInvalidNetworkHandle,
                                                 NetLog::Get(), NetLogSource());
  EXPECT_THAT(new_socket->Connect(kIpEndPoint), IsOk());

  // Create reader and writer.
  auto new_reader = std::make_unique<QuicChromiumPacketReader>(
      std::move(new_socket), &clock_, session_.get(),
      kQuicYieldAfterPacketsRead,
      quic::QuicTime::Delta::FromMilliseconds(
          kQuicYieldAfterDurationMilliseconds),
      net_log_with_source_);
  new_reader->StartReading();
  std::unique_ptr<QuicChromiumPacketWriter> new_writer(
      CreateQuicChromiumPacketWriter(new_reader->socket(), session_.get()));

  IPEndPoint peer_address;
  new_reader->socket()->GetPeerAddress(&peer_address);
  // Store old socket and migrate session.
  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  EXPECT_CALL(*session_, RegisterQuicConnectionClosePayload());
  auto migration_context = std::make_unique<QuicMigrationAttemptContext>(
      QuicMigrationAttemptCause::kUnknown, session_->GetCurrentNetwork(),
      session_->GetCurrentNetwork(), ToQuicSocketAddress(peer_address),
      std::move(new_reader), std::move(new_writer),
      session_->CreateSessionAliveCallback(),
      /*is_google_host=*/false);
  EXPECT_TRUE(session_->CommitMigration(std::move(migration_context)));
  // Spin message loop to complete migration.
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(
      quic::test::QuicConnectionPeer::GetRetirePeerIssuedConnectionIdAlarm(
          session_->connection())
          ->IsSet());

  // Read error on old socket does not impact session.
  quic_data.Resume();
  EXPECT_TRUE(session_->connection()->connected());
  quic_data2.Resume();

  // Read error on new socket causes session close.
  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  EXPECT_TRUE(session_->connection()->connected());
  quic_data2.Resume();
  EXPECT_FALSE(session_->connection()->connected());

  EXPECT_TRUE(quic_data.AllReadDataConsumed());
  EXPECT_TRUE(quic_data.AllWriteDataConsumed());
  EXPECT_TRUE(quic_data2.AllReadDataConsumed());
  EXPECT_TRUE(quic_data2.AllWriteDataConsumed());
}

TEST_P(QuicChromiumClientSessionTest, MigrateToSocketNoConnectionId) {
  MockQuicData quic_data(version_);
  int packet_num = 1;
  socket_data_.reset();
  quic_data.AddWrite(SYNCHRONOUS,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  MockRead reads[] = {MockRead(SYNCHRONOUS, ERR_IO_PENDING, 0)};
  SequencedSocketData socket_data(reads, base::span<MockWrite>());
  auto migration_context = CreateMigrationAttemptContext(
      QuicMigrationAttemptCause::kOnNetworkDisconnected, &socket_data);

  base::HistogramTester histogram_tester;
  // Migrate session without receiving a new connection ID.
  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  EXPECT_CALL(*session_, RegisterQuicConnectionClosePayload());
  EXPECT_FALSE(session_->CommitMigration(std::move(migration_context)));

  histogram_tester.ExpectUniqueSample("Net.Quic.Migration.Attempt.Eligible",
                                      false, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.Eligible.ByTrigger.OnNetworkDisconnected",
      false, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.FailureReason",
      QuicMigrationAttemptFailureReason::kNoUnusedConnectionId, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.FailureReason.ByTrigger."
      "OnNetworkDisconnected",
      QuicMigrationAttemptFailureReason::kNoUnusedConnectionId, 1);
}

TEST_P(QuicChromiumClientSessionTest,
       MaybeCancelSpecificInFlightProbe_InFlightAttemptFails) {
  quic::QuicConnectionId cid_on_new_path =
      quic::test::TestConnectionId(12345678);
  MockQuicData quic_data(version_);
  int packet_num = 1;
  int peer_packet_num = 1;
  socket_data_.reset();
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddWrite(ASYNC,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  quic_data.AddRead(ASYNC, server_maker_.Packet(peer_packet_num++)
                               .AddNewConnectionIdFrame(cid_on_new_path,
                                                        /*sequence_number=*/1u,
                                                        /*retire_prior_to=*/0u)
                               .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  // Make new connection ID available after handshake completion.
  quic_data.Resume();
  base::RunLoop().RunUntilIdle();

  MockRead reads[] = {MockRead(SYNCHRONOUS, ERR_IO_PENDING, 0)};
  MockWrite writes[] = {MockWrite(SYNCHRONOUS, ERR_IO_PENDING, 1)};
  SequencedSocketData socket_data(reads, writes);
  auto context = CreateMigrationAttemptContext(
      QuicMigrationAttemptCause::kOnNetworkMadeDefault, &socket_data);

  IPEndPoint local_address;
  context->reader()->socket()->GetLocalAddress(&local_address);
  handles::NetworkHandle target_network = context->target_network();
  quic::QuicSocketAddress target_peer_address = context->target_peer_address();

  auto path_validation_context = std::make_unique<
      QuicChromiumClientSession::QuicChromiumPathValidationContext>(
      ToQuicSocketAddress(local_address), std::move(context));

  session_->connection()->ValidatePath(
      std::move(path_validation_context),
      std::make_unique<QuicChromiumClientSession::
                           ConnectionMigrationValidationResultDelegate>(
          session_.get()),
      quic::PathValidationReason::kConnectionMigration);

  base::HistogramTester histogram_tester;
  session_->MaybeCancelSpecificInFlightProbe(
      target_network, target_peer_address,
      ProbingCancellationReason::kWriterError,
      /*superseded_cause=*/std::nullopt);

  histogram_tester.ExpectUniqueSample("Net.Quic.Migration.Attempt.Eligible",
                                      false, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.Eligible.ByTrigger.OnNetworkMadeDefault",
      false, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.FailureReason",
      QuicMigrationAttemptFailureReason::kProbeWriteError, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.FailureReason.ByTrigger.OnNetworkMadeDefault",
      QuicMigrationAttemptFailureReason::kProbeWriteError, 1);
  histogram_tester.ExpectTotalCount(
      "Net.Quic.Migration.Attempt.SpuriousOutcome", 0);
  histogram_tester.ExpectTotalCount(
      "Net.Quic.Migration.Attempt.UnclassifiedOutcome", 0);
}

// A probe that cannot even be started because the connection has no unused
// connection ID must be attributed to kNoUnusedConnectionId, not to the
// kProbeUnknownFailure catch-all. QuicConnection::ValidatePath() takes an early
// return in this case and invokes the result delegate directly, without going
// through QuicPathValidator.
TEST_P(QuicChromiumClientSessionTest, ProbingFailsWithNoUnusedConnectionId) {
  MockQuicData quic_data(version_);
  int packet_num = 1;
  socket_data_.reset();
  quic_data.AddWrite(SYNCHRONOUS,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  // Note: unlike MaybeCancelSpecificInFlightProbe_InFlightAttemptFails above,
  // the server never sends a NEW_CONNECTION_ID frame, so there is no unused
  // connection ID to consume for the alternative path.
  ASSERT_FALSE(session_->connection()->HasUnusedConnectionId());

  MockRead reads[] = {MockRead(SYNCHRONOUS, ERR_IO_PENDING, 0)};
  SequencedSocketData socket_data(reads, base::span<MockWrite>());
  auto context = CreateMigrationAttemptContext(
      QuicMigrationAttemptCause::kOnNetworkMadeDefault, &socket_data);

  IPEndPoint local_address;
  context->reader()->socket()->GetLocalAddress(&local_address);

  auto path_validation_context = std::make_unique<
      QuicChromiumClientSession::QuicChromiumPathValidationContext>(
      ToQuicSocketAddress(local_address), std::move(context));

  base::HistogramTester histogram_tester;
  // ValidatePath() fails the validation synchronously.
  session_->connection()->ValidatePath(
      std::move(path_validation_context),
      std::make_unique<QuicChromiumClientSession::
                           ConnectionMigrationValidationResultDelegate>(
          session_.get()),
      quic::PathValidationReason::kConnectionMigration);

  histogram_tester.ExpectUniqueSample("Net.Quic.Migration.Attempt.Eligible",
                                      false, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.Eligible.ByTrigger.OnNetworkMadeDefault",
      false, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.FailureReason",
      QuicMigrationAttemptFailureReason::kNoUnusedConnectionId, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.FailureReason.ByTrigger.OnNetworkMadeDefault",
      QuicMigrationAttemptFailureReason::kNoUnusedConnectionId, 1);
  histogram_tester.ExpectTotalCount(
      "Net.Quic.Migration.Attempt.SpuriousOutcome", 0);
  histogram_tester.ExpectTotalCount(
      "Net.Quic.Migration.Attempt.UnclassifiedOutcome", 0);
}

TEST_P(QuicChromiumClientSessionTest,
       MaybeCancelSpecificInFlightProbe_IneligibleReason) {
  quic::QuicConnectionId cid_on_new_path =
      quic::test::TestConnectionId(12345678);
  MockQuicData quic_data(version_);
  int packet_num = 1;
  int peer_packet_num = 1;
  socket_data_.reset();
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddWrite(ASYNC,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  quic_data.AddRead(ASYNC, server_maker_.Packet(peer_packet_num++)
                               .AddNewConnectionIdFrame(cid_on_new_path,
                                                        /*sequence_number=*/1u,
                                                        /*retire_prior_to=*/0u)
                               .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  // Make new connection ID available after handshake completion.
  quic_data.Resume();
  base::RunLoop().RunUntilIdle();

  MockRead reads[] = {MockRead(SYNCHRONOUS, ERR_IO_PENDING, 0)};
  MockWrite writes[] = {MockWrite(SYNCHRONOUS, ERR_IO_PENDING, 1)};
  SequencedSocketData socket_data(reads, writes);
  auto context = CreateMigrationAttemptContext(
      QuicMigrationAttemptCause::kOnNetworkMadeDefault, &socket_data);

  IPEndPoint local_address;
  context->reader()->socket()->GetLocalAddress(&local_address);
  handles::NetworkHandle target_network = context->target_network();
  quic::QuicSocketAddress target_peer_address = context->target_peer_address();

  auto path_validation_context = std::make_unique<
      QuicChromiumClientSession::QuicChromiumPathValidationContext>(
      ToQuicSocketAddress(local_address), std::move(context));

  session_->connection()->ValidatePath(
      std::move(path_validation_context),
      std::make_unique<QuicChromiumClientSession::
                           ConnectionMigrationValidationResultDelegate>(
          session_.get()),
      quic::PathValidationReason::kConnectionMigration);

  base::HistogramTester histogram_tester;
  session_->MaybeCancelSpecificInFlightProbe(
      target_network, target_peer_address,
      ProbingCancellationReason::kNetworkDisconnected,
      /*superseded_cause=*/std::nullopt);

  histogram_tester.ExpectTotalCount("Net.Quic.Migration.Attempt.Eligible", 0);
  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.Ineligible",
      QuicMigrationAttemptIneligibleReason::kDisconnectedDuringProbing, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.Ineligible.ByTrigger.OnNetworkMadeDefault",
      QuicMigrationAttemptIneligibleReason::kDisconnectedDuringProbing, 1);
  histogram_tester.ExpectTotalCount("Net.Quic.Migration.Attempt.FailureReason",
                                    0);
  histogram_tester.ExpectTotalCount(
      "Net.Quic.Migration.Attempt.SpuriousOutcome", 0);
  histogram_tester.ExpectTotalCount(
      "Net.Quic.Migration.Attempt.UnclassifiedOutcome", 0);
}

TEST_P(QuicChromiumClientSessionTest,
       MaybeCancelSpecificInFlightProbe_SupersededReason) {
  quic::QuicConnectionId cid_on_new_path =
      quic::test::TestConnectionId(12345678);
  MockQuicData quic_data(version_);
  int packet_num = 1;
  int peer_packet_num = 1;
  socket_data_.reset();
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddWrite(ASYNC,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  quic_data.AddRead(ASYNC, server_maker_.Packet(peer_packet_num++)
                               .AddNewConnectionIdFrame(cid_on_new_path,
                                                        /*sequence_number=*/1u,
                                                        /*retire_prior_to=*/0u)
                               .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  // Make new connection ID available after handshake completion.
  quic_data.Resume();
  base::RunLoop().RunUntilIdle();

  MockRead reads[] = {MockRead(SYNCHRONOUS, ERR_IO_PENDING, 0)};
  MockWrite writes[] = {MockWrite(SYNCHRONOUS, ERR_IO_PENDING, 1)};
  SequencedSocketData socket_data(reads, writes);
  auto context = CreateMigrationAttemptContext(
      QuicMigrationAttemptCause::kOnNetworkMadeDefault, &socket_data);

  IPEndPoint local_address;
  context->reader()->socket()->GetLocalAddress(&local_address);
  handles::NetworkHandle target_network = context->target_network();
  quic::QuicSocketAddress target_peer_address = context->target_peer_address();

  auto path_validation_context = std::make_unique<
      QuicChromiumClientSession::QuicChromiumPathValidationContext>(
      ToQuicSocketAddress(local_address), std::move(context));

  session_->connection()->ValidatePath(
      std::move(path_validation_context),
      std::make_unique<QuicChromiumClientSession::
                           ConnectionMigrationValidationResultDelegate>(
          session_.get()),
      quic::PathValidationReason::kConnectionMigration);

  base::HistogramTester histogram_tester;
  session_->MaybeCancelSpecificInFlightProbe(
      target_network, target_peer_address,
      ProbingCancellationReason::kSuperseded,
      QuicMigrationAttemptCause::kOnWriteError);

  histogram_tester.ExpectTotalCount("Net.Quic.Migration.Attempt.Eligible", 0);
  histogram_tester.ExpectUniqueSample("Net.Quic.Migration.Attempt.Superseded",
                                      QuicMigrationAttemptCause::kOnWriteError,
                                      1);
  histogram_tester.ExpectTotalCount("Net.Quic.Migration.Attempt.FailureReason",
                                    0);
  histogram_tester.ExpectTotalCount(
      "Net.Quic.Migration.Attempt.SpuriousOutcome", 0);
  histogram_tester.ExpectTotalCount(
      "Net.Quic.Migration.Attempt.UnclassifiedOutcome", 0);
}

TEST_P(QuicChromiumClientSessionTest,
       CommitMigration_CancelsInFlightProbeAsSuperseded) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kQuicAlwaysCancelPreExistingProbingOnMigration);
  config_.SetActiveConnectionIdLimitToSend(3);
  quic::QuicConnectionId cid_for_probe = quic::test::TestConnectionId(12345678);
  quic::QuicConnectionId cid_for_commit =
      quic::test::TestConnectionId(87654321);
  MockQuicData quic_data(version_);
  int packet_num = 1;
  int peer_packet_num = 1;
  socket_data_.reset();
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddWrite(ASYNC,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  quic_data.AddRead(ASYNC, server_maker_.Packet(peer_packet_num++)
                               .AddNewConnectionIdFrame(cid_for_commit,
                                                        /*sequence_number=*/1u,
                                                        /*retire_prior_to=*/0u)
                               .AddNewConnectionIdFrame(cid_for_probe,
                                                        /*sequence_number=*/2u,
                                                        /*retire_prior_to=*/0u)
                               .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  // Make both new connection IDs available after handshake completion.
  quic_data.Resume();
  base::RunLoop().RunUntilIdle();

  MockRead probe_reads[] = {MockRead(SYNCHRONOUS, ERR_IO_PENDING, 0)};
  MockWrite probe_writes[] = {MockWrite(SYNCHRONOUS, ERR_IO_PENDING, 1)};
  SequencedSocketData probe_socket_data(probe_reads, probe_writes);
  auto probe_context = CreateMigrationAttemptContext(
      QuicMigrationAttemptCause::kOnNetworkMadeDefault, &probe_socket_data);

  IPEndPoint probe_local_address;
  probe_context->reader()->socket()->GetLocalAddress(&probe_local_address);
  auto path_validation_context = std::make_unique<
      QuicChromiumClientSession::QuicChromiumPathValidationContext>(
      ToQuicSocketAddress(probe_local_address), std::move(probe_context));

  session_->connection()->ValidatePath(
      std::move(path_validation_context),
      std::make_unique<QuicChromiumClientSession::
                           ConnectionMigrationValidationResultDelegate>(
          session_.get()),
      quic::PathValidationReason::kConnectionMigration);
  ASSERT_TRUE(session_->connection()->HasPendingPathValidation());

  MockRead commit_reads[] = {MockRead(SYNCHRONOUS, ERR_IO_PENDING, 0)};
  MockWrite commit_writes[] = {MockWrite(SYNCHRONOUS, ERR_IO_PENDING, 1)};
  SequencedSocketData commit_socket_data(commit_reads, commit_writes);
  auto commit_context = CreateMigrationAttemptContext(
      QuicMigrationAttemptCause::kOnNetworkDisconnected, &commit_socket_data);

  base::HistogramTester histogram_tester;
  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  EXPECT_CALL(*session_, RegisterQuicConnectionClosePayload());
  EXPECT_TRUE(session_->CommitMigration(std::move(commit_context)));
  EXPECT_FALSE(session_->connection()->HasPendingPathValidation());

  // The in-flight probe was cancelled as superseded by OnNetworkDisconnected.
  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.Superseded",
      QuicMigrationAttemptCause::kOnNetworkDisconnected, 1);

  // The committed migration succeeded.
  histogram_tester.ExpectUniqueSample("Net.Quic.Migration.Attempt.Eligible",
                                      true, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.Eligible.ByTrigger.OnNetworkDisconnected",
      true, 1);
  histogram_tester.ExpectTotalCount("Net.Quic.Migration.Attempt.FailureReason",
                                    0);
  histogram_tester.ExpectTotalCount(
      "Net.Quic.Migration.Attempt.SpuriousOutcome", 0);
  histogram_tester.ExpectTotalCount(
      "Net.Quic.Migration.Attempt.UnclassifiedOutcome", 0);
}

TEST_P(QuicChromiumClientSessionTest,
       CommitMigration_FeatureDisabled_DoesNotCancelInFlightProbe) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kQuicAlwaysCancelPreExistingProbingOnMigration);
  config_.SetActiveConnectionIdLimitToSend(3);
  quic::QuicConnectionId cid_for_probe = quic::test::TestConnectionId(12345678);
  quic::QuicConnectionId cid_for_commit =
      quic::test::TestConnectionId(87654321);
  MockQuicData quic_data(version_);
  int packet_num = 1;
  int peer_packet_num = 1;
  socket_data_.reset();
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddWrite(ASYNC,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  quic_data.AddRead(ASYNC, server_maker_.Packet(peer_packet_num++)
                               .AddNewConnectionIdFrame(cid_for_commit,
                                                        /*sequence_number=*/1u,
                                                        /*retire_prior_to=*/0u)
                               .AddNewConnectionIdFrame(cid_for_probe,
                                                        /*sequence_number=*/2u,
                                                        /*retire_prior_to=*/0u)
                               .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  // Make both new connection IDs available after handshake completion.
  quic_data.Resume();
  base::RunLoop().RunUntilIdle();

  MockRead probe_reads[] = {MockRead(SYNCHRONOUS, ERR_IO_PENDING, 0)};
  MockWrite probe_writes[] = {MockWrite(SYNCHRONOUS, ERR_IO_PENDING, 1)};
  SequencedSocketData probe_socket_data(probe_reads, probe_writes);
  auto probe_context = CreateMigrationAttemptContext(
      QuicMigrationAttemptCause::kOnNetworkMadeDefault, &probe_socket_data);

  IPEndPoint probe_local_address;
  probe_context->reader()->socket()->GetLocalAddress(&probe_local_address);
  auto path_validation_context = std::make_unique<
      QuicChromiumClientSession::QuicChromiumPathValidationContext>(
      ToQuicSocketAddress(probe_local_address), std::move(probe_context));

  session_->connection()->ValidatePath(
      std::move(path_validation_context),
      std::make_unique<QuicChromiumClientSession::
                           ConnectionMigrationValidationResultDelegate>(
          session_.get()),
      quic::PathValidationReason::kConnectionMigration);
  ASSERT_TRUE(session_->connection()->HasPendingPathValidation());

  MockRead commit_reads[] = {MockRead(SYNCHRONOUS, ERR_IO_PENDING, 0)};
  MockWrite commit_writes[] = {MockWrite(SYNCHRONOUS, ERR_IO_PENDING, 1)};
  SequencedSocketData commit_socket_data(commit_reads, commit_writes);
  auto commit_context = CreateMigrationAttemptContext(
      QuicMigrationAttemptCause::kOnNetworkDisconnected, &commit_socket_data);

  base::HistogramTester histogram_tester;
  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  EXPECT_CALL(*session_, RegisterQuicConnectionClosePayload());
  EXPECT_TRUE(session_->CommitMigration(std::move(commit_context)));
  // When the feature is disabled, CommitMigration does not cancel the in-flight
  // probe.
  EXPECT_TRUE(session_->connection()->HasPendingPathValidation());

  histogram_tester.ExpectTotalCount("Net.Quic.Migration.Attempt.Superseded", 0);

  histogram_tester.ExpectUniqueSample("Net.Quic.Migration.Attempt.Eligible",
                                      true, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.Eligible.ByTrigger.OnNetworkDisconnected",
      true, 1);
  histogram_tester.ExpectTotalCount("Net.Quic.Migration.Attempt.FailureReason",
                                    0);
  histogram_tester.ExpectTotalCount(
      "Net.Quic.Migration.Attempt.SpuriousOutcome", 0);
  histogram_tester.ExpectTotalCount(
      "Net.Quic.Migration.Attempt.UnclassifiedOutcome", 0);
}

TEST_P(QuicChromiumClientSessionTest, PathValidationFailure_RetryTimeout) {
  quic::QuicConnectionId cid_on_new_path =
      quic::test::TestConnectionId(12345678);
  MockQuicData quic_data(version_);
  int packet_num = 1;
  int peer_packet_num = 1;
  socket_data_.reset();
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddWrite(ASYNC,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  quic_data.AddRead(ASYNC, server_maker_.Packet(peer_packet_num++)
                               .AddNewConnectionIdFrame(cid_on_new_path,
                                                        /*sequence_number=*/1u,
                                                        /*retire_prior_to=*/0u)
                               .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  // Make new connection ID available after handshake completion.
  quic_data.Resume();
  base::RunLoop().RunUntilIdle();

  MockRead reads[] = {MockRead(SYNCHRONOUS, ERR_IO_PENDING, 0)};
  MockWrite writes[] = {MockWrite(SYNCHRONOUS, ERR_IO_PENDING, 1)};
  SequencedSocketData socket_data(reads, writes);
  auto context = CreateMigrationAttemptContext(
      QuicMigrationAttemptCause::kOnNetworkMadeDefault, &socket_data);

  IPEndPoint local_address;
  context->reader()->socket()->GetLocalAddress(&local_address);

  auto path_validation_context = std::make_unique<
      QuicChromiumClientSession::QuicChromiumPathValidationContext>(
      ToQuicSocketAddress(local_address), std::move(context));

  session_->connection()->ValidatePath(
      std::move(path_validation_context),
      std::make_unique<QuicChromiumClientSession::
                           ConnectionMigrationValidationResultDelegate>(
          session_.get()),
      quic::PathValidationReason::kConnectionMigration);

  base::HistogramTester histogram_tester;
  session_->connection()->CancelPathValidation(quic::PathValidationFailure{
      quic::PathValidationFailure::Reason::kRetryTimeout});

  histogram_tester.ExpectUniqueSample("Net.Quic.Migration.Attempt.Eligible",
                                      false, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.Eligible.ByTrigger.OnNetworkMadeDefault",
      false, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.FailureReason",
      QuicMigrationAttemptFailureReason::kProbeTimeout, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.FailureReason.ByTrigger.OnNetworkMadeDefault",
      QuicMigrationAttemptFailureReason::kProbeTimeout, 1);
  histogram_tester.ExpectTotalCount(
      "Net.Quic.Migration.Attempt.SpuriousOutcome", 0);
  histogram_tester.ExpectTotalCount(
      "Net.Quic.Migration.Attempt.UnclassifiedOutcome", 0);
}

TEST_P(QuicChromiumClientSessionTest, RetransmittableOnWireTimeout) {
  migrate_session_early_v2_ = true;

  MockQuicData quic_data(version_);
  int packet_num = 1;
  quic_data.AddWrite(SYNCHRONOUS,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  quic_data.AddWrite(SYNCHRONOUS,
                     client_maker_.Packet(packet_num++).AddPingFrame().Build());

  quic_data.AddRead(
      ASYNC, server_maker_.Packet(1).AddAckFrame(1, packet_num - 1, 1).Build());

  quic_data.AddWrite(SYNCHRONOUS,
                     client_maker_.Packet(packet_num++).AddPingFrame().Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();

  // Open a stream since the connection only sends PINGs to keep a
  // retransmittable packet on the wire if there's an open stream.
  EXPECT_TRUE(
      QuicChromiumClientSessionPeer::CreateOutgoingStream(session_.get()));

  quic::test::QuicTestAlarmProxy alarm(
      quic::test::QuicConnectionPeer::GetPingAlarm(session_->connection()));
  EXPECT_FALSE(alarm.IsSet());

  // Send PING, which will be ACKed by the server. After the ACK, there will be
  // no retransmittable packets on the wire, so the alarm should be set.
  session_->connection()->SendPing();
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(alarm.IsSet());
  EXPECT_EQ(
      clock_.ApproximateNow() + quic::QuicTime::Delta::FromMilliseconds(200),
      alarm.deadline());

  // Advance clock and simulate the alarm firing. This should cause a PING to be
  // sent.
  clock_.AdvanceTime(quic::QuicTime::Delta::FromMilliseconds(200));
  alarm.Fire();
  base::RunLoop().RunUntilIdle();

  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  quic_data.Resume();
  EXPECT_TRUE(quic_data.AllReadDataConsumed());
  EXPECT_TRUE(quic_data.AllWriteDataConsumed());
}

// Regression test for https://crbug.com/1043531.
TEST_P(QuicChromiumClientSessionTest, ResetOnEmptyResponseHeaders) {
  MockQuicData quic_data(version_);
  int packet_num = 1;
  quic_data.AddWrite(ASYNC,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  quic_data.AddWrite(
      ASYNC,
      client_maker_.Packet(packet_num++)
          .AddStopSendingFrame(GetNthClientInitiatedBidirectionalStreamId(0),
                               quic::QUIC_STREAM_GENERAL_PROTOCOL_ERROR)
          .AddRstStreamFrame(GetNthClientInitiatedBidirectionalStreamId(0),
                             quic::QUIC_STREAM_GENERAL_PROTOCOL_ERROR)
          .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();

  ProofVerifyDetailsChromium details;
  details.cert_verify_result.verified_cert =
      ImportCertFromFile(GetTestCertsDirectory(), "spdy_pooling.pem");
  ASSERT_TRUE(details.cert_verify_result.verified_cert.get());

  CompleteCryptoHandshake();
  session_->OnProofVerifyDetailsAvailable(details);

  auto session_handle = session_->CreateHandle(destination_);
  TestCompletionCallback callback;
  EXPECT_EQ(OK, session_handle->RequestStream(/*requires_confirmation=*/false,
                                              callback.callback(),
                                              TRAFFIC_ANNOTATION_FOR_TESTS));

  auto stream_handle = session_handle->ReleaseStream();
  EXPECT_TRUE(stream_handle->IsOpen());

  auto* stream = quic::test::QuicSessionPeer::GetOrCreateStream(
      session_.get(), stream_handle->id());

  const quic::QuicHeaderList empty_response_headers;
  static_cast<quic::QuicSpdyStream*>(stream)->OnStreamHeaderList(
      /* fin = */ false, /* frame_len = */ 0, empty_response_headers);

  // QuicSpdyStream::OnStreamHeaderList() calls
  // QuicChromiumClientStream::OnInitialHeadersComplete() with the empty
  // header list, and QuicChromiumClientStream signals an error.
  quiche::HttpHeaderBlock header_block;
  int rv = stream_handle->ReadInitialHeaders(&header_block,
                                             CompletionOnceCallback());
  EXPECT_THAT(rv, IsError(net::ERR_QUIC_PROTOCOL_ERROR));

  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  base::RunLoop().RunUntilIdle();
  quic_data.Resume();
  EXPECT_TRUE(quic_data.AllReadDataConsumed());
  EXPECT_TRUE(quic_data.AllWriteDataConsumed());
}

// This test verifies that when handles::NetworkHandle is not supported and
// there is no network change, session reports to the connectivity monitor
// correctly on path degrading detection and recovery.
TEST_P(QuicChromiumClientSessionTest,
       DegradingWithoutNetworkChange_NoNetworkHandle) {
  // Add a connectivity monitor for testing.
  default_network_ = handles::kInvalidNetworkHandle;
  connectivity_monitor_ =
      std::make_unique<QuicConnectivityMonitor>(default_network_);

  Initialize();

  // Fire path degrading detection.
  session_->ReallyOnPathDegrading();
  EXPECT_EQ(1u, connectivity_monitor_->GetNumDegradingSessions());

  session_->OnForwardProgressMadeAfterPathDegrading();
  EXPECT_EQ(0u, connectivity_monitor_->GetNumDegradingSessions());

  // Fire again.
  session_->ReallyOnPathDegrading();
  EXPECT_EQ(1u, connectivity_monitor_->GetNumDegradingSessions());

  // Close the session but keep the session around, the connectivity monitor
  // will not remove the tracking immediately.
  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  session_->CloseSessionOnError(ERR_ABORTED, quic::QUIC_INTERNAL_ERROR,
                                quic::ConnectionCloseBehavior::SILENT_CLOSE);
  EXPECT_EQ(1u, connectivity_monitor_->GetNumDegradingSessions());

  // Delete the session will remove the degrading count in connectivity
  // monitor.
  session_.reset();
  EXPECT_EQ(0u, connectivity_monitor_->GetNumDegradingSessions());
}

// This test verifies that when multi-port and port migration is enabled, path
// degrading won't trigger port migration.
TEST_P(QuicChromiumClientSessionTest, DegradingWithMultiPortEnabled) {
  // Default network is always set to handles::kInvalidNetworkHandle.
  default_network_ = handles::kInvalidNetworkHandle;
  connectivity_monitor_ =
      std::make_unique<QuicConnectivityMonitor>(default_network_);
  allow_port_migration_ = true;
  auto options = config_.SendConnectionOptions();
  config_.SetClientConnectionOptions(quic::QuicTagVector{quic::kMPQC});
  config_.SetConnectionOptionsToSend(options);

  Initialize();
  EXPECT_TRUE(session_->connection()->multi_port_stats());

  session_->ReallyOnPathDegrading();
  EXPECT_EQ(1u, connectivity_monitor_->GetNumDegradingSessions());

  EXPECT_EQ(
      QuicMigrationAttemptCause::kUnknown,
      QuicChromiumClientSessionPeer::GetCurrentMigrationCause(session_.get()));
}

// This test verifies that when the handles::NetworkHandle is not supported, and
// there are speculated network change reported via OnIPAddressChange, session
// still reports to the connectivity monitor correctly on path degrading
// detection and recovery.
TEST_P(QuicChromiumClientSessionTest, DegradingWithIPAddressChange) {
  // Default network is always set to handles::kInvalidNetworkHandle.
  default_network_ = handles::kInvalidNetworkHandle;
  connectivity_monitor_ =
      std::make_unique<QuicConnectivityMonitor>(default_network_);

  Initialize();

  session_->ReallyOnPathDegrading();
  EXPECT_EQ(1u, connectivity_monitor_->GetNumDegradingSessions());

  session_->OnForwardProgressMadeAfterPathDegrading();
  EXPECT_EQ(0u, connectivity_monitor_->GetNumDegradingSessions());

  session_->ReallyOnPathDegrading();
  EXPECT_EQ(1u, connectivity_monitor_->GetNumDegradingSessions());

  // When handles::NetworkHandle is not supported, network change is notified
  // via IP address change.
  connectivity_monitor_->OnIPAddressChanged();
  EXPECT_EQ(0u, connectivity_monitor_->GetNumDegradingSessions());

  // When handles::NetworkHandle is not supported and IP address changes,
  // session either goes away or gets closed. When it goes away,
  // reporting to connectivity monitor is disabled.
  connectivity_monitor_->OnSessionGoingAwayOnIPAddressChange(session_.get());

  // Even if session detects recovery or degradation, this session is no longer
  // on the default network and connectivity monitor will not update.
  session_->OnForwardProgressMadeAfterPathDegrading();
  EXPECT_EQ(0u, connectivity_monitor_->GetNumDegradingSessions());
  session_->ReallyOnPathDegrading();
  EXPECT_EQ(0u, connectivity_monitor_->GetNumDegradingSessions());

  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  session_->CloseSessionOnError(ERR_ABORTED, quic::QUIC_INTERNAL_ERROR,
                                quic::ConnectionCloseBehavior::SILENT_CLOSE);
  EXPECT_EQ(0u, connectivity_monitor_->GetNumDegradingSessions());

  session_.reset();
  EXPECT_EQ(0u, connectivity_monitor_->GetNumDegradingSessions());
}

// This test verifies that when handles::NetworkHandle is supported but
// migration is not supported and there's no network change, session reports to
// connectivity monitor correctly on path degrading detection or recovery.
// Default network change is currently reported with valid
// handles::NetworkHandles while session's current network interface is tracked
// by |default_network_|.
TEST_P(QuicChromiumClientSessionTest,
       DegradingOnDeafultNetwork_WithoutMigration) {
  default_network_ = kDefaultNetworkForTests;
  connectivity_monitor_ =
      std::make_unique<QuicConnectivityMonitor>(default_network_);

  Initialize();

  session_->ReallyOnPathDegrading();
  EXPECT_EQ(1u, connectivity_monitor_->GetNumDegradingSessions());

  session_->OnForwardProgressMadeAfterPathDegrading();
  EXPECT_EQ(0u, connectivity_monitor_->GetNumDegradingSessions());

  session_->ReallyOnPathDegrading();
  EXPECT_EQ(1u, connectivity_monitor_->GetNumDegradingSessions());

  // Close the session but keep the session around, the connectivity monitor
  // should not remove the count immediately.
  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  session_->CloseSessionOnError(ERR_ABORTED, quic::QUIC_INTERNAL_ERROR,
                                quic::ConnectionCloseBehavior::SILENT_CLOSE);
  EXPECT_EQ(1u, connectivity_monitor_->GetNumDegradingSessions());

  // Delete the session will remove the degrading count in connectivity
  // monitor.
  session_.reset();
  EXPECT_EQ(0u, connectivity_monitor_->GetNumDegradingSessions());
}

// This test verifies that when handles::NetworkHandle is supported but
// migrations is not supported and there is network changes, session reports to
// the connectivity monitor correctly on path degrading detection or recovery.
TEST_P(QuicChromiumClientSessionTest,
       DegradingWithDeafultNetworkChange_WithoutMigration) {
  default_network_ = kDefaultNetworkForTests;
  connectivity_monitor_ =
      std::make_unique<QuicConnectivityMonitor>(default_network_);

  Initialize();

  session_->ReallyOnPathDegrading();
  EXPECT_EQ(1u, connectivity_monitor_->GetNumDegradingSessions());

  session_->OnForwardProgressMadeAfterPathDegrading();
  EXPECT_EQ(0u, connectivity_monitor_->GetNumDegradingSessions());

  session_->ReallyOnPathDegrading();
  EXPECT_EQ(1u, connectivity_monitor_->GetNumDegradingSessions());

  // Simulate the default network change.
  connectivity_monitor_->OnDefaultNetworkUpdated(kNewNetworkForTests);
  EXPECT_EQ(0u, connectivity_monitor_->GetNumDegradingSessions());
  session_->OnNetworkMadeDefault(kNewNetworkForTests);

  // Session stays on the old default network, and recovers.
  session_->OnForwardProgressMadeAfterPathDegrading();
  EXPECT_EQ(0u, connectivity_monitor_->GetNumDegradingSessions());

  // Session degrades again on the old default.
  session_->ReallyOnPathDegrading();
  EXPECT_EQ(0u, connectivity_monitor_->GetNumDegradingSessions());

  // Simulate that default network switches back to the old default.
  connectivity_monitor_->OnDefaultNetworkUpdated(kDefaultNetworkForTests);
  EXPECT_EQ(0u, connectivity_monitor_->GetNumDegradingSessions());
  session_->OnNetworkMadeDefault(kDefaultNetworkForTests);

  // Session recovers again on the (old) default.
  session_->OnForwardProgressMadeAfterPathDegrading();
  EXPECT_EQ(0u, connectivity_monitor_->GetNumDegradingSessions());

  // Session degrades again on the (old) default.
  session_->ReallyOnPathDegrading();
  EXPECT_EQ(1u, connectivity_monitor_->GetNumDegradingSessions());

  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  session_->CloseSessionOnError(ERR_ABORTED, quic::QUIC_INTERNAL_ERROR,
                                quic::ConnectionCloseBehavior::SILENT_CLOSE);
  EXPECT_EQ(1u, connectivity_monitor_->GetNumDegradingSessions());

  session_.reset();
  EXPECT_EQ(0u, connectivity_monitor_->GetNumDegradingSessions());
}

TEST_P(QuicChromiumClientSessionTest, WriteErrorDuringCryptoConnect) {
  // Add a connectivity monitor for testing.
  default_network_ = kDefaultNetworkForTests;
  connectivity_monitor_ =
      std::make_unique<QuicConnectivityMonitor>(default_network_);

  // Use unmocked crypto stream to do crypto connect.
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::COLD_START_WITH_CHLO_SENT);

  MockQuicData quic_data(version_);
  // Trigger a packet write error when sending packets in crypto connect.
  quic_data.AddWrite(SYNCHRONOUS, ERR_ADDRESS_UNREACHABLE);
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  ASSERT_THAT(session_->CryptoConnect(callback_.callback()),
              IsError(ERR_QUIC_HANDSHAKE_FAILED));
  // Verify error count is properly recorded.
  EXPECT_EQ(1u, connectivity_monitor_->GetCountForWriteErrorCode(
                    ERR_ADDRESS_UNREACHABLE));
  EXPECT_EQ(0u, connectivity_monitor_->GetCountForWriteErrorCode(
                    ERR_CONNECTION_RESET));

  // Simulate a default network change, write error stats should be reset.
  connectivity_monitor_->OnDefaultNetworkUpdated(kNewNetworkForTests);
  EXPECT_EQ(0u, connectivity_monitor_->GetCountForWriteErrorCode(
                    ERR_ADDRESS_UNREACHABLE));
}

TEST_P(QuicChromiumClientSessionTest, WriteErrorAfterHandshakeConfirmed) {
  // Add a connectivity monitor for testing.
  default_network_ = handles::kInvalidNetworkHandle;
  connectivity_monitor_ =
      std::make_unique<QuicConnectivityMonitor>(default_network_);

  MockQuicData quic_data(version_);
  int packet_num = 1;
  quic_data.AddWrite(SYNCHRONOUS,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  // When sending the PING packet, trigger a packet write error.
  quic_data.AddWrite(SYNCHRONOUS, ERR_CONNECTION_RESET);
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();

  // Send a ping so that client has outgoing traffic before receiving packets.
  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  session_->connection()->SendPing();

  // Verify error count is properly recorded.
  EXPECT_EQ(1u, connectivity_monitor_->GetCountForWriteErrorCode(
                    ERR_CONNECTION_RESET));
  EXPECT_EQ(0u, connectivity_monitor_->GetCountForWriteErrorCode(
                    ERR_ADDRESS_UNREACHABLE));

  connectivity_monitor_->OnIPAddressChanged();

  // If network handle is supported, IP Address change is a no-op. Otherwise it
  // clears all stats.
  size_t expected_error_count =
      NetworkChangeNotifier::AreNetworkHandlesSupported() ? 1u : 0u;
  EXPECT_EQ(
      expected_error_count,
      connectivity_monitor_->GetCountForWriteErrorCode(ERR_CONNECTION_RESET));
}

// Much like above, but checking that ECN marks are reported.
TEST_P(QuicChromiumClientSessionTest, ReportsReceivedEcn) {
  MockQuicData mock_quic_data(version_);
  int write_packet_num = 1, read_packet_num = 0;
  quic::QuicEcnCounts ecn(1, 0, 0);  // 1 ECT(0) packet received
  mock_quic_data.AddWrite(
      ASYNC, client_maker_.MakeInitialSettingsPacket(write_packet_num++));
  mock_quic_data.AddRead(
      ASYNC, server_maker_.MakeInitialSettingsPacket(read_packet_num++));
  server_maker_.set_ecn_codepoint(quic::ECN_ECT0);
  mock_quic_data.AddRead(
      ASYNC, server_maker_.Packet(read_packet_num++).AddPingFrame().Build());
  mock_quic_data.AddWrite(SYNCHRONOUS, client_maker_.Packet(write_packet_num++)
                                           .AddAckFrame(0, 1, 0, ecn)
                                           .Build());
  server_maker_.set_ecn_codepoint(quic::ECN_ECT1);
  mock_quic_data.AddRead(
      ASYNC, server_maker_.Packet(read_packet_num++).AddPingFrame().Build());
  server_maker_.set_ecn_codepoint(quic::ECN_CE);
  mock_quic_data.AddRead(
      ASYNC, server_maker_.Packet(read_packet_num++).AddPingFrame().Build());
  ecn.ect1 = 1;
  ecn.ce = 1;
  mock_quic_data.AddWrite(SYNCHRONOUS, client_maker_.Packet(write_packet_num++)
                                           .AddAckFrame(0, 3, 0, ecn)
                                           .Build());
  mock_quic_data.AddRead(SYNCHRONOUS, ERR_IO_PENDING);

  mock_quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(mock_quic_data.AllReadDataConsumed());
  EXPECT_TRUE(mock_quic_data.AllWriteDataConsumed());
}

TEST_P(QuicChromiumClientSessionTest, OnOriginFrame) {
  const std::string kExampleOrigin1 = "https://www.example.com";
  const std::string kExampleOrigin2 = "https://www.example.com:443";
  const std::string kExampleOrigin3 = "https://www.example.com:8443";
  const std::string kExampleOrigin4 = "http://www.example.com:8080";
  const std::string kInvalidOrigin1 = "https://www.example.com/";
  const std::string kInvalidOrigin2 = "www.example.com";

  GURL url1(base::StrCat({kExampleOrigin1, "/"}));
  url::SchemeHostPort origin1(url1);
  ASSERT_TRUE(origin1.IsValid());
  GURL url2(base::StrCat({kExampleOrigin2, "/"}));
  url::SchemeHostPort origin2(url2);
  ASSERT_TRUE(origin2.IsValid());
  GURL url3(base::StrCat({kExampleOrigin3, "/"}));
  url::SchemeHostPort origin3(url3);
  ASSERT_TRUE(origin3.IsValid());
  GURL url4(base::StrCat({kExampleOrigin4, "/"}));
  url::SchemeHostPort origin4(url4);
  ASSERT_TRUE(origin4.IsValid());

  quic::OriginFrame frame;

  Initialize();

  ASSERT_TRUE(session_->received_origins().empty());

  frame.origins.push_back(kExampleOrigin1);
  session_->OnOriginFrame(frame);
  EXPECT_EQ(1u, session_->received_origins().size());
  EXPECT_TRUE(session_->received_origins().count(origin1));
  EXPECT_TRUE(session_->received_origins().count(origin2));
  EXPECT_FALSE(session_->received_origins().count(origin3));
  EXPECT_FALSE(session_->received_origins().count(origin4));

  frame.origins.push_back(kExampleOrigin2);
  frame.origins.push_back(kInvalidOrigin1);
  frame.origins.push_back(kInvalidOrigin2);
  frame.origins.push_back(kExampleOrigin3);
  frame.origins.push_back(kExampleOrigin4);
  session_->OnOriginFrame(frame);
  EXPECT_EQ(3u, session_->received_origins().size());

  EXPECT_TRUE(session_->received_origins().count(origin1));
  EXPECT_TRUE(session_->received_origins().count(origin2));
  EXPECT_TRUE(session_->received_origins().count(origin3));
  EXPECT_TRUE(session_->received_origins().count(origin4));
}

TEST_P(QuicChromiumClientSessionTest, SettingEcn) {
  quic::QuicTagVector copt;
  copt.push_back(quic::kPRGC);  // Prague Cubic congestion control, uses ECT(1).
  config_.SetClientConnectionOptions(copt);
  MockQuicData quic_data(version_);
  char packet[] = {
      0x40, 0x72, 0x72, 0x72, 0x72, 0x72, 0x72, 0x72, 0x72, 0x01,
      0x00, 0x00, 0x01, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a,
      0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a,
  };
  quic_data.AddReadPause();
  quic_data.AddWrite(ASYNC, std::make_unique<quic::QuicEncryptedPacket>(
                                packet, sizeof(packet)));
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  auto* mock_socket = reinterpret_cast<const MockUDPClientSocket*>(
      session_->GetDefaultSocket());

  // The first packet write changes the socket ECN setting.
  EXPECT_EQ(mock_socket->outgoing_ecn(), ECN_NOT_ECT);
  session_->connection()->SetEncrypter(
      quic::ENCRYPTION_FORWARD_SECURE,
      std::make_unique<quic::test::TaggingEncrypter>(0x0a));
  session_->connection()->SendPing();
  EXPECT_EQ(mock_socket->outgoing_ecn(), ECN_ECT1);
}

TEST_P(QuicChromiumClientSessionTest,
       RegisterQuicConnectionClosePayloadOnTlsHandshakeConfirmed) {
  Initialize();

  // Call OnTlsHandshakeConfirmed and verify RegisterQuicConnectionClosePayload
  // is called.
  // Since it's not easy to trigger OnTlsHandshakeConfirmed by injecting read
  // data, this test directly calls OnTlsHandshakeConfirmed().
  EXPECT_CALL(*session_, RegisterQuicConnectionClosePayload());
  session_->OnTlsHandshakeConfirmed();
}

TEST_P(QuicChromiumClientSessionTest,
       RegisterQuicConnectionClosePayloadOnServerConnectionIdRetired) {
  MockQuicData quic_data(version_);
  int packet_num = 1;
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddWrite(ASYNC,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  // Set retire_prior_to=1 to retire the currently active connection ID.
  quic::QuicConnectionId new_cid = quic::test::TestConnectionId(123456);
  quic_data.AddRead(ASYNC, server_maker_.Packet(1)
                               .AddNewConnectionIdFrame(new_cid,
                                                        /*sequence_number=*/1u,
                                                        /*retire_prior_to=*/1u)
                               .Build());

  client_maker_.set_connection_id(new_cid);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.Packet(packet_num++)
                                      .AddAckFrame(/*first_received=*/1,
                                                   /*largest_received=*/1,
                                                   /*smallest_received=*/1)
                                      .AddRetireConnectionIdFrame(
                                          /*sequence_number=*/0)
                                      .Build());

  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  // Make new connection ID available
  quic_data.Resume();
  base::RunLoop().RunUntilIdle();

  // Retire server connection ID and verify that
  // RegisterQuicConnectionClosePayload is called.
  EXPECT_CALL(*session_, RegisterQuicConnectionClosePayload());
  alarm_factory_.FireAlarm(
      quic::test::QuicConnectionPeer::GetRetirePeerIssuedConnectionIdAlarm(
          session_->connection()));

  // Close the connection and verify that UnregisterQuicConnectionClosePayload
  // is called.
  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  quic_data.Resume();
  EXPECT_TRUE(quic_data.AllReadDataConsumed());
  EXPECT_TRUE(quic_data.AllWriteDataConsumed());
}

// Test whether we arm pings after send a ping for periodic keep alive.
TEST_P(QuicChromiumClientSessionTest, SendPeriodicPings) {
  MockQuicData quic_data(version_);
  int packet_num = 1;
  quic_data.AddWrite(SYNCHRONOUS,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  quic_data.AddWrite(SYNCHRONOUS,
                     client_maker_.Packet(packet_num++).AddPingFrame().Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  // Set the keep alive ping to a relatively short timeout.
  session_->connection()->set_keep_alive_ping_timeout(
      quic::QuicTime::Delta::FromSeconds(10));
  // Set connection keep alive true.
  session_->SetPeriodicConnectionKeepAlive(true);

  EXPECT_TRUE(ping_alarm_.has_value());
  EXPECT_FALSE(ping_alarm_->IsSet());
  CompleteCryptoHandshake();

  // Check that we do not have any outstanding streams, but have the alarm set.
  EXPECT_EQ(0u, session_->GetNumActiveStreams());
  EXPECT_TRUE(ping_alarm_->IsSet());

  EXPECT_EQ(quic::QuicTime::Delta::FromSeconds(10),
            ping_alarm_->deadline() - clock_.ApproximateNow());
  clock_.AdvanceTime(quic::QuicTime::Delta::FromSeconds(10));
  ping_alarm_->Fire();

  // Check if we call keep alive timeout even without any outstanding packets.
  CHECK_EQ(1, keep_alive_timeouts_);
}

// Tests that allow_extended_connect() returns false initially (before server
// sends SETTINGS_ENABLE_CONNECT_PROTOCOL=1), and returns true after receiving
// the setting. Extended CONNECT is required for WebTransport and WebSocket
// support over HTTP/3.
TEST_P(QuicChromiumClientSessionTest, AllowExtendedConnect) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  // Initially, allow_extended_connect() should return false because the server
  // hasn't sent SETTINGS_ENABLE_CONNECT_PROTOCOL=1 yet.
  EXPECT_FALSE(session_->allow_extended_connect());

  // Simulate receiving SETTINGS_ENABLE_CONNECT_PROTOCOL=1 from the server.
  session_->OnSetting(quic::SETTINGS_ENABLE_CONNECT_PROTOCOL, 1);

  // Now allow_extended_connect() should return true.
  EXPECT_TRUE(session_->allow_extended_connect());
}

#if BUILDFLAG(ENABLE_WEBSOCKETS)
// Mixed-stream case where GOAWAY visits both a regular HTTP stream and a
// WebSocket stream.
TEST_P(QuicChromiumClientSessionTest,
       OnHttp3GoAwayWithWebSocketStreamDoesNotCrash) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  session_->OnSetting(quic::SETTINGS_ENABLE_CONNECT_PROTOCOL, 1);
  ASSERT_TRUE(session_->allow_extended_connect());

  QuicChromiumClientStream* http_stream =
      QuicChromiumClientSessionPeer::CreateOutgoingStream(session_.get());
  ASSERT_TRUE(http_stream);
  quic::QuicStreamId http_stream_id = http_stream->id();
  quic::QuicStreamId websocket_stream_id =
      ActivateWebSocketStream(session_.get());

  EXPECT_NE(nullptr, quic::test::QuicSessionPeer::GetStream(session_.get(),
                                                            http_stream_id));
  EXPECT_NE(nullptr, quic::test::QuicSessionPeer::GetStream(
                         session_.get(), websocket_stream_id));

  // Use the smallest valid client-initiated bidirectional stream ID so GOAWAY
  // reaches both the HTTP stream and the WebSocket stream.
  session_->OnHttp3GoAway(/*id=*/0);

  // If the GOAWAY path did not crash, the session should now reject new
  // outgoing streams.
  EXPECT_TRUE(session_->goaway_received());
  EXPECT_EQ(nullptr, QuicChromiumClientSessionPeer::CreateOutgoingStream(
                         session_.get()));
}

// Covers the same mixed-stream setup for CloseSessionOnError(), which walks
// all active streams during session shutdown.
TEST_P(QuicChromiumClientSessionTest,
       CloseSessionOnErrorWithWebSocketStreamDoesNotCrash) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  session_->OnSetting(quic::SETTINGS_ENABLE_CONNECT_PROTOCOL, 1);

  ASSERT_TRUE(
      QuicChromiumClientSessionPeer::CreateOutgoingStream(session_.get()));
  ActivateWebSocketStream(session_.get());

  session_->CloseSessionOnError(ERR_ABORTED, quic::QUIC_INTERNAL_ERROR,
                                quic::ConnectionCloseBehavior::SILENT_CLOSE);
}

TEST_P(QuicChromiumClientSessionTest,
       OnHttp3GoAwayWithPendingWebSocketStreamRequestDoesNotCrash) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(2)
          .AddStreamsBlockedFrame(/*control_frame_id=*/1, /*stream_count=*/50,
                                  /*unidirectional=*/false)
          .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  session_->OnSetting(quic::SETTINGS_ENABLE_CONNECT_PROTOCOL, 1);
  ASSERT_TRUE(session_->allow_extended_connect());

  const size_t kMaxOpenStreams = GetMaxAllowedOutgoingBidirectionalStreams();
  for (size_t i = 0; i < kMaxOpenStreams; i++) {
    ASSERT_TRUE(
        QuicChromiumClientSessionPeer::CreateOutgoingStream(session_.get()));
  }

  std::unique_ptr<QuicChromiumClientSession::Handle> handle =
      session_->CreateHandle(destination_);
  EXPECT_EQ(nullptr, handle->CreateWebSocketQuicStreamAdapter(
                         /*delegate=*/nullptr, base::DoNothing(),
                         TRAFFIC_ANNOTATION_FOR_TESTS));

  session_->OnHttp3GoAway(/*id=*/0);
  EXPECT_TRUE(session_->http3_goaway_received());
}

TEST_P(QuicChromiumClientSessionTest,
       CreateWebSocketQuicStreamAdapterClosesOnIdleTimeout) {
  base::HistogramTester histogram_tester;
  SetQuicReloadableFlag(quic_close_on_idle_timeout, true);
  config_.SetClientConnectionOptions({quic::kCIDT});

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  session_->OnSetting(quic::SETTINGS_ENABLE_CONNECT_PROTOCOL, 1);

  std::unique_ptr<QuicChromiumClientSession::Handle> active_handle =
      session_->CreateHandle(destination_);
  std::unique_ptr<WebSocketQuicStreamAdapter> active_adapter =
      active_handle->CreateWebSocketQuicStreamAdapter(
          /*delegate=*/nullptr, base::DoNothing(),
          TRAFFIC_ANNOTATION_FOR_TESTS);
  ASSERT_TRUE(active_adapter);
  EXPECT_EQ(1u, session_->GetNumActiveStreams());

  std::unique_ptr<QuicChromiumClientSession::Handle> idle_handle =
      session_->CreateHandle(destination_);
  clock_.AdvanceTime(quic::QuicTime::Delta::FromSeconds(600));

  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  std::unique_ptr<WebSocketQuicStreamAdapter> idle_adapter =
      idle_handle->CreateWebSocketQuicStreamAdapter(
          /*delegate=*/nullptr,
          base::BindOnce([](std::unique_ptr<WebSocketQuicStreamAdapter>) {
            ADD_FAILURE();
          }),
          TRAFFIC_ANNOTATION_FOR_TESTS);
  EXPECT_FALSE(idle_adapter);
  EXPECT_FALSE(session_->connection()->connected());
  EXPECT_FALSE(idle_handle->IsConnected());
  histogram_tester.ExpectTotalCount("Net.QuicSession.NumPendingStreamRequests",
                                    0);

  // Destroying the handle after synchronous connection closure must not leave a
  // dangling request in the session's pending queue.
  idle_handle.reset();
  session_.reset();
}

TEST_P(QuicChromiumClientSessionTest,
       CreateWebSocketQuicStreamAdapterOnClosedSession) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  session_->OnSetting(quic::SETTINGS_ENABLE_CONNECT_PROTOCOL, 1);

  std::unique_ptr<QuicChromiumClientSession::Handle> existing_handle =
      session_->CreateHandle(destination_);

  EXPECT_CALL(*session_, UnregisterQuicConnectionClosePayload());
  session_->CloseSessionOnError(ERR_ABORTED, quic::QUIC_INTERNAL_ERROR,
                                quic::ConnectionCloseBehavior::SILENT_CLOSE);

  EXPECT_FALSE(existing_handle->IsConnected());
  EXPECT_FALSE(existing_handle->CreateWebSocketQuicStreamAdapter(
      /*delegate=*/nullptr,
      base::BindOnce(
          [](std::unique_ptr<WebSocketQuicStreamAdapter>) { ADD_FAILURE(); }),
      TRAFFIC_ANNOTATION_FOR_TESTS));

  std::unique_ptr<QuicChromiumClientSession::Handle> new_handle =
      session_->CreateHandle(destination_);
  EXPECT_FALSE(new_handle->IsConnected());
  EXPECT_FALSE(new_handle->CreateWebSocketQuicStreamAdapter(
      /*delegate=*/nullptr,
      base::BindOnce(
          [](std::unique_ptr<WebSocketQuicStreamAdapter>) { ADD_FAILURE(); }),
      TRAFFIC_ANNOTATION_FOR_TESTS));
}
#endif  // BUILDFLAG(ENABLE_WEBSOCKETS)

TEST_P(QuicChromiumClientSessionTest,
       OnNetworkMadeDefault_Redundant_FeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kQuicIgnoreRedundantOnNetworkMadeDefault);

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  // Initialize session with WiFi (kDefaultNetworkForTests) as default.
  default_network_ = kDefaultNetworkForTests;
  Initialize(/*migrate_session_on_network_change_v2=*/true);
  CompleteCryptoHandshake();

  base::HistogramTester histogram_tester;

  // Simulate redundant OnNetworkMadeDefault with the SAME network.
  session_->OnNetworkMadeDefault(kDefaultNetworkForTests);

  // Verify that kAlreadyOnTargetNetwork IS logged because feature is disabled
  // by default.
  histogram_tester.ExpectBucketCount(
      "Net.Quic.Migration.Attempt.Ineligible",
      QuicMigrationAttemptIneligibleReason::kAlreadyOnTargetNetwork, 1);
  histogram_tester.ExpectBucketCount(
      "Net.Quic.Migration.Attempt.Ineligible.ByTrigger.OnNetworkMadeDefault",
      QuicMigrationAttemptIneligibleReason::kAlreadyOnTargetNetwork, 1);
}

TEST_P(QuicChromiumClientSessionTest,
       OnNetworkMadeDefault_Redundant_FeatureEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kQuicIgnoreRedundantOnNetworkMadeDefault);

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  // Initialize session with WiFi (kDefaultNetworkForTests) as default.
  default_network_ = kDefaultNetworkForTests;
  Initialize(/*migrate_session_on_network_change_v2=*/true);
  CompleteCryptoHandshake();

  base::HistogramTester histogram_tester;

  // Simulate redundant OnNetworkMadeDefault with the SAME network.
  session_->OnNetworkMadeDefault(kDefaultNetworkForTests);

  // Verify that kAlreadyOnTargetNetwork is NOT logged because feature is
  // enabled.
  histogram_tester.ExpectBucketCount(
      "Net.Quic.Migration.Attempt.Ineligible",
      QuicMigrationAttemptIneligibleReason::kAlreadyOnTargetNetwork, 0);
  histogram_tester.ExpectBucketCount(
      "Net.Quic.Migration.Attempt.Ineligible.ByTrigger.OnNetworkMadeDefault",
      QuicMigrationAttemptIneligibleReason::kAlreadyOnTargetNetwork, 0);

  // Reset default network in session to invalid using Peer.
  // This simulates that the default network was disconnected, but the session
  // is still running on it.
  QuicChromiumClientSessionPeer::SetDefaultNetwork(
      session_.get(), handles::kInvalidNetworkHandle);

  // Call OnNetworkMadeDefault with WiFi again.
  // Since default_network_ is now invalid, it should NOT return early.
  // Since GetCurrentNetwork() is WiFi, and new_network is WiFi,
  // it should detect we are already on WiFi and log kAlreadyOnTargetNetwork.
  session_->OnNetworkMadeDefault(kDefaultNetworkForTests);

  // Verify that kAlreadyOnTargetNetwork IS logged now.
  histogram_tester.ExpectBucketCount(
      "Net.Quic.Migration.Attempt.Ineligible",
      QuicMigrationAttemptIneligibleReason::kAlreadyOnTargetNetwork, 1);
  histogram_tester.ExpectBucketCount(
      "Net.Quic.Migration.Attempt.Ineligible.ByTrigger.OnNetworkMadeDefault",
      QuicMigrationAttemptIneligibleReason::kAlreadyOnTargetNetwork, 1);
}

TEST_P(QuicChromiumClientSessionTest, NoMigrationForProxiedSessionOnHandshake) {
  ProxyChain proxy_chain(ProxyServer::SCHEME_HTTPS,
                         HostPortPair("proxy.example.com", 443));
  session_key_ = QuicSessionKey(
      kServerHostname, kServerPort, PRIVACY_MODE_DISABLED, proxy_chain,
      SessionUsage::kDestination, SocketTag(), NetworkAnonymizationKey(),
      SecureDnsPolicy::kAllow, /*require_dns_https_alpn=*/false,
      /*disable_cert_verification_network_fetches=*/false,
      handles::kInvalidNetworkHandle);

  // Initialize with kInvalidNetworkHandle so the test socket gets bound to it
  // (simulating QuicProxyDatagramClientSocket's behavior).
  default_network_ = handles::kInvalidNetworkHandle;
  Initialize(/*migrate_session_on_network_change_v2=*/true);

  // Now set the session's default_network_ to a valid handle, simulating the
  // physical user's network. This creates the exact mismatch condition for the
  // bug.
  QuicChromiumClientSessionPeer::SetDefaultNetwork(
      session_.get(), handles::kInvalidNetworkHandle + 1);

  QuicChromiumClientSessionPeer::OnCryptoHandshakeComplete(session_.get());

  // The timer MUST NOT be running for a proxied session.
  EXPECT_FALSE(
      QuicChromiumClientSessionPeer::IsMigrateBackToDefaultNetworkTimerRunning(
          session_.get()));
}

TEST_P(QuicChromiumClientSessionTest,
       OnConnectionMigrationPathDegrading_ProxiedSession) {
  ProxyChain proxy_chain(ProxyServer::SCHEME_HTTPS,
                         HostPortPair("proxy.example.com", 443));
  session_key_ = QuicSessionKey(
      kServerHostname, kServerPort, PRIVACY_MODE_DISABLED, proxy_chain,
      SessionUsage::kDestination, SocketTag(), NetworkAnonymizationKey(),
      SecureDnsPolicy::kAllow, /*require_dns_https_alpn=*/false,
      /*disable_cert_verification_network_fetches=*/false,
      handles::kInvalidNetworkHandle);

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  default_network_ = handles::kInvalidNetworkHandle;
  Initialize();
  CompleteCryptoHandshake();

  base::HistogramTester histogram_tester;
  session_->ReallyOnPathDegrading();

  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.Ineligible",
      QuicMigrationAttemptIneligibleReason::kProxiedSession, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.Ineligible.ByTrigger."
      "ChangeNetworkOnPathDegrading",
      QuicMigrationAttemptIneligibleReason::kProxiedSession, 1);
}

TEST_P(QuicChromiumClientSessionTest, HandleWriteError_ProxiedSession) {
  ProxyChain proxy_chain(ProxyServer::SCHEME_HTTPS,
                         HostPortPair("proxy.example.com", 443));
  session_key_ = QuicSessionKey(
      kServerHostname, kServerPort, PRIVACY_MODE_DISABLED, proxy_chain,
      SessionUsage::kDestination, SocketTag(), NetworkAnonymizationKey(),
      SecureDnsPolicy::kAllow, /*require_dns_https_alpn=*/false,
      /*disable_cert_verification_network_fetches=*/false,
      handles::kInvalidNetworkHandle);

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  default_network_ = handles::kInvalidNetworkHandle;
  Initialize();
  CompleteCryptoHandshake();

  base::HistogramTester histogram_tester;
  EXPECT_EQ(ERR_FAILED, session_->HandleWriteError(ERR_FAILED, nullptr));

  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.Ineligible",
      QuicMigrationAttemptIneligibleReason::kProxiedSession, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.Ineligible.ByTrigger.OnWriteError",
      QuicMigrationAttemptIneligibleReason::kProxiedSession, 1);
}

TEST_P(QuicChromiumClientSessionTest,
       OnNetworkConnected_PostPathDegrading_PathDegradingNotEnabled) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  migrate_session_early_v2_ = false;
  Initialize(/*migrate_session_on_network_change_v2=*/true);
  CompleteCryptoHandshake();

  session_->connection()->OnPathDegradingDetected();
  EXPECT_TRUE(session_->connection()->IsPathDegrading());

  base::HistogramTester histogram_tester;
  session_->OnNetworkConnected(kDefaultNetworkForTests + 1);

  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.Ineligible",
      QuicMigrationAttemptIneligibleReason::kDisabledByClient, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.Ineligible.ByTrigger."
      "NewNetworkConnectedPostPathDegrading",
      QuicMigrationAttemptIneligibleReason::kDisabledByClient, 1);
}

TEST_P(QuicChromiumClientSessionTest,
       OnServerPreferredAddressAvailable_DisabledByClient) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  allow_server_preferred_address_ = false;
  Initialize();
  CompleteCryptoHandshake();

  base::HistogramTester histogram_tester;
  IPEndPoint server_preferred_endpoint(IPAddress(192, 0, 2, 1), 443);
  session_->OnServerPreferredAddressAvailable(
      ToQuicSocketAddress(server_preferred_endpoint));

  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.Ineligible",
      QuicMigrationAttemptIneligibleReason::kDisabledByClient, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.Ineligible.ByTrigger."
      "OnServerPreferredAddressAvailable",
      QuicMigrationAttemptIneligibleReason::kDisabledByClient, 1);
}

TEST_P(QuicChromiumClientSessionTest, GoingAwaySessionDoesNotKeepAlive) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  // Enable periodic ping.
  session_->SetPeriodicConnectionKeepAlive(true);
  EXPECT_TRUE(session_->ShouldKeepConnectionAlive());

  // Mark session as going away.
  session_->SetGoingAwayForTesting(true);

  // If there are no active streams, it should NOT keep connection alive.
  EXPECT_EQ(0u, session_->GetNumActiveStreams());
  EXPECT_FALSE(session_->ShouldKeepConnectionAlive());
}

TEST_P(QuicChromiumClientSessionTest,
       GoingAwaySessionWithActiveStreamsKeepsAlive) {
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  CompleteCryptoHandshake();

  // Enable periodic ping.
  session_->SetPeriodicConnectionKeepAlive(true);
  EXPECT_TRUE(session_->ShouldKeepConnectionAlive());

  // Create an active stream.
  QuicChromiumClientStream* stream =
      QuicChromiumClientSessionPeer::CreateOutgoingStream(session_.get());
  EXPECT_TRUE(stream);
  EXPECT_EQ(1u, session_->GetNumActiveStreams());

  // Mark session as going away.
  session_->SetGoingAwayForTesting(true);

  // If there are active streams, it should STILL keep connection alive.
  EXPECT_TRUE(session_->ShouldKeepConnectionAlive());
}

TEST_P(QuicChromiumClientSessionTest, ResumedTicketAgeAccepted) {
  // MockClock starts at 0. Advance it to 10000.
  clock_.AdvanceTime(quic::QuicTime::Delta::FromSeconds(10000));

  MockQuicData quic_data(version_);
  auto* crypto_stream = InitializeZeroRttSession(
      quic_data, quic::QuicWallTime::FromUNIXSeconds(2800),
      ssl_early_data_accepted);

  base::HistogramTester histogram_tester;
  CompleteCryptoHandshake();

  // The handshake is not complete yet, so no histograms should be logged.
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.ResumeAttemptTicketAge.All", 0);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.ResumeAttemptTicketAge.NonGoogle.All", 0);

  // Now, notify the session that 1-RTT keys are available (completing the
  // handshake).
  crypto_stream->NotifySessionOneRttKeyAvailable();

  histogram_tester.ExpectUniqueTimeSample(
      "Net.QuicSession.ResumeAttemptTicketAge.All", base::Seconds(7200), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Net.QuicSession.ResumeAttemptTicketAge.Accepted", base::Seconds(7200),
      1);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.ResumeAttemptTicketAge.Rejected", 0);
  histogram_tester.ExpectUniqueTimeSample(
      "Net.QuicSession.ResumeAttemptTicketAge.NonGoogle.All",
      base::Seconds(7200), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Net.QuicSession.ResumeAttemptTicketAge.NonGoogle.Accepted",
      base::Seconds(7200), 1);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.ResumeAttemptTicketAge.NonGoogle.Rejected", 0);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.ResumeAttemptTicketAge.Google.All", 0);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.ResumeAttemptTicketAge.GoogleWithAlpnH3.All", 0);
}

TEST_P(QuicChromiumClientSessionTest, ResumedTicketAgeRejected) {
  // MockClock starts at 0. Advance it to 10000.
  clock_.AdvanceTime(quic::QuicTime::Delta::FromSeconds(10000));

  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);

  // Since we are in ZERO_RTT, we MUST configure client_maker_ for ZERO_RTT.
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();

  auto* crypto_stream = crypto_client_stream_factory_.last_stream();
  crypto_stream->SetTicketCreationTime(
      quic::QuicWallTime::FromUNIXSeconds(6400));  // 1 hour in the past
  crypto_stream->SetEarlyDataReason(ssl_early_data_peer_declined);

  base::HistogramTester histogram_tester;

  CompleteCryptoHandshake();

  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.ResumeAttemptTicketAge.All", 0);

  // Notify the session that 1-RTT keys are available (completing the
  // handshake).
  crypto_stream->NotifySessionOneRttKeyAvailable();

  histogram_tester.ExpectUniqueTimeSample(
      "Net.QuicSession.ResumeAttemptTicketAge.All", base::Seconds(3600), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Net.QuicSession.ResumeAttemptTicketAge.Rejected", base::Seconds(3600),
      1);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.ResumeAttemptTicketAge.Accepted", 0);
}

// When the handshake offers no session ticket, the reason provided by the
// crypto config is logged once the handshake completes.
TEST_P(QuicChromiumClientSessionTest, NoTicketReasonLoggedWhenNoTicketOffered) {
  no_ticket_reason_ = QuicZeroRttNoTicketReason::kColdStart;

  // The mock crypto stream reports the early data reason set below regardless
  // of the handshake mode. ZERO_RTT is used so that the handshake completes
  // after CryptoConnect() returns, like a real handshake does.
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();

  auto* crypto_stream = crypto_client_stream_factory_.last_stream();
  ASSERT_TRUE(crypto_stream);
  crypto_stream->SetEarlyDataReason(ssl_early_data_no_session_offered);

  base::HistogramTester histogram_tester;

  CompleteCryptoHandshake();
  histogram_tester.ExpectTotalCount("Net.QuicSession.ZeroRttNoTicketReason", 0);

  crypto_stream->NotifySessionOneRttKeyAvailable();

  histogram_tester.ExpectUniqueSample("Net.QuicSession.ZeroRttNoTicketReason",
                                      QuicZeroRttNoTicketReason::kColdStart, 1);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.ZeroRttNoTicketReason.Google", 0);
}

// When the handshake did not attempt 0-RTT for another reason than having no
// session ticket to offer, no reason is logged even if the crypto config
// provides one.
TEST_P(QuicChromiumClientSessionTest,
       NoTicketReasonNotLoggedForOtherEarlyDataReasons) {
  no_ticket_reason_ = QuicZeroRttNoTicketReason::kColdStart;

  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();

  auto* crypto_stream = crypto_client_stream_factory_.last_stream();
  ASSERT_TRUE(crypto_stream);
  crypto_stream->SetEarlyDataReason(ssl_early_data_unsupported_for_session);

  base::HistogramTester histogram_tester;

  CompleteCryptoHandshake();
  crypto_stream->NotifySessionOneRttKeyAvailable();

  histogram_tester.ExpectUniqueSample("Net.QuicSession.ZeroRttReason",
                                      ssl_early_data_unsupported_for_session,
                                      1);
  histogram_tester.ExpectTotalCount("Net.QuicSession.ZeroRttNoTicketReason", 0);
}

// The reason is also logged separately for Google hosts.
TEST_P(QuicChromiumClientSessionTest, NoTicketReasonLoggedForGoogleHost) {
  no_ticket_reason_ = QuicZeroRttNoTicketReason::kOther;

  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  QuicChromiumClientSessionPeer::SetHostname(session_.get(), "www.google.com");

  auto* crypto_stream = crypto_client_stream_factory_.last_stream();
  ASSERT_TRUE(crypto_stream);
  crypto_stream->SetEarlyDataReason(ssl_early_data_no_session_offered);

  base::HistogramTester histogram_tester;

  CompleteCryptoHandshake();
  crypto_stream->NotifySessionOneRttKeyAvailable();

  histogram_tester.ExpectUniqueSample("Net.QuicSession.ZeroRttNoTicketReason",
                                      QuicZeroRttNoTicketReason::kOther, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.ZeroRttNoTicketReason.Google",
      QuicZeroRttNoTicketReason::kOther, 1);
}

// When the crypto config cannot tell why there was no session ticket, nothing
// is logged.
TEST_P(QuicChromiumClientSessionTest, NoTicketReasonNotLoggedWhenUnknown) {
  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();

  auto* crypto_stream = crypto_client_stream_factory_.last_stream();
  ASSERT_TRUE(crypto_stream);
  crypto_stream->SetEarlyDataReason(ssl_early_data_no_session_offered);

  base::HistogramTester histogram_tester;

  CompleteCryptoHandshake();
  crypto_stream->NotifySessionOneRttKeyAvailable();

  histogram_tester.ExpectUniqueSample("Net.QuicSession.ZeroRttReason",
                                      ssl_early_data_no_session_offered, 1);
  histogram_tester.ExpectTotalCount("Net.QuicSession.ZeroRttNoTicketReason", 0);
}

TEST_P(QuicChromiumClientSessionTest, ResumedTicketAgeNotAttempted) {
  // MockClock starts at 0. Advance it to 10000.
  clock_.AdvanceTime(quic::QuicTime::Delta::FromSeconds(10000));

  crypto_client_stream_factory_.set_handshake_mode(
      MockCryptoClientStream::ZERO_RTT);

  // Since we are in ZERO_RTT, we MUST configure client_maker_ for ZERO_RTT.
  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_ZERO_RTT);

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();

  auto* crypto_stream = crypto_client_stream_factory_.last_stream();
  crypto_stream->SetTicketCreationTime(
      quic::QuicWallTime::FromUNIXSeconds(6400));  // 1 hour in the past
  crypto_stream->SetEarlyDataReason(ssl_early_data_disabled);

  base::HistogramTester histogram_tester;

  CompleteCryptoHandshake();

  // Handshake is not complete yet.
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.ResumeAttemptTicketAge.All", 0);

  // Notify the session that 1-RTT keys are available (completing the
  // handshake).
  crypto_stream->NotifySessionOneRttKeyAvailable();

  // 0-RTT was not attempted (disabled), so no ticket age histograms should be
  // logged.
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.ResumeAttemptTicketAge.All", 0);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.ResumeAttemptTicketAge.Accepted", 0);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.ResumeAttemptTicketAge.Rejected", 0);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.ResumeAttemptTicketAge.NonGoogle.All", 0);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.ResumeAttemptTicketAge.Google.All", 0);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.ResumeAttemptTicketAge.GoogleWithAlpnH3.All", 0);
}

TEST_P(QuicChromiumClientSessionTest, ResumedTicketAgeGoogleHost) {
  // "mail.google.com" matches IsGoogleHost() but not IsGoogleHostWithAlpnH3().
  SetSessionKeyHost("mail.google.com");
  clock_.AdvanceTime(quic::QuicTime::Delta::FromSeconds(10000));

  MockQuicData quic_data(version_);
  auto* crypto_stream = InitializeZeroRttSession(
      quic_data, quic::QuicWallTime::FromUNIXSeconds(2800),
      ssl_early_data_accepted);

  base::HistogramTester histogram_tester;
  CompleteCryptoHandshake();

  // Ticket age histograms are only recorded once 1-RTT keys
  // arrive.
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.ResumeAttemptTicketAge.Google.All", 0);

  crypto_stream->NotifySessionOneRttKeyAvailable();

  histogram_tester.ExpectUniqueTimeSample(
      "Net.QuicSession.ResumeAttemptTicketAge.All", base::Seconds(7200), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Net.QuicSession.ResumeAttemptTicketAge.Accepted", base::Seconds(7200),
      1);
  histogram_tester.ExpectUniqueTimeSample(
      "Net.QuicSession.ResumeAttemptTicketAge.Google.All", base::Seconds(7200),
      1);
  histogram_tester.ExpectUniqueTimeSample(
      "Net.QuicSession.ResumeAttemptTicketAge.Google.Accepted",
      base::Seconds(7200), 1);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.ResumeAttemptTicketAge.Google.Rejected", 0);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.ResumeAttemptTicketAge.GoogleWithAlpnH3.All", 0);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.ResumeAttemptTicketAge.NonGoogle.All", 0);
}

TEST_P(QuicChromiumClientSessionTest, ResumedTicketAgeGoogleHostWithAlpnH3) {
  // "www.google.com" matches both IsGoogleHost() and IsGoogleHostWithAlpnH3().
  SetSessionKeyHost("www.google.com");
  clock_.AdvanceTime(quic::QuicTime::Delta::FromSeconds(10000));

  MockQuicData quic_data(version_);
  auto* crypto_stream = InitializeZeroRttSession(
      quic_data, quic::QuicWallTime::FromUNIXSeconds(6400),
      ssl_early_data_peer_declined);

  base::HistogramTester histogram_tester;
  CompleteCryptoHandshake();

  // Ticket age histograms are only recorded once 1-RTT keys
  // arrive.
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.ResumeAttemptTicketAge.GoogleWithAlpnH3.All", 0);

  crypto_stream->NotifySessionOneRttKeyAvailable();

  histogram_tester.ExpectUniqueTimeSample(
      "Net.QuicSession.ResumeAttemptTicketAge.All", base::Seconds(3600), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Net.QuicSession.ResumeAttemptTicketAge.Rejected", base::Seconds(3600),
      1);
  histogram_tester.ExpectUniqueTimeSample(
      "Net.QuicSession.ResumeAttemptTicketAge.Google.All", base::Seconds(3600),
      1);
  histogram_tester.ExpectUniqueTimeSample(
      "Net.QuicSession.ResumeAttemptTicketAge.Google.Rejected",
      base::Seconds(3600), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Net.QuicSession.ResumeAttemptTicketAge.GoogleWithAlpnH3.All",
      base::Seconds(3600), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Net.QuicSession.ResumeAttemptTicketAge.GoogleWithAlpnH3.Rejected",
      base::Seconds(3600), 1);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.ResumeAttemptTicketAge.Google.Accepted", 0);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.ResumeAttemptTicketAge.GoogleWithAlpnH3.Accepted", 0);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.ResumeAttemptTicketAge.NonGoogle.All", 0);
}

TEST_P(QuicChromiumClientSessionTest, ResumedTicketAgeTruncatesSubSecondAge) {
  // Advance by 1.9s from ticket creation: with 50 exponential buckets over
  // [1s, 14d], 1000ms and 1900ms fall in distinct buckets, so this verifies
  // whole-second truncation is preserved.
  const quic::QuicWallTime ticket_creation_time = clock_.WallNow();
  clock_.AdvanceTime(quic::QuicTime::Delta::FromMilliseconds(1900));

  MockQuicData quic_data(version_);
  auto* crypto_stream = InitializeZeroRttSession(
      quic_data, ticket_creation_time, ssl_early_data_accepted);

  base::HistogramTester histogram_tester;
  CompleteCryptoHandshake();

  // No samples recorded before 1-RTT keys become available.
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.ResumeAttemptTicketAge.All", 0);

  crypto_stream->NotifySessionOneRttKeyAvailable();

  histogram_tester.ExpectUniqueTimeSample(
      "Net.QuicSession.ResumeAttemptTicketAge.All", base::Seconds(1), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Net.QuicSession.ResumeAttemptTicketAge.NonGoogle.All", base::Seconds(1),
      1);
  histogram_tester.ExpectTimeBucketCount(
      "Net.QuicSession.ResumeAttemptTicketAge.All", base::Milliseconds(1900),
      0);
  EXPECT_EQ(histogram_tester.GetTotalSum(
                "Net.QuicSession.ResumeAttemptTicketAge.All"),
            base::Seconds(1).InMilliseconds());
}
TEST_P(QuicChromiumClientSessionTest, ReadMultiplePackets) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kQuicUseReadMultiple);

  base::MetricsSubSampler::ScopedAlwaysSampleForTesting always_sample;
  base::HistogramTester histogram_tester;

  socket_data_.reset();

  MockQuicData quic_data(version_);
  int packet_num = 1;
  int peer_packet_num = 1;

  quic_data.AddWrite(SYNCHRONOUS,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));

  quic_data.AddRead(
      ASYNC, server_maker_.Packet(peer_packet_num++).AddPingFrame().Build());
  quic_data.AddRead(
      SYNCHRONOUS,
      server_maker_.Packet(peer_packet_num++).AddPingFrame().Build());

  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(packet_num++).AddAckFrame(1, 2, 1).Build());

  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);

  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return session_->connection()->GetStats().packets_received == 2u;
  }));

  if constexpr (BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) ||
                BUILDFLAG(IS_ANDROID)) {
    // Verify that the histogram logged 2 packets read.
    histogram_tester.ExpectUniqueSample(
        "Net.QuicSession.ReadMultipleNumPackets", 2, 1);
  } else {
    histogram_tester.ExpectTotalCount("Net.QuicSession.ReadMultipleNumPackets",
                                      0);
  }

  // Verify that both packets were processed.
  EXPECT_EQ(session_->connection()->GetStats().packets_received, 2u);
}

TEST_P(QuicChromiumClientSessionTest, ReadMultiplePacketsWithError) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kQuicUseReadMultiple);

  base::MetricsSubSampler::ScopedAlwaysSampleForTesting always_sample;
  base::HistogramTester histogram_tester;

  socket_data_.reset();

  MockQuicData quic_data(version_);
  int packet_num = 1;
  int peer_packet_num = 1;

  quic_data.AddWrite(SYNCHRONOUS,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));

  // First packet read asynchronously.
  quic_data.AddRead(
      ASYNC, server_maker_.Packet(peer_packet_num++).AddPingFrame().Build());
  // Next packet read synchronously.
  quic_data.AddRead(
      SYNCHRONOUS,
      server_maker_.Packet(peer_packet_num++).AddPingFrame().Build());

  // ACK for packets 1 and 2.
  quic_data.AddWrite(
      ASYNC, client_maker_.Packet(packet_num++).AddAckFrame(1, 2, 1).Build());

  // Third read returns an error asynchronously (waits for ACK 1-2).
  quic_data.AddRead(ASYNC, ERR_MSG_TOO_BIG);

  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();

  // Run the loop.
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !session_->connection()->connected(); }));

  // Verify that the connection is closed due to the error.
  EXPECT_FALSE(session_->connection()->connected());

  if constexpr (BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) ||
                BUILDFLAG(IS_ANDROID)) {
    // Verify that the histogram logged the 2 packets read before the error.
    histogram_tester.ExpectUniqueSample(
        "Net.QuicSession.ReadMultipleNumPackets", 2, 1);
  } else {
    histogram_tester.ExpectTotalCount("Net.QuicSession.ReadMultipleNumPackets",
                                      0);
  }

  // Verify that only 2 packets were processed (packet 3 was an error).
  EXPECT_EQ(session_->connection()->GetStats().packets_received, 2u);
  EXPECT_EQ(session_->error(), quic::QUIC_PACKET_READ_ERROR);
  EXPECT_EQ(session_->error_details(), ErrorToString(ERR_MSG_TOO_BIG));
}

// This test verifies that QuicChromiumPacketReader is resilient to re-entrant
// calls to StartReading() during packet processing.
//
// Re-entrancy is an existing pattern in the QUIC session. During packet
// processing (inside `Visitor::OnPacket()`), the session may trigger events
// that result in a call back into `StartReading()`. Real-world cases include:
// 1) Connection Migration: Processing a packet might trigger a write (e.g.
// ACK)
//    which fails, or path degradation is detected, causing the session to
//    migrate to a new socket and call `StartReading()` on the readers.
// 2) Write Blocked Recovery: A write triggered by a read packet might succeed
//    or fail in a way that causes the session to reset or resume its read
//    loop.
// 3) Connectivity Probing: Receiving a probing packet might cause the session
//    to activate a probing reader and call `StartReading()`.
//
// The old single-read (recvmsg) implementation was naturally resilient to
// this because `read_pending_` remained `true` throughout the entire
// read-and-process cycle (including while yielded). Any re-entrant call to
// `StartReading()` would hit the `if (read_pending_) return;` guard and
// safely no-op.
//
// This test ensures that the new batched ReadMultiple (recvmmsg) path
// maintains this resilience by safely no-oping on re-entrant calls instead of
// attempting a corrupting concurrent read or crashing due to a non-empty
// packet queue.
TEST_P(QuicChromiumClientSessionTest,
       ReadMultiplePacketsReentrantStartReading) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kQuicUseReadMultiple);

  base::MetricsSubSampler::ScopedAlwaysSampleForTesting always_sample;

  socket_data_.reset();

  MockQuicData quic_data(version_);
  int packet_num = 1;
  int peer_packet_num = 1;

  quic_data.AddWrite(SYNCHRONOUS,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));

  // We need at least 2 packets in the batch to trigger the scenario.
  quic_data.AddRead(
      ASYNC, server_maker_.Packet(peer_packet_num++).AddPingFrame().Build());
  quic_data.AddRead(
      SYNCHRONOUS,
      server_maker_.Packet(peer_packet_num++).AddPingFrame().Build());

  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(packet_num++).AddAckFrame(1, 2, 1).Build());

  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);

  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();

  // Set up the re-entrant call. When the first packet is processed,
  // we call StartReading() which should be a no-op (return early)
  // because the reader is busy processing the batch.
  // If the fix is NOT in place, this will crash on
  // CHECK(pending_datagrams_.empty()).
  session_->set_on_packet_callback(
      base::BindLambdaForTesting([&]() { session_->StartReading(); }));

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return session_->connection()->GetStats().packets_received == 2u;
  }));

  EXPECT_EQ(session_->connection()->GetStats().packets_received, 2u);
}

TEST_P(QuicChromiumClientSessionTest, PacketReaderDeletedDuringOnPacket) {
  AddScopedFeatureList().InitAndDisableFeature(features::kQuicUseReadMultiple);
  socket_data_.reset();

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, server_maker_.Packet(1).AddPingFrame().Build());
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();

  base::RunLoop run_loop;
  session_->set_on_packet_callback(base::BindLambdaForTesting([&]() {
    session_.reset();
    run_loop.Quit();
  }));

  run_loop.Run();
  EXPECT_FALSE(session_);
}

TEST_P(QuicChromiumClientSessionTest,
       PacketReaderDeletedDuringOnPacketWithReadMultiple) {
  AddScopedFeatureList().InitAndEnableFeature(features::kQuicUseReadMultiple);
  socket_data_.reset();

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, server_maker_.Packet(1).AddPingFrame().Build());
  quic_data.AddRead(SYNCHRONOUS,
                    server_maker_.Packet(2).AddPingFrame().Build());
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();

  base::RunLoop run_loop;
  session_->set_on_packet_callback(base::BindLambdaForTesting([&]() {
    session_.reset();
    run_loop.Quit();
  }));

  run_loop.Run();
  EXPECT_FALSE(session_);
}

TEST_P(QuicChromiumClientSessionTest, DaopBatchesAckOnlyPacketsReadMultiple) {
  AddScopedFeatureList().InitAndEnableFeature(features::kQuicUseReadMultiple);
  config_.SetClientConnectionOptions({quic::kDAOP});
  socket_data_.reset();

  MockQuicData quic_data(version_);
  int packet_num = 1;
  int peer_packet_num = 1;
  quic_data.AddWrite(SYNCHRONOUS,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  // Without DAOP, packets 2 and 4 would each trigger a standalone ACK write.
  // With DAOP, a single combined ACK covering 1..4 is sent at batch end.
  quic_data.AddRead(
      ASYNC, server_maker_.Packet(peer_packet_num++).AddPingFrame().Build());
  for (int i = 0; i < 3; ++i) {
    quic_data.AddRead(
        SYNCHRONOUS,
        server_maker_.Packet(peer_packet_num++).AddPingFrame().Build());
  }
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(packet_num++).AddAckFrame(1, 4, 1).Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return session_->connection()->GetStats().packets_received == 4u;
  }));
  EXPECT_TRUE(quic_data.AllWriteDataConsumed());
}

TEST_P(QuicChromiumClientSessionTest, DaopBatchesAckOnlyPacketsSingleReadLoop) {
  AddScopedFeatureList().InitAndDisableFeature(features::kQuicUseReadMultiple);
  config_.SetClientConnectionOptions({quic::kDAOP});
  socket_data_.reset();

  MockQuicData quic_data(version_);
  int packet_num = 1;
  int peer_packet_num = 1;
  quic_data.AddWrite(SYNCHRONOUS,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  quic_data.AddRead(
      ASYNC, server_maker_.Packet(peer_packet_num++).AddPingFrame().Build());
  for (int i = 0; i < 3; ++i) {
    quic_data.AddRead(
        SYNCHRONOUS,
        server_maker_.Packet(peer_packet_num++).AddPingFrame().Build());
  }
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(packet_num++).AddAckFrame(1, 4, 1).Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return session_->connection()->GetStats().packets_received == 4u;
  }));
  EXPECT_TRUE(quic_data.AllWriteDataConsumed());
}

TEST_P(QuicChromiumClientSessionTest, DaopDisabledDoesNotDeferAckOnlyPackets) {
  AddScopedFeatureList().InitAndDisableFeature(features::kQuicUseReadMultiple);
  socket_data_.reset();

  MockQuicData quic_data(version_);
  int packet_num = 1;
  int peer_packet_num = 1;
  quic_data.AddWrite(SYNCHRONOUS,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  quic_data.AddRead(
      ASYNC, server_maker_.Packet(peer_packet_num++).AddPingFrame().Build());
  quic_data.AddRead(
      SYNCHRONOUS,
      server_maker_.Packet(peer_packet_num++).AddPingFrame().Build());
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(packet_num++).AddAckFrame(1, 2, 1).Build());
  quic_data.AddRead(
      SYNCHRONOUS,
      server_maker_.Packet(peer_packet_num++).AddPingFrame().Build());
  quic_data.AddRead(
      SYNCHRONOUS,
      server_maker_.Packet(peer_packet_num++).AddPingFrame().Build());
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(packet_num++).AddAckFrame(1, 4, 1).Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return session_->connection()->GetStats().packets_received == 4u;
  }));
  EXPECT_TRUE(quic_data.AllWriteDataConsumed());
}

TEST_P(QuicChromiumClientSessionTest, DaopFlushesAckOnYieldAndResumesBatching) {
  AddScopedFeatureList().InitAndEnableFeature(features::kQuicUseReadMultiple);
  config_.SetClientConnectionOptions({quic::kDAOP});
  socket_data_.reset();

  MockQuicData quic_data(version_);
  int packet_num = 1;
  int peer_packet_num = 1;
  quic_data.AddWrite(SYNCHRONOUS,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  // Queue 8 packets with yield_after_packets = 3 so the reader yields after
  // packet 4 (flushing ACK 1..4) and resumes via
  // ResumeProcessingPendingPackets() for packets 5..8 (flushing ACK 1..8).
  // Platforms with recvmmsg() read all 8 packets in one ReadMultiple() call
  // before yielding, so ACK 1..4 is written after packet 8 is read. Other
  // platforms read a single datagram per call, so ACK 1..4 is written before
  // packet 5 is read.
  constexpr bool kBatchedReadMultiple =
      BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID);
  quic_data.AddRead(
      ASYNC, server_maker_.Packet(peer_packet_num++).AddPingFrame().Build());
  for (int i = 0; i < 3; ++i) {
    quic_data.AddRead(
        SYNCHRONOUS,
        server_maker_.Packet(peer_packet_num++).AddPingFrame().Build());
  }
  if constexpr (!kBatchedReadMultiple) {
    quic_data.AddWrite(
        SYNCHRONOUS,
        client_maker_.Packet(packet_num++).AddAckFrame(1, 4, 1).Build());
  }
  for (int i = 0; i < 4; ++i) {
    quic_data.AddRead(
        SYNCHRONOUS,
        server_maker_.Packet(peer_packet_num++).AddPingFrame().Build());
  }
  if constexpr (kBatchedReadMultiple) {
    quic_data.AddWrite(
        SYNCHRONOUS,
        client_maker_.Packet(packet_num++).AddAckFrame(1, 4, 1).Build());
  }
  quic_data.AddWrite(
      SYNCHRONOUS,
      client_maker_.Packet(packet_num++).AddAckFrame(1, 8, 1).Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  InitializeInternal(&crypto_client_stream_factory_,
                     /*migrate_session_on_network_change_v2=*/false,
                     MultiplexedSessionCreationInitiator::kUnknown,
                     QuicConnectionReuseDetails(), /*yield_after_packets=*/3,
                     quic::QuicTime::Delta::FromMilliseconds(
                         kQuicYieldAfterDurationMilliseconds));
  CompleteCryptoHandshake();

  const uint64_t initial_packets_sent =
      session_->connection()->GetStats().packets_sent;
  int packets_seen = 0;
  session_->set_on_packet_callback(base::BindLambdaForTesting([&]() {
    ++packets_seen;
    const uint64_t packets_sent =
        session_->connection()->GetStats().packets_sent;
    if (packets_seen <= 4) {
      // Deferred throughout the first chunk until yielding.
      EXPECT_EQ(packets_sent, initial_packets_sent);
    } else {
      // Flushed ACK 1..4 on yield, then deferred through the resumed chunk.
      EXPECT_EQ(packets_sent, initial_packets_sent + 1);
    }
  }));

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return session_->connection()->GetStats().packets_received == 8u &&
           quic_data.AllWriteDataConsumed();
  }));
  EXPECT_EQ(session_->connection()->GetStats().packets_sent,
            initial_packets_sent + 2);
}

TEST_P(QuicChromiumClientSessionTest,
       PacketReaderDeletedDuringOnPacketWithDaop) {
  AddScopedFeatureList().InitAndEnableFeature(features::kQuicUseReadMultiple);
  config_.SetClientConnectionOptions({quic::kDAOP});
  socket_data_.reset();

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, server_maker_.Packet(1).AddPingFrame().Build());
  quic_data.AddRead(SYNCHRONOUS,
                    server_maker_.Packet(2).AddPingFrame().Build());
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();

  base::RunLoop run_loop;
  session_->set_on_packet_callback(base::BindLambdaForTesting([&]() {
    session_.reset();
    run_loop.Quit();
  }));

  run_loop.Run();
  EXPECT_FALSE(session_);
}

// Test that, if EchMode is kDisabled, ECH GREASE is disabled in QuicSSLConfig.
TEST_P(QuicChromiumClientSessionTest, ECHModeDisabled) {
  ssl_config_service_.SetEchModeGetter(
      std::make_unique<TestStaticEchModeGetter>(EchMode::kDisabled,
                                                kServerHostname));
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();

  quic::QuicSSLConfig config = session_->GetSSLConfig();
  EXPECT_FALSE(config.ech_grease_enabled);
  EXPECT_FALSE(config.reject_unusable_ech_config);
  EXPECT_TRUE(config.ech_config_list.empty());

  CompleteCryptoHandshake();
}

// Test that, if EchMode is kStrict and ECH configs are missing, CryptoConnect
// returns ERR_STRICT_ECH_REQUIRED.
TEST_P(QuicChromiumClientSessionTest, ECHModeStrictMissingConfig) {
  ssl_config_service_.SetEchModeGetter(
      std::make_unique<TestStaticEchModeGetter>(EchMode::kStrict,
                                                kServerHostname));
  Initialize();

  // ech_config_list_ is empty by default in tests.
  EXPECT_THAT(session_->CryptoConnect(callback_.callback()),
              IsError(ERR_STRICT_ECH_REQUIRED));
}

// Test that, if EchMode is kStrict and ECH configs are available,
// QuicSSLConfig is correctly populated.
TEST_P(QuicChromiumClientSessionTest, ECHModeStrictWithConfigs) {
  ssl_config_service_.SetEchModeGetter(
      std::make_unique<TestStaticEchModeGetter>(EchMode::kStrict,
                                                kServerHostname));
  std::vector<uint8_t> ech_config_list = {1, 2, 3, 4};
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();

  test::QuicChromiumClientSessionPeer::SetEchConfigList(session_.get(),
                                                        ech_config_list);

  quic::QuicSSLConfig config = session_->GetSSLConfig();
  EXPECT_TRUE(config.ech_grease_enabled);
  EXPECT_TRUE(config.reject_unusable_ech_config);
  EXPECT_EQ(config.ech_config_list,
            std::string(ech_config_list.begin(), ech_config_list.end()));

  CompleteCryptoHandshake();
}

// Test that, if EchMode is kStrict and ECH configs are unusable, CryptoConnect
// fails.
TEST_P(QuicChromiumClientSessionTest, ECHModeStrictUnusableConfig) {
  ssl_config_service_.SetEchModeGetter(
      std::make_unique<TestStaticEchModeGetter>(EchMode::kStrict,
                                                kServerHostname));
  std::vector<uint8_t> ech_config_list;
  bssl::UniquePtr<SSL_ECH_KEYS> keys =
      MakeTestEchKeys(kServerHostname, /*max_name_len=*/64, &ech_config_list);
  ASSERT_TRUE(keys);
  ASSERT_GT(ech_config_list.size(), 4u);
  ech_config_list[2] ^= 1;

  client_maker_.SetEncryptionLevel(quic::ENCRYPTION_INITIAL);
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  InitializeWithoutMockCrypto();
  test::QuicChromiumClientSessionPeer::SetEchConfigList(session_.get(),
                                                        ech_config_list);

  EXPECT_THAT(session_->CryptoConnect(callback_.callback()),
              IsError(ERR_QUIC_HANDSHAKE_FAILED));
}

// Test that, if EchMode is kOpportunistic, ECH GREASE is enabled in
// QuicSSLConfig.
TEST_P(QuicChromiumClientSessionTest, ECHModeOpportunistic) {
  ssl_config_service_.SetEchModeGetter(
      std::make_unique<TestStaticEchModeGetter>(EchMode::kOpportunistic,
                                                kServerHostname));
  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();

  quic::QuicSSLConfig config = session_->GetSSLConfig();
  EXPECT_TRUE(config.ech_grease_enabled);
  EXPECT_FALSE(config.reject_unusable_ech_config);
  EXPECT_TRUE(config.ech_config_list.empty());

  CompleteCryptoHandshake();
}

// Test that, if EchMode is kOpportunistic and ECH configs are unusable,
// CryptoConnect silently succeeds without ECH.
TEST_P(QuicChromiumClientSessionTest, ECHModeOpportunisticUnusableConfig) {
  ssl_config_service_.SetEchModeGetter(
      std::make_unique<TestStaticEchModeGetter>(EchMode::kOpportunistic,
                                                kServerHostname));
  std::vector<uint8_t> ech_config_list;
  bssl::UniquePtr<SSL_ECH_KEYS> keys =
      MakeTestEchKeys(kServerHostname, /*max_name_len=*/64, &ech_config_list);
  ASSERT_TRUE(keys);
  ASSERT_GT(ech_config_list.size(), 4u);
  ech_config_list[2] ^= 1;

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);
  Initialize();
  test::QuicChromiumClientSessionPeer::SetEchConfigList(session_.get(),
                                                        ech_config_list);

  CompleteCryptoHandshake();
}

TEST_P(QuicChromiumClientSessionTest, GoogleSearchSessionMetricsUnused) {
  base::HistogramTester histogram_tester;
  QuicConnectionReuseDetails reuse_details;
  reuse_details.establishment_reason =
      QuicSessionEstablishmentReason::kSessionExistedAndWasPreconnect;
  Initialize(MultiplexedSessionCreationInitiator::kPreconnect, reuse_details);
  QuicChromiumClientSessionPeer::SetHostname(session_.get(), "www.google.com");
  session_.reset();
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.GoogleSearch.SessionCreationInitiator.Unused",
      MultiplexedSessionCreationInitiator::kPreconnect, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.GoogleSearch.EstablishmentReason2.Unused",
      QuicSessionEstablishmentReason::kSessionExistedAndWasPreconnect, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.GoogleSearch.EstablishmentReason2.Preconnect.Unused",
      QuicSessionEstablishmentReason::kSessionExistedAndWasPreconnect, 1);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.GoogleSearch.EstablishmentReason2.NonPreconnect.Unused",
      0);
}

TEST_P(QuicChromiumClientSessionTest, GoogleSearchSessionMetricsUsed) {
  base::HistogramTester histogram_tester;
  QuicConnectionReuseDetails reuse_details;
  reuse_details.establishment_reason =
      QuicSessionEstablishmentReason::kSessionExistedButNotPreconnect;
  Initialize(MultiplexedSessionCreationInitiator::kUnknown, reuse_details);
  QuicChromiumClientSessionPeer::SetHostname(session_.get(), "www.google.com");
  QuicChromiumClientSessionPeer::SetNumTotalStreamsForTesting(session_.get(),
                                                              1);
  session_.reset();
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.GoogleSearch.SessionCreationInitiator.Used",
      MultiplexedSessionCreationInitiator::kUnknown, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.GoogleSearch.EstablishmentReason2.Used",
      QuicSessionEstablishmentReason::kSessionExistedButNotPreconnect, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.GoogleSearch.EstablishmentReason2.NonPreconnect.Used",
      QuicSessionEstablishmentReason::kSessionExistedButNotPreconnect, 1);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.GoogleSearch.EstablishmentReason2.Preconnect.Used", 0);
}

TEST_P(QuicChromiumClientSessionTest, GoogleSearchSessionMetricsNoSession) {
  base::HistogramTester histogram_tester;
  QuicConnectionReuseDetails reuse_details;
  reuse_details.establishment_reason =
      QuicSessionEstablishmentReason::kNoSessionExisted;
  Initialize(MultiplexedSessionCreationInitiator::kUnknown, reuse_details);
  QuicChromiumClientSessionPeer::SetHostname(session_.get(), "www.google.com");
  session_.reset();
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.GoogleSearch.EstablishmentReason2.Unused",
      QuicSessionEstablishmentReason::kNoSessionExisted, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.GoogleSearch.EstablishmentReason2.NonPreconnect.Unused",
      QuicSessionEstablishmentReason::kNoSessionExisted, 1);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.GoogleSearch.EstablishmentReason2.Preconnect.Unused", 0);
}

TEST_P(QuicChromiumClientSessionTest,
       GoogleSearchSessionMetricsPreconnectUsed) {
  base::HistogramTester histogram_tester;
  QuicConnectionReuseDetails reuse_details;
  reuse_details.establishment_reason =
      QuicSessionEstablishmentReason::kSessionExistedAndWasPreconnect;
  Initialize(MultiplexedSessionCreationInitiator::kPreconnect, reuse_details);
  QuicChromiumClientSessionPeer::SetHostname(session_.get(), "www.google.com");
  QuicChromiumClientSessionPeer::SetNumTotalStreamsForTesting(session_.get(),
                                                              1);
  session_.reset();
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.GoogleSearch.SessionCreationInitiator.Used",
      MultiplexedSessionCreationInitiator::kPreconnect, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.GoogleSearch.EstablishmentReason2.Used",
      QuicSessionEstablishmentReason::kSessionExistedAndWasPreconnect, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.GoogleSearch.EstablishmentReason2.Preconnect.Used",
      QuicSessionEstablishmentReason::kSessionExistedAndWasPreconnect, 1);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.GoogleSearch.EstablishmentReason2.NonPreconnect.Used",
      0);
}

TEST_P(QuicChromiumClientSessionTest,
       GoogleSearchSessionMetricsNonReuseReason) {
  base::HistogramTester histogram_tester;
  QuicConnectionReuseDetails reuse_details;
  reuse_details.establishment_reason =
      QuicSessionEstablishmentReason::kNoSessionExisted;
  reuse_details.non_reuse_reason =
      QuicSessionNonReuseReason::kNoSessionExisted_KeyMismatch_SocketTag;
  Initialize(MultiplexedSessionCreationInitiator::kUnknown, reuse_details);
  QuicChromiumClientSessionPeer::SetHostname(session_.get(), "www.google.com");
  session_.reset();
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.GoogleSearch.NonReuseReason.Unused",
      QuicSessionNonReuseReason::kNoSessionExisted_KeyMismatch_SocketTag, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.GoogleSearch.NonReuseReason.NonPreconnect.Unused",
      QuicSessionNonReuseReason::kNoSessionExisted_KeyMismatch_SocketTag, 1);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.GoogleSearch.NonReuseReason.Preconnect.Unused", 0);
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.GoogleSearch.EstablishmentReason2.Unused",
      QuicSessionEstablishmentReason::kNoSessionExisted, 1);
}

TEST_P(QuicChromiumClientSessionTest,
       GoogleSearchSessionMetricsNonReuseReason_MultipleFields) {
  base::HistogramTester histogram_tester;
  QuicConnectionReuseDetails reuse_details;
  reuse_details.establishment_reason =
      QuicSessionEstablishmentReason::kNoSessionExisted;
  reuse_details.non_reuse_reason =
      QuicSessionNonReuseReason::kNoSessionExisted_KeyMismatch_MultipleFields;
  Initialize(MultiplexedSessionCreationInitiator::kUnknown, reuse_details);
  QuicChromiumClientSessionPeer::SetHostname(session_.get(), "www.google.com");
  session_.reset();
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.GoogleSearch.NonReuseReason.Unused",
      QuicSessionNonReuseReason::kNoSessionExisted_KeyMismatch_MultipleFields,
      1);
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.GoogleSearch.NonReuseReason.NonPreconnect.Unused",
      QuicSessionNonReuseReason::kNoSessionExisted_KeyMismatch_MultipleFields,
      1);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.GoogleSearch.NonReuseReason.Preconnect.Unused", 0);
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.GoogleSearch.EstablishmentReason2.Unused",
      QuicSessionEstablishmentReason::kNoSessionExisted, 1);
}

TEST_P(QuicChromiumClientSessionTest,
       GoogleSearchSessionMetricsNonReuseReason_MultipleReasons) {
  base::HistogramTester histogram_tester;
  QuicConnectionReuseDetails reuse_details;
  reuse_details.establishment_reason =
      QuicSessionEstablishmentReason::kSessionExistedBoth;
  reuse_details.non_reuse_reason =
      QuicSessionNonReuseReason::kSessionExisted_MultipleReasons;
  Initialize(MultiplexedSessionCreationInitiator::kUnknown, reuse_details);
  QuicChromiumClientSessionPeer::SetHostname(session_.get(), "www.google.com");
  session_.reset();
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.GoogleSearch.NonReuseReason.Unused",
      QuicSessionNonReuseReason::kSessionExisted_MultipleReasons, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.GoogleSearch.NonReuseReason.NonPreconnect.Unused",
      QuicSessionNonReuseReason::kSessionExisted_MultipleReasons, 1);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.GoogleSearch.NonReuseReason.Preconnect.Unused", 0);
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.GoogleSearch.EstablishmentReason2.Unused",
      QuicSessionEstablishmentReason::kSessionExistedBoth, 1);
}

TEST_P(QuicChromiumClientSessionTest,
       GoogleSearchSessionMetricsNonReuseReason_PreconnectUsed) {
  base::HistogramTester histogram_tester;
  QuicConnectionReuseDetails reuse_details;
  reuse_details.establishment_reason =
      QuicSessionEstablishmentReason::kSessionExistedAndWasPreconnect;
  reuse_details.non_reuse_reason =
      QuicSessionNonReuseReason::kSessionExisted_ServerGoaway;
  Initialize(MultiplexedSessionCreationInitiator::kPreconnect, reuse_details);
  QuicChromiumClientSessionPeer::SetHostname(session_.get(), "www.google.com");
  QuicChromiumClientSessionPeer::SetNumTotalStreamsForTesting(session_.get(),
                                                              1);
  session_.reset();
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.GoogleSearch.NonReuseReason.Used",
      QuicSessionNonReuseReason::kSessionExisted_ServerGoaway, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.GoogleSearch.NonReuseReason.Preconnect.Used",
      QuicSessionNonReuseReason::kSessionExisted_ServerGoaway, 1);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.GoogleSearch.NonReuseReason.NonPreconnect.Used", 0);
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.GoogleSearch.EstablishmentReason2.Used",
      QuicSessionEstablishmentReason::kSessionExistedAndWasPreconnect, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.GoogleSearch.EstablishmentReason2.Preconnect.Used",
      QuicSessionEstablishmentReason::kSessionExistedAndWasPreconnect, 1);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.GoogleSearch.EstablishmentReason2.NonPreconnect.Used",
      0);
}

TEST_P(QuicChromiumClientSessionTest,
       GoogleSearchSessionMetricsInflightSessionPreconnect) {
  base::HistogramTester histogram_tester;
  QuicConnectionReuseDetails reuse_details;
  reuse_details.establishment_reason =
      QuicSessionEstablishmentReason::kInflightSessionAndWasPreconnect;
  Initialize(MultiplexedSessionCreationInitiator::kUnknown, reuse_details);
  QuicChromiumClientSessionPeer::SetHostname(session_.get(), "www.google.com");
  session_.reset();

  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.GoogleSearch.EstablishmentReason2.Unused",
      QuicSessionEstablishmentReason::kInflightSessionAndWasPreconnect, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.GoogleSearch.EstablishmentReason2.NonPreconnect.Unused",
      QuicSessionEstablishmentReason::kInflightSessionAndWasPreconnect, 1);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.GoogleSearch.EstablishmentReason2.Preconnect.Unused", 0);
}

TEST_P(QuicChromiumClientSessionTest,
       GoogleSearchSessionMetricsInflightSessionNonPreconnect) {
  base::HistogramTester histogram_tester;
  QuicConnectionReuseDetails reuse_details;
  reuse_details.establishment_reason =
      QuicSessionEstablishmentReason::kInflightSessionButNotPreconnect;
  Initialize(MultiplexedSessionCreationInitiator::kPreconnect, reuse_details);
  QuicChromiumClientSessionPeer::SetHostname(session_.get(), "www.google.com");
  QuicChromiumClientSessionPeer::SetNumTotalStreamsForTesting(session_.get(),
                                                              1);
  session_.reset();

  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.GoogleSearch.EstablishmentReason2.Used",
      QuicSessionEstablishmentReason::kInflightSessionButNotPreconnect, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.QuicSession.GoogleSearch.EstablishmentReason2.Preconnect.Used",
      QuicSessionEstablishmentReason::kInflightSessionButNotPreconnect, 1);
  histogram_tester.ExpectTotalCount(
      "Net.QuicSession.GoogleSearch.EstablishmentReason2.NonPreconnect.Used",
      0);
}

TEST_P(QuicChromiumClientSessionTest, SupersededReasonMapping) {
  constexpr QuicMigrationAttemptCause kCauses[] = {
      QuicMigrationAttemptCause::kUnknown,
      QuicMigrationAttemptCause::kOnNetworkDisconnected,
      QuicMigrationAttemptCause::kOnWriteError,
      QuicMigrationAttemptCause::kOnNetworkMadeDefault,
      QuicMigrationAttemptCause::kOnMigrateBackToDefaultNetwork,
      QuicMigrationAttemptCause::kChangeNetworkOnPathDegrading,
      QuicMigrationAttemptCause::kChangePortOnPathDegrading,
      QuicMigrationAttemptCause::kNewNetworkConnectedPostPathDegrading,
      QuicMigrationAttemptCause::kOnServerPreferredAddressAvailable,
      QuicMigrationAttemptCause::kMultiPortPath,
  };

  for (QuicMigrationAttemptCause cause : kCauses) {
    quic::PathValidationFailure::Reason reason =
        QuicChromiumClientSession::ChromiumMigrationCauseToQuicheFailureReason(
            cause);
    EXPECT_EQ(
        QuicChromiumClientSession::QuicheFailureReasonToChromiumMigrationCause(
            reason),
        cause);
  }

  EXPECT_EQ(
      QuicChromiumClientSession::ChromiumMigrationCauseToQuicheFailureReason(
          QuicMigrationAttemptCause::kWaitForNewNetworkPostNetworkDisconnected),
      quic::PathValidationFailure::Reason::
          kNewerValidationOnNetworkDisconnected);
  EXPECT_EQ(
      QuicChromiumClientSession::ChromiumMigrationCauseToQuicheFailureReason(
          QuicMigrationAttemptCause::kWaitForNewNetworkPostWriteError),
      quic::PathValidationFailure::Reason::kNewerValidationOnWriteError);

  // Non-superseded reasons should return kUnknown.
  EXPECT_EQ(
      QuicChromiumClientSession::QuicheFailureReasonToChromiumMigrationCause(
          quic::PathValidationFailure::Reason::kUnknown),
      QuicMigrationAttemptCause::kUnknown);
  EXPECT_EQ(
      QuicChromiumClientSession::QuicheFailureReasonToChromiumMigrationCause(
          quic::PathValidationFailure::Reason::kStatelessReset),
      QuicMigrationAttemptCause::kUnknown);
  EXPECT_EQ(
      QuicChromiumClientSession::QuicheFailureReasonToChromiumMigrationCause(
          quic::PathValidationFailure::Reason::kRetryTimeout),
      QuicMigrationAttemptCause::kUnknown);
  EXPECT_EQ(
      QuicChromiumClientSession::QuicheFailureReasonToChromiumMigrationCause(
          quic::PathValidationFailure::Reason::kNotConnected),
      QuicMigrationAttemptCause::kUnknown);
  EXPECT_EQ(
      QuicChromiumClientSession::QuicheFailureReasonToChromiumMigrationCause(
          quic::PathValidationFailure::Reason::kNoAvailableConnectionId),
      QuicMigrationAttemptCause::kUnknown);
  EXPECT_EQ(
      QuicChromiumClientSession::QuicheFailureReasonToChromiumMigrationCause(
          quic::PathValidationFailure::Reason::kWriterError),
      QuicMigrationAttemptCause::kUnknown);
  EXPECT_EQ(
      QuicChromiumClientSession::QuicheFailureReasonToChromiumMigrationCause(
          quic::PathValidationFailure::Reason::
              kNewerValidationOnNetworkConnected),
      QuicMigrationAttemptCause::kUnknown);
}

TEST_P(QuicChromiumClientSessionTest,
       OnNetworkDisconnectedV2CancelsFallbackIpv4Probe) {
  AddScopedFeatureList().InitAndEnableFeature(
      features::kEnableQuicV6ToV4Migration);

  const quic::QuicConnectionId cid_on_new_path =
      quic::test::TestConnectionId(12345678);
  MockQuicData quic_data(version_);
  int packet_num = 1;
  int peer_packet_num = 1;
  socket_data_.reset();
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddWrite(ASYNC,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  quic_data.AddRead(ASYNC, server_maker_.Packet(peer_packet_num++)
                               .AddNewConnectionIdFrame(cid_on_new_path,
                                                        /*sequence_number=*/1u,
                                                        /*retire_prior_to=*/0u)
                               .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  default_network_ = kDefaultNetworkForTests;
  Initialize(/*migrate_session_on_network_change_v2=*/true);
  CompleteCryptoHandshake();

  quic_data.Resume();
  // Wait for the NEW_CONNECTION_ID frame to be processed, so that the session
  // has an unused connection ID for the probe.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return quic::test::QuicConnectionPeer::HasUnusedPeerIssuedConnectionId(
        session_->connection());
  }));

  const quic::QuicSocketAddress fallback_ipv4_address =
      ToQuicSocketAddress(IPEndPoint(IPAddress::IPv4Localhost(), 443));
  session_->set_fallback_ipv4_peer_address(fallback_ipv4_address);

  MockRead probe_reads[] = {MockRead(SYNCHRONOUS, ERR_IO_PENDING, 0)};
  MockWrite probe_writes[] = {MockWrite(SYNCHRONOUS, ERR_IO_PENDING, 1)};
  SequencedSocketData probe_socket_data(probe_reads, probe_writes);
  auto probe_context = CreateMigrationAttemptContextForPath(
      QuicMigrationAttemptCause::kOnNetworkMadeDefault, kNewNetworkForTests,
      fallback_ipv4_address, &probe_socket_data);

  IPEndPoint probe_local_address;
  probe_context->reader()->socket()->GetLocalAddress(&probe_local_address);
  auto path_validation_context = std::make_unique<
      QuicChromiumClientSession::QuicChromiumPathValidationContext>(
      ToQuicSocketAddress(probe_local_address), std::move(probe_context));

  session_->connection()->ValidatePath(
      std::move(path_validation_context),
      std::make_unique<QuicChromiumClientSession::
                           ConnectionMigrationValidationResultDelegate>(
          session_.get()),
      quic::PathValidationReason::kConnectionMigration);
  ASSERT_TRUE(session_->connection()->HasPendingPathValidation());

  // Disconnecting an unrelated network does not cancel the probe.
  session_->OnNetworkDisconnectedV2(kNewNetworkForTests + 10);
  EXPECT_TRUE(session_->connection()->HasPendingPathValidation());

  base::HistogramTester histogram_tester;
  // Disconnecting kNewNetworkForTests cancels the probe targeting fallback
  // IPv4.
  session_->OnNetworkDisconnectedV2(kNewNetworkForTests);
  EXPECT_FALSE(session_->connection()->HasPendingPathValidation());

  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.Ineligible",
      QuicMigrationAttemptIneligibleReason::kDisconnectedDuringProbing, 1);
}

TEST_P(
    QuicChromiumClientSessionTest,
    OnNetworkDisconnectedV2DoesNotCancelFallbackIpv4ProbeWhenFeatureDisabled) {
  AddScopedFeatureList().InitAndDisableFeature(
      features::kEnableQuicV6ToV4Migration);

  const quic::QuicConnectionId cid_on_new_path =
      quic::test::TestConnectionId(12345678);
  MockQuicData quic_data(version_);
  int packet_num = 1;
  int peer_packet_num = 1;
  socket_data_.reset();
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddWrite(ASYNC,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  quic_data.AddRead(ASYNC, server_maker_.Packet(peer_packet_num++)
                               .AddNewConnectionIdFrame(cid_on_new_path,
                                                        /*sequence_number=*/1u,
                                                        /*retire_prior_to=*/0u)
                               .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  default_network_ = kDefaultNetworkForTests;
  Initialize(/*migrate_session_on_network_change_v2=*/true);
  CompleteCryptoHandshake();

  quic_data.Resume();
  // Wait for the NEW_CONNECTION_ID frame to be processed, so that the session
  // has an unused connection ID for the probe.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return quic::test::QuicConnectionPeer::HasUnusedPeerIssuedConnectionId(
        session_->connection());
  }));

  const quic::QuicSocketAddress fallback_ipv4_address =
      ToQuicSocketAddress(IPEndPoint(IPAddress::IPv4Localhost(), 443));
  session_->set_fallback_ipv4_peer_address(fallback_ipv4_address);
  EXPECT_FALSE(session_->fallback_ipv4_peer_address().has_value());

  MockRead probe_reads[] = {MockRead(SYNCHRONOUS, ERR_IO_PENDING, 0)};
  MockWrite probe_writes[] = {MockWrite(SYNCHRONOUS, ERR_IO_PENDING, 1)};
  SequencedSocketData probe_socket_data(probe_reads, probe_writes);
  auto probe_context = CreateMigrationAttemptContextForPath(
      QuicMigrationAttemptCause::kOnNetworkMadeDefault, kNewNetworkForTests,
      fallback_ipv4_address, &probe_socket_data);

  IPEndPoint probe_local_address;
  probe_context->reader()->socket()->GetLocalAddress(&probe_local_address);
  auto path_validation_context = std::make_unique<
      QuicChromiumClientSession::QuicChromiumPathValidationContext>(
      ToQuicSocketAddress(probe_local_address), std::move(probe_context));

  session_->connection()->ValidatePath(
      std::move(path_validation_context),
      std::make_unique<QuicChromiumClientSession::
                           ConnectionMigrationValidationResultDelegate>(
          session_.get()),
      quic::PathValidationReason::kConnectionMigration);
  ASSERT_TRUE(session_->connection()->HasPendingPathValidation());

  // Because the feature is disabled, the fallback IPv4 address is never
  // stored on the session, so the probe targeting it is not cancelled.
  session_->OnNetworkDisconnectedV2(kNewNetworkForTests);
  EXPECT_TRUE(session_->connection()->HasPendingPathValidation());

  session_->connection()->CancelPathValidation(quic::PathValidationFailure{
      quic::PathValidationFailure::Reason::kRetryTimeout});
}

TEST_P(QuicChromiumClientSessionTest,
       StartProbingDeduplicatesExistingFallbackIpv4Probe) {
  AddScopedFeatureList().InitAndEnableFeature(
      features::kEnableQuicV6ToV4Migration);

  const quic::QuicConnectionId cid_on_new_path =
      quic::test::TestConnectionId(12345678);
  MockQuicData quic_data(version_);
  int packet_num = 1;
  int peer_packet_num = 1;
  socket_data_.reset();
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddWrite(ASYNC,
                     client_maker_.MakeInitialSettingsPacket(packet_num++));
  quic_data.AddRead(ASYNC, server_maker_.Packet(peer_packet_num++)
                               .AddNewConnectionIdFrame(cid_on_new_path,
                                                        /*sequence_number=*/1u,
                                                        /*retire_prior_to=*/0u)
                               .Build());
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  default_network_ = kDefaultNetworkForTests;
  Initialize(/*migrate_session_on_network_change_v2=*/true);
  CompleteCryptoHandshake();

  quic_data.Resume();
  // Wait for the NEW_CONNECTION_ID frame to be processed, so that the session
  // has an unused connection ID for the probe.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return quic::test::QuicConnectionPeer::HasUnusedPeerIssuedConnectionId(
        session_->connection());
  }));

  const quic::QuicSocketAddress fallback_ipv4_address =
      ToQuicSocketAddress(IPEndPoint(IPAddress::IPv4Localhost(), 443));
  session_->set_fallback_ipv4_peer_address(fallback_ipv4_address);

  MockRead probe_reads[] = {MockRead(SYNCHRONOUS, ERR_IO_PENDING, 0)};
  MockWrite probe_writes[] = {MockWrite(SYNCHRONOUS, ERR_IO_PENDING, 1)};
  SequencedSocketData probe_socket_data(probe_reads, probe_writes);
  auto probe_context = CreateMigrationAttemptContextForPath(
      QuicMigrationAttemptCause::kOnNetworkMadeDefault, kNewNetworkForTests,
      fallback_ipv4_address, &probe_socket_data);

  IPEndPoint probe_local_address;
  probe_context->reader()->socket()->GetLocalAddress(&probe_local_address);
  auto path_validation_context = std::make_unique<
      QuicChromiumClientSession::QuicChromiumPathValidationContext>(
      ToQuicSocketAddress(probe_local_address), std::move(probe_context));

  session_->connection()->ValidatePath(
      std::move(path_validation_context),
      std::make_unique<QuicChromiumClientSession::
                           ConnectionMigrationValidationResultDelegate>(
          session_.get()),
      quic::PathValidationReason::kConnectionMigration);
  ASSERT_TRUE(session_->connection()->HasPendingPathValidation());

  // Probing the IPv6 peer address on kNewNetworkForTests should be deduplicated
  // against the existing probe to the fallback IPv4 address on that same
  // network.
  const quic::QuicSocketAddress ipv6_peer_address =
      ToQuicSocketAddress(IPEndPoint(IPAddress::IPv6Localhost(), 443));
  base::test::TestFuture<ProbingResult> future;
  QuicChromiumClientSessionPeer::StartProbing(
      session_.get(), QuicMigrationAttemptCause::kOnNetworkMadeDefault,
      kNewNetworkForTests, ipv6_peer_address, future.GetCallback());
  EXPECT_EQ(future.Get(), ProbingResult::DISABLED_BY_CONFIG);

  session_->connection()->CancelPathValidation(quic::PathValidationFailure{
      quic::PathValidationFailure::Reason::kRetryTimeout});
}

// Sets a publicly routable IPv6 peer address on `session`, so that the
// public-to-non-public fallback check in CanFallbackToIpv4OnConnectError() is
// exercised.
quic::QuicSocketAddress SetPublicIpv6PeerAddress(
    QuicChromiumClientSession* session) {
  const quic::QuicSocketAddress public_ipv6_peer = ToQuicSocketAddress(
      IPEndPoint(*IPAddress::FromIPLiteral("2001:4860:4860::8888"), 443));
  quic::test::QuicConnectionPeer::SetPeerAddress(session->connection(),
                                                 public_ipv6_peer);
  quic::test::QuicConnectionPeer::SetEffectivePeerAddress(session->connection(),
                                                          public_ipv6_peer);
  return public_ipv6_peer;
}

TEST_P(QuicChromiumClientSessionTest, CanFallbackToIpv4OnConnectError) {
  AddScopedFeatureList().InitAndEnableFeature(
      features::kEnableQuicV6ToV4Migration);

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();

  const quic::QuicSocketAddress ipv6_address =
      SetPublicIpv6PeerAddress(session_.get());
  ASSERT_TRUE(
      ToIPAddress(session_->peer_address().host()).IsPubliclyRoutable());
  const quic::QuicSocketAddress fallback_ipv4_address =
      ToQuicSocketAddress(IPEndPoint(IPAddress(8, 8, 8, 8), 443));

  MockRead reads[] = {MockRead(SYNCHRONOUS, ERR_IO_PENDING, 0)};
  SequencedSocketData socket_data(reads, base::span<MockWrite>());
  auto v6_context = CreateMigrationAttemptContextForPath(
      QuicMigrationAttemptCause::kOnNetworkDisconnected, kNewNetworkForTests,
      ipv6_address, &socket_data);

  base::HistogramTester histogram_tester;

  // Candidate error without fallback_ipv4_peer_address configured emits false.
  EXPECT_FALSE(QuicChromiumClientSessionPeer::CanFallbackToIpv4OnConnectError(
      session_.get(), *v6_context, ERR_ADDRESS_UNREACHABLE,
      QuicSocketConfigStep::kConnect));
  histogram_tester.ExpectBucketCount(
      "Net.Quic.Migration.Attempt.V6ToV4Fallback.CanFallback", false, 1);

  session_->set_fallback_ipv4_peer_address(fallback_ipv4_address);

  // Positive case: ERR_ADDRESS_UNREACHABLE during kConnect for an IPv6 target,
  // with a publicly routable fallback IPv4 address.
  EXPECT_TRUE(QuicChromiumClientSessionPeer::CanFallbackToIpv4OnConnectError(
      session_.get(), *v6_context, ERR_ADDRESS_UNREACHABLE,
      QuicSocketConfigStep::kConnect));
  histogram_tester.ExpectBucketCount(
      "Net.Quic.Migration.Attempt.V6ToV4Fallback.CanFallback", true, 1);

  // Non-fallback error code returns false without logging CanFallback.
  EXPECT_FALSE(QuicChromiumClientSessionPeer::CanFallbackToIpv4OnConnectError(
      session_.get(), *v6_context, ERR_CONNECTION_REFUSED,
      QuicSocketConfigStep::kConnect));

  // Non-connect error step returns false without logging CanFallback.
  EXPECT_FALSE(QuicChromiumClientSessionPeer::CanFallbackToIpv4OnConnectError(
      session_.get(), *v6_context, ERR_ADDRESS_UNREACHABLE,
      QuicSocketConfigStep::kSetReceiveBufferSize));

  // IPv4 target address returns false without logging CanFallback.
  MockRead reads_v4[] = {MockRead(SYNCHRONOUS, ERR_IO_PENDING, 0)};
  SequencedSocketData socket_data_v4(reads_v4, base::span<MockWrite>());
  auto v4_context = CreateMigrationAttemptContextForPath(
      QuicMigrationAttemptCause::kOnNetworkDisconnected, kNewNetworkForTests,
      fallback_ipv4_address, &socket_data_v4);
  EXPECT_FALSE(QuicChromiumClientSessionPeer::CanFallbackToIpv4OnConnectError(
      session_.get(), *v4_context, ERR_ADDRESS_UNREACHABLE,
      QuicSocketConfigStep::kConnect));

  // Non-network migration cause returns false without logging CanFallback.
  MockRead reads_port[] = {MockRead(SYNCHRONOUS, ERR_IO_PENDING, 0)};
  SequencedSocketData socket_data_port(reads_port, base::span<MockWrite>());
  auto port_context = CreateMigrationAttemptContextForPath(
      QuicMigrationAttemptCause::kChangePortOnPathDegrading,
      kNewNetworkForTests, ipv6_address, &socket_data_port);
  EXPECT_FALSE(QuicChromiumClientSessionPeer::CanFallbackToIpv4OnConnectError(
      session_.get(), *port_context, ERR_ADDRESS_UNREACHABLE,
      QuicSocketConfigStep::kConnect));

  // Only the two candidate errors above were logged.
  histogram_tester.ExpectTotalCount(
      "Net.Quic.Migration.Attempt.V6ToV4Fallback.CanFallback", 2);
}

TEST_P(QuicChromiumClientSessionTest,
       CanFallbackToIpv4OnConnectErrorRejectsNonPublicFallbackForPublicPeer) {
  AddScopedFeatureList().InitAndEnableFeature(
      features::kEnableQuicV6ToV4Migration);

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();

  const quic::QuicSocketAddress ipv6_address =
      SetPublicIpv6PeerAddress(session_.get());

  MockRead reads[] = {MockRead(SYNCHRONOUS, ERR_IO_PENDING, 0)};
  SequencedSocketData socket_data(reads, base::span<MockWrite>());
  auto v6_context = CreateMigrationAttemptContextForPath(
      QuicMigrationAttemptCause::kOnNetworkDisconnected, kNewNetworkForTests,
      ipv6_address, &socket_data);

  base::HistogramTester histogram_tester;

  // Loopback fallback address is rejected for a publicly routable peer.
  session_->set_fallback_ipv4_peer_address(
      ToQuicSocketAddress(IPEndPoint(IPAddress::IPv4Localhost(), 443)));
  EXPECT_FALSE(QuicChromiumClientSessionPeer::CanFallbackToIpv4OnConnectError(
      session_.get(), *v6_context, ERR_ADDRESS_UNREACHABLE,
      QuicSocketConfigStep::kConnect));

  // Private fallback address is rejected for a publicly routable peer.
  session_->set_fallback_ipv4_peer_address(
      ToQuicSocketAddress(IPEndPoint(IPAddress(192, 168, 1, 1), 443)));
  EXPECT_FALSE(QuicChromiumClientSessionPeer::CanFallbackToIpv4OnConnectError(
      session_.get(), *v6_context, ERR_ADDRESS_UNREACHABLE,
      QuicSocketConfigStep::kConnect));

  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.V6ToV4Fallback.CanFallback", false, 2);
}

TEST_P(QuicChromiumClientSessionTest,
       CanFallbackToIpv4OnConnectErrorAllowsNonPublicFallbackForNonPublicPeer) {
  AddScopedFeatureList().InitAndEnableFeature(
      features::kEnableQuicV6ToV4Migration);

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();

  // The default test peer address is not publicly routable, so a non-public
  // fallback address is allowed.
  ASSERT_FALSE(
      ToIPAddress(session_->peer_address().host()).IsPubliclyRoutable());

  const quic::QuicSocketAddress ipv6_address =
      ToQuicSocketAddress(IPEndPoint(IPAddress::IPv6Localhost(), 443));
  session_->set_fallback_ipv4_peer_address(
      ToQuicSocketAddress(IPEndPoint(IPAddress::IPv4Localhost(), 443)));

  MockRead reads[] = {MockRead(SYNCHRONOUS, ERR_IO_PENDING, 0)};
  SequencedSocketData socket_data(reads, base::span<MockWrite>());
  auto v6_context = CreateMigrationAttemptContextForPath(
      QuicMigrationAttemptCause::kOnNetworkDisconnected, kNewNetworkForTests,
      ipv6_address, &socket_data);

  base::HistogramTester histogram_tester;
  EXPECT_TRUE(QuicChromiumClientSessionPeer::CanFallbackToIpv4OnConnectError(
      session_.get(), *v6_context, ERR_ADDRESS_UNREACHABLE,
      QuicSocketConfigStep::kConnect));
  histogram_tester.ExpectUniqueSample(
      "Net.Quic.Migration.Attempt.V6ToV4Fallback.CanFallback", true, 1);
}

TEST_P(QuicChromiumClientSessionTest,
       CanFallbackToIpv4OnConnectErrorFeatureDisabled) {
  AddScopedFeatureList().InitAndDisableFeature(
      features::kEnableQuicV6ToV4Migration);

  MockQuicData quic_data(version_);
  quic_data.AddWrite(SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(1));
  quic_data.AddRead(ASYNC, ERR_IO_PENDING);
  quic_data.AddRead(ASYNC, ERR_CONNECTION_CLOSED);
  quic_data.AddSocketDataToFactory(&socket_factory_);

  Initialize();
  CompleteCryptoHandshake();

  const quic::QuicSocketAddress ipv6_address =
      ToQuicSocketAddress(IPEndPoint(IPAddress::IPv6Localhost(), 443));
  const quic::QuicSocketAddress fallback_ipv4_address =
      ToQuicSocketAddress(IPEndPoint(IPAddress::IPv4Localhost(), 443));
  session_->set_fallback_ipv4_peer_address(fallback_ipv4_address);
  EXPECT_FALSE(session_->fallback_ipv4_peer_address().has_value());

  MockRead reads[] = {MockRead(SYNCHRONOUS, ERR_IO_PENDING, 0)};
  SequencedSocketData socket_data(reads, base::span<MockWrite>());
  auto v6_context = CreateMigrationAttemptContextForPath(
      QuicMigrationAttemptCause::kOnNetworkDisconnected, kNewNetworkForTests,
      ipv6_address, &socket_data);

  base::HistogramTester histogram_tester;
  EXPECT_FALSE(QuicChromiumClientSessionPeer::CanFallbackToIpv4OnConnectError(
      session_.get(), *v6_context, ERR_ADDRESS_UNREACHABLE,
      QuicSocketConfigStep::kConnect));
  histogram_tester.ExpectTotalCount(
      "Net.Quic.Migration.Attempt.V6ToV4Fallback.CanFallback", 0);
}

TEST_P(QuicChromiumClientSessionTest, DefaultPragueCubicDisabledByDefault) {
  Initialize();
  EXPECT_EQ(session_->connection()
                ->sent_packet_manager()
                .GetSendAlgorithm()
                ->GetCongestionControlType(),
            quic::kCubicBytes);
  EXPECT_EQ(session_->connection()->ecn_codepoint(), quic::ECN_NOT_ECT);
}

TEST_P(QuicChromiumClientSessionTest, DefaultPragueCubicEnabled) {
  AddScopedFeatureList().InitAndEnableFeature(
      features::kQuicDefaultPragueCubic);

  Initialize();
  EXPECT_EQ(session_->connection()
                ->sent_packet_manager()
                .GetSendAlgorithm()
                ->GetCongestionControlType(),
            quic::kPragueCubic);
  EXPECT_EQ(session_->connection()->ecn_codepoint(), quic::ECN_ECT1);
}

TEST_P(QuicChromiumClientSessionTest,
       DefaultPragueCubicDoesNotOverrideReloadableFlag) {
  AddScopedFeatureList().InitAndEnableFeature(
      features::kQuicDefaultPragueCubic);
  SetQuicReloadableFlag(quic_default_to_bbr, true);

  Initialize();
  EXPECT_EQ(session_->connection()
                ->sent_packet_manager()
                .GetSendAlgorithm()
                ->GetCongestionControlType(),
            quic::kBBR);
  EXPECT_EQ(session_->connection()->ecn_codepoint(), quic::ECN_NOT_ECT);
}

TEST_P(QuicChromiumClientSessionTest,
       DefaultPragueCubicOverriddenByBbrConnectionOption) {
  AddScopedFeatureList().InitAndEnableFeature(
      features::kQuicDefaultPragueCubic);
  config_.SetClientConnectionOptions({quic::kTBBR});

  Initialize();
  EXPECT_EQ(session_->connection()
                ->sent_packet_manager()
                .GetSendAlgorithm()
                ->GetCongestionControlType(),
            quic::kBBR);
  EXPECT_EQ(session_->connection()->ecn_codepoint(), quic::ECN_NOT_ECT);
}

TEST_P(QuicChromiumClientSessionTest,
       DefaultPragueCubicOverriddenByCubicConnectionOption) {
  AddScopedFeatureList().InitAndEnableFeature(
      features::kQuicDefaultPragueCubic);
  config_.SetClientConnectionOptions({quic::kCQBC});

  Initialize();
  EXPECT_EQ(session_->connection()
                ->sent_packet_manager()
                .GetSendAlgorithm()
                ->GetCongestionControlType(),
            quic::kCubicBytes);
  EXPECT_EQ(session_->connection()->ecn_codepoint(), quic::ECN_NOT_ECT);
}

}  // namespace
}  // namespace net::test
