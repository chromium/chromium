// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/quic/dedicated_web_transport_http3_client.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>

#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "net/base/features.h"
#include "net/base/proxy_chain.h"
#include "net/base/proxy_server.h"
#include "net/base/schemeful_site.h"
#include "net/cert/mock_cert_verifier.h"
#include "net/dns/mock_host_resolver.h"
#include "net/proxy_resolution/configured_proxy_resolution_service.h"
#include "net/quic/crypto/proof_source_chromium.h"
#include "net/quic/quic_context.h"
#include "net/test/test_data_directory.h"
#include "net/test/test_with_task_environment.h"
#include "net/third_party/quiche/src/quiche/quic/core/crypto/crypto_protocol.h"
#include "net/third_party/quiche/src/quiche/quic/core/http/http_constants.h"
#include "net/third_party/quiche/src/quiche/quic/core/http/web_transport_http3.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_constants.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_packet_writer_wrapper.h"
#include "net/third_party/quiche/src/quiche/quic/platform/api/quic_flags.h"
#include "net/third_party/quiche/src/quiche/quic/test_tools/crypto_test_utils.h"
#include "net/third_party/quiche/src/quiche/quic/test_tools/quic_dispatcher_peer.h"
#include "net/third_party/quiche/src/quiche/quic/test_tools/quic_session_peer.h"
#include "net/third_party/quiche/src/quiche/quic/test_tools/quic_test_backend.h"
#include "net/tools/quic/quic_simple_server.h"
#include "net/tools/quic/quic_simple_server_socket.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "net/url_request/url_request_context.h"
#include "net/url_request/url_request_context_builder.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace net::test {
namespace {

using ::quic::test::MemSliceFromString;
using ::testing::_;
using ::testing::DoAll;
using ::testing::Optional;
using ::testing::SaveArg;

TEST(DedicatedWebTransportHttp3ClientTest, SerializeExporterContext) {
  constexpr std::array<uint8_t, 3> label = {'f', 0, 0xff};
  constexpr std::array<uint8_t, 3> context = {'b', 'a', 'r'};
  std::string expected("\x01\x02\x03\x04\x05\x06\x07\x08", 8);
  expected.push_back(3);
  expected.push_back('f');
  expected.push_back('\0');
  expected.push_back('\xff');
  expected.push_back(3);
  expected.append("bar");

  EXPECT_THAT(
      DedicatedWebTransportHttp3Client::SerializeExporterContextForTesting(
          0x0102030405060708, label, context),
      Optional(expected));
}

TEST(DedicatedWebTransportHttp3ClientTest, ExporterContextInputLengthLimit) {
  const std::vector<uint8_t> max_length_input(255, 'a');
  const std::vector<uint8_t> over_length_input(256, 'b');
  EXPECT_TRUE(
      DedicatedWebTransportHttp3Client::SerializeExporterContextForTesting(
          0, max_length_input, max_length_input));
  EXPECT_FALSE(
      DedicatedWebTransportHttp3Client::SerializeExporterContextForTesting(
          0, over_length_input, {}));
  EXPECT_FALSE(
      DedicatedWebTransportHttp3Client::SerializeExporterContextForTesting(
          0, {}, over_length_input));
}

class MockVisitor : public WebTransportClientVisitor {
 public:
  MOCK_METHOD(void,
              OnConnected,
              (scoped_refptr<HttpResponseHeaders>),
              (override));
  MOCK_METHOD(void, OnConnectionFailed, (const WebTransportError&), (override));
  MOCK_METHOD(void,
              OnLocalNetworkAccessCheck,
              (const IPEndPoint&,
               const NetLogWithSource&,
               CompletionOnceCallback callback),
              (override));
  MOCK_METHOD(void, OnBeforeConnect, (const IPEndPoint&), (override));
  MOCK_METHOD(void,
              OnClosed,
              (const std::optional<WebTransportCloseInfo>&),
              (override));
  MOCK_METHOD(void, OnError, (const WebTransportError&), (override));
  MOCK_METHOD(void, OnDraining, (), (override));

  MOCK_METHOD0(OnIncomingBidirectionalStreamAvailable, void());
  MOCK_METHOD0(OnIncomingUnidirectionalStreamAvailable, void());
  MOCK_METHOD1(OnDatagramReceived, void(std::string_view));
  MOCK_METHOD0(OnCanCreateNewOutgoingBidirectionalStream, void());
  MOCK_METHOD0(OnCanCreateNewOutgoingUnidirectionalStream, void());
  MOCK_METHOD1(OnDatagramProcessed, void(std::optional<quic::DatagramStatus>));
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

class SwitchableDroppingWriter : public quic::QuicPacketWriterWrapper {
 public:
  quic::WriteResult WritePacket(
      const char* buffer,
      size_t buf_len,
      const quic::QuicIpAddress& self_address,
      const quic::QuicSocketAddress& peer_address,
      quic::PerPacketOptions* options,
      const quic::QuicPacketWriterParams& params) override {
    if (drop_packets_) {
      return quic::WriteResult(quic::WRITE_STATUS_OK, buf_len);
    }
    return QuicPacketWriterWrapper::WritePacket(buffer, buf_len, self_address,
                                                peer_address, options, params);
  }

  void set_drop_packets(bool drop_packets) { drop_packets_ = drop_packets; }

 private:
  bool drop_packets_ = false;
};

class ResponseDroppingBackend : public quic::test::QuicTestBackend {
 public:
  void set_writer(SwitchableDroppingWriter* writer) { writer_ = writer; }
  void set_request_run_loop(base::RunLoop* request_run_loop) {
    request_run_loop_ = request_run_loop;
  }

  WebTransportResponse ProcessWebTransportRequest(
      const quiche::HttpHeaderBlock& request_headers,
      quic::WebTransportSession* session) override {
    writer_->set_drop_packets(true);
    request_run_loop_->Quit();
    return QuicTestBackend::ProcessWebTransportRequest(request_headers,
                                                       session);
  }

 private:
  raw_ptr<SwitchableDroppingWriter> writer_ = nullptr;
  raw_ptr<base::RunLoop> request_run_loop_ = nullptr;
};

class DedicatedWebTransportHttp3Test : public TestWithTaskEnvironment {
 public:
  ~DedicatedWebTransportHttp3Test() override {
    if (server_ != nullptr) {
      server_->Shutdown();
    }
  }

  void SetUp() override {
    BuildContext(ConfiguredProxyResolutionService::CreateDirect());
    quic::QuicEnableVersion(quic::ParsedQuicVersion::RFCv1());
    origin_ = url::Origin::Create(GURL{"https://example.org"});
    anonymization_key_ =
        NetworkAnonymizationKey::CreateSameSite(SchemefulSite(origin_));

    // By default, quit on error instead of waiting for RunLoop() to time out.
    ON_CALL(visitor_, OnConnectionFailed(_))
        .WillByDefault([this](const WebTransportError& error) {
          LOG(ERROR) << "Connection failed: " << error;
          if (run_loop_) {
            run_loop_->Quit();
          }
        });
    ON_CALL(visitor_, OnError(_))
        .WillByDefault([this](const WebTransportError& error) {
          LOG(ERROR) << "Connection error: " << error;
          if (run_loop_) {
            run_loop_->Quit();
          }
        });
    ON_CALL(visitor_, OnLocalNetworkAccessCheck(_, _, _))
        .WillByDefault(base::test::RunOnceCallback<2>(OK));
  }

  // Use a URLRequestContextBuilder to set `context_`.
  void BuildContext(
      std::unique_ptr<ProxyResolutionService> proxy_resolution_service) {
    URLRequestContextBuilder builder;
    builder.set_proxy_resolution_service(std::move(proxy_resolution_service));

    auto cert_verifier = std::make_unique<MockCertVerifier>();
    cert_verifier->set_default_result(OK);
    builder.SetCertVerifier(std::move(cert_verifier));

    auto host_resolver = std::make_unique<MockHostResolver>();
    host_resolver->rules()->AddRule("test.example.com", "127.0.0.1");
    builder.set_host_resolver(std::move(host_resolver));

    auto helper = std::make_unique<TestConnectionHelper>();
    helper_ = helper.get();
    auto quic_context = std::make_unique<QuicContext>(std::move(helper));
    quic_context->params()->supported_versions.clear();
    // This is required to bypass the check that only allows known certificate
    // roots in QUIC.
    quic_context->params()->origins_to_force_quic_on.insert(
        url::SchemeHostPort("https", "test.example.com", 443));
    builder.set_quic_context(std::move(quic_context));

    builder.set_net_log(NetLog::Get());
    context_ = builder.Build();
  }

  GURL GetURL(const std::string& suffix) {
    return GURL{base::StrCat(
        {"https://test.example.com:", base::NumberToString(port_), suffix})};
  }

  void StartServer(std::unique_ptr<quic::ProofSource> proof_source = nullptr) {
    StartServerWithConfig(quic::QuicConfig(), std::move(proof_source));
  }

  void StartServerWithConfig(
      quic::QuicConfig config,
      std::unique_ptr<quic::ProofSource> proof_source = nullptr) {
    if (proof_source == nullptr) {
      proof_source = quic::test::crypto_test_utils::ProofSourceForTesting();
    }
    backend_.set_enable_webtransport(true);
    server_ = std::make_unique<QuicSimpleServer>(
        std::move(proof_source), std::move(config),
        quic::QuicCryptoServerConfig::ConfigOptions(),
        AllSupportedQuicVersions(), &backend_);
    ASSERT_TRUE(server_->CreateUDPSocketAndListen(
        quic::QuicSocketAddress(quiche::QuicheIpAddress::Any6(), /*port=*/0)));
    port_ = server_->server_address().port();
  }

  void Run() {
    run_loop_ = std::make_unique<base::RunLoop>();
    run_loop_->Run();
  }

  auto StopRunning() {
    return [this]() {
      if (run_loop_) {
        run_loop_->Quit();
      }
    };
  }

 protected:
  quic::test::QuicFlagSaver flags_;  // Save/restore all QUIC flag values.
  std::unique_ptr<URLRequestContext> context_;
  std::unique_ptr<DedicatedWebTransportHttp3Client> client_;
  raw_ptr<TestConnectionHelper> helper_;  // Owned by |context_|.
  ::testing::NiceMock<MockVisitor> visitor_;
  std::unique_ptr<QuicSimpleServer> server_;
  std::unique_ptr<base::RunLoop> run_loop_;
  quic::test::QuicTestBackend backend_;

  int port_ = 0;
  url::Origin origin_;
  NetworkAnonymizationKey anonymization_key_;
};

struct AnticipatedIncomingStreamsTestCase {
  const char* name;
  std::optional<uint16_t> unidirectional_hint;
  std::optional<uint16_t> bidirectional_hint;
  uint32_t expected_unidirectional_streams;
  uint32_t expected_bidirectional_streams;
};

class DedicatedWebTransportHttp3IncomingStreamsTest
    : public DedicatedWebTransportHttp3Test,
      public testing::WithParamInterface<AnticipatedIncomingStreamsTestCase> {};

TEST_P(DedicatedWebTransportHttp3IncomingStreamsTest,
       AdvertisesRequiredStreamLimits) {
  const AnticipatedIncomingStreamsTestCase& test_case = GetParam();
  StartServer();
  WebTransportParameters parameters;
  parameters.anticipated_concurrent_incoming_unidirectional_streams =
      test_case.unidirectional_hint;
  parameters.anticipated_concurrent_incoming_bidirectional_streams =
      test_case.bidirectional_hint;
  client_ = std::make_unique<DedicatedWebTransportHttp3Client>(
      GetURL("/echo"), origin_, &visitor_, anonymization_key_,
      handles::kInvalidNetworkHandle, context_.get(), parameters);

  EXPECT_CALL(visitor_, OnConnected).WillOnce(StopRunning());
  client_->Connect();
  Run();

  quic::QuicSession* server_session =
      quic::test::QuicDispatcherPeer::GetFirstSessionIfAny(
          server_->dispatcher());
  ASSERT_TRUE(server_session);
  quic::UberQuicStreamIdManager* stream_id_manager =
      quic::test::QuicSessionPeer::ietf_streamid_manager(server_session);
  EXPECT_EQ(test_case.expected_unidirectional_streams +
                quic::kHttp3StaticUnidirectionalStreamCount,
            stream_id_manager->max_outgoing_unidirectional_streams());
  EXPECT_EQ(test_case.expected_bidirectional_streams,
            stream_id_manager->max_outgoing_bidirectional_streams());
}

INSTANTIATE_TEST_SUITE_P(
    All,
    DedicatedWebTransportHttp3IncomingStreamsTest,
    testing::Values(
        AnticipatedIncomingStreamsTestCase{
            "Unset", std::nullopt, std::nullopt,
            quic::kDefaultMaxStreamsPerConnection,
            quic::kDefaultMaxStreamsPerConnection},
        AnticipatedIncomingStreamsTestCase{"UnidirectionalBelowMinimum", 99,
                                           101, 100, 101},
        AnticipatedIncomingStreamsTestCase{"BidirectionalBelowMinimum", 101, 99,
                                           101, 100},
        AnticipatedIncomingStreamsTestCase{"MaxUint16AndZero", 65535, 0, 65535,
                                           100}),
    [](const testing::TestParamInfo<AnticipatedIncomingStreamsTestCase>& info) {
      return info.param.name;
    });

TEST_F(DedicatedWebTransportHttp3Test, Connect) {
  StartServer();
  client_ = std::make_unique<DedicatedWebTransportHttp3Client>(
      GetURL("/echo"), origin_, &visitor_, anonymization_key_,
      handles::kInvalidNetworkHandle, context_.get(), WebTransportParameters());
  EXPECT_EQ(client_->GetMaxDatagramSize(), std::nullopt);

  EXPECT_CALL(visitor_, OnBeforeConnect);
  EXPECT_CALL(visitor_, OnConnected).WillOnce(StopRunning());
  client_->Connect();
  Run();
  ASSERT_TRUE(client_->session() != nullptr);
  const auto max_datagram_size = client_->GetMaxDatagramSize();
  ASSERT_TRUE(max_datagram_size);
  EXPECT_GT(*max_datagram_size, 0u);

  client_->Close(std::nullopt);
  EXPECT_CALL(visitor_, OnClosed(_)).WillOnce(StopRunning());
  Run();
}

TEST_F(DedicatedWebTransportHttp3Test, ConnectionClosedDuringHandshake) {
  ResponseDroppingBackend backend;
  backend.set_enable_webtransport(true);
  auto server = std::make_unique<QuicSimpleServer>(
      quic::test::crypto_test_utils::ProofSourceForTesting(),
      quic::QuicConfig(), quic::QuicCryptoServerConfig::ConfigOptions(),
      AllSupportedQuicVersions(), &backend);
  ASSERT_TRUE(server->CreateUDPSocketAndListen(
      quic::QuicSocketAddress(quiche::QuicheIpAddress::Any6(), /*port=*/0)));
  port_ = server->server_address().port();

  auto* writer = new SwitchableDroppingWriter();
  quic::test::QuicDispatcherPeer::UseWriter(server->dispatcher(), writer);
  backend.set_writer(writer);

  client_ = std::make_unique<DedicatedWebTransportHttp3Client>(
      GetURL("/echo"), origin_, &visitor_, anonymization_key_,
      handles::kInvalidNetworkHandle, context_.get(), WebTransportParameters());

  EXPECT_CALL(visitor_, OnBeforeConnect);
  EXPECT_CALL(visitor_, OnConnected(_)).Times(0);
  EXPECT_CALL(visitor_, OnClosed(_)).Times(0);
  EXPECT_CALL(visitor_, OnError(_)).Times(0);
  WebTransportError error;
  EXPECT_CALL(visitor_, OnConnectionFailed).WillOnce(SaveArg<0>(&error));

  base::RunLoop request_received;
  backend.set_request_run_loop(&request_received);
  client_->Connect();
  request_received.Run();

  EXPECT_EQ(client_->state(), WebTransportState::CONNECTING);
  client_->OnConnectionClosed(quic::QUIC_NO_ERROR,
                              "Connection closed during WebTransport handshake",
                              quic::ConnectionCloseSource::FROM_PEER);

  EXPECT_EQ(client_->state(), WebTransportState::FAILED);
  EXPECT_EQ(error.net_error, ERR_QUIC_PROTOCOL_ERROR);
  EXPECT_EQ(error.quic_error, quic::QUIC_NO_ERROR);
  EXPECT_EQ(error.details, "Connection closed during WebTransport handshake");

  base::RunLoop pending_tasks;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, pending_tasks.QuitClosure());
  pending_tasks.Run();

  backend.set_writer(nullptr);
  backend.set_request_run_loop(nullptr);
  server->Shutdown();
  server.reset();
}

TEST_F(DedicatedWebTransportHttp3Test,
       ZeroQuicDatagramLimitReturnsZeroMaxDatagramSize) {
  // Zero is the transport parameter default, so QUICHE omits it. This emulates
  // a peer that advertises HTTP Datagrams without QUIC Datagram capacity.
  quic::QuicConfig config;
  config.SetMaxDatagramFrameSizeToSend(0);
  StartServerWithConfig(std::move(config));
  client_ = std::make_unique<DedicatedWebTransportHttp3Client>(
      GetURL("/echo"), origin_, &visitor_, anonymization_key_,
      handles::kInvalidNetworkHandle, context_.get(), WebTransportParameters());

  EXPECT_CALL(visitor_, OnBeforeConnect);
  EXPECT_CALL(visitor_, OnConnected).WillOnce(StopRunning());
  client_->Connect();
  Run();
  ASSERT_TRUE(client_->session() != nullptr);
  // The regression signal is also the absence of QUICHE's QUIC_BUG in
  // DCHECK-enabled builds.
  EXPECT_THAT(client_->GetMaxDatagramSize(), Optional(0u));

  client_->Close(std::nullopt);
  EXPECT_CALL(visitor_, OnClosed(_)).WillOnce(StopRunning());
  Run();
}

TEST_F(DedicatedWebTransportHttp3Test,
       TinyQuicDatagramLimitUsesActualStreamIdPrefix) {
  quic::QuicConfig config;
  config.SetMaxDatagramFrameSizeToSend(3);
  StartServerWithConfig(std::move(config));
  client_ = std::make_unique<DedicatedWebTransportHttp3Client>(
      GetURL("/echo"), origin_, &visitor_, anonymization_key_,
      handles::kInvalidNetworkHandle, context_.get(), WebTransportParameters());

  EXPECT_CALL(visitor_, OnBeforeConnect);
  EXPECT_CALL(visitor_, OnConnected).WillOnce(StopRunning());
  client_->Connect();
  Run();
  ASSERT_TRUE(client_->session() != nullptr);
  // Three bytes minus the QUIC DATAGRAM frame type and one-byte Quarter
  // Stream ID leaves one byte for the WebTransport payload.
  EXPECT_THAT(client_->GetMaxDatagramSize(), Optional(1u));

  client_->Close(std::nullopt);
  EXPECT_CALL(visitor_, OnClosed(_)).WillOnce(StopRunning());
  Run();
}

// Check that the Local Network Access check returning an error correctly fails
// the connection before attempting the connection.
TEST_F(DedicatedWebTransportHttp3Test, ConnectLocalNetworkAccessCheckFail) {
  StartServer();
  client_ = std::make_unique<DedicatedWebTransportHttp3Client>(
      GetURL("/echo"), origin_, &visitor_, anonymization_key_,
      handles::kInvalidNetworkHandle, context_.get(), WebTransportParameters());

  EXPECT_CALL(visitor_, OnLocalNetworkAccessCheck)
      .WillOnce(base::test::RunOnceCallback<2>(
          ERR_BLOCKED_BY_LOCAL_NETWORK_ACCESS_CHECKS));

  WebTransportError error;
  EXPECT_CALL(visitor_, OnConnectionFailed)
      .WillOnce(DoAll(StopRunning(), SaveArg<0>(&error)));
  client_->Connect();
  Run();
  ASSERT_TRUE(client_->session() == nullptr);
  EXPECT_EQ(error.net_error, ERR_BLOCKED_BY_LOCAL_NETWORK_ACCESS_CHECKS);
}

// Check that connecting via a proxy fails. This is currently not implemented,
// but it's important that WebTransport not be usable to _bypass_ a proxy -- if
// a proxy is configured, it must be used.
TEST_F(DedicatedWebTransportHttp3Test, ConnectViaProxy) {
  BuildContext(
      ConfiguredProxyResolutionService::CreateFixedFromProxyChainsForTest(
          {ProxyChain::FromSchemeHostAndPort(ProxyServer::SCHEME_HTTPS, "test",
                                             80)},
          TRAFFIC_ANNOTATION_FOR_TESTS));
  StartServer();
  client_ = std::make_unique<DedicatedWebTransportHttp3Client>(
      GetURL("/echo"), origin_, &visitor_, anonymization_key_,
      handles::kInvalidNetworkHandle, context_.get(), WebTransportParameters());

  client_->Connect();
}

// TODO(crbug.com/40816637): The test is flaky on Mac.
#if BUILDFLAG(IS_MAC)
#define MAYBE_CloseTimeout DISABLED_CloseTimeout
#else
#define MAYBE_CloseTimeout CloseTimeout
#endif
TEST_F(DedicatedWebTransportHttp3Test, MAYBE_CloseTimeout) {
  StartServer();
  client_ = std::make_unique<DedicatedWebTransportHttp3Client>(
      GetURL("/echo"), origin_, &visitor_, anonymization_key_,
      handles::kInvalidNetworkHandle, context_.get(), WebTransportParameters());

  EXPECT_CALL(visitor_, OnBeforeConnect);
  EXPECT_CALL(visitor_, OnConnected).WillOnce(StopRunning());
  client_->Connect();
  Run();
  ASSERT_TRUE(client_->session() != nullptr);

  // Delete the server and put up a no-op socket in its place to simulate the
  // traffic being dropped.  Note that this is normally not a supported way of
  // shutting down a QuicServer, and will generate a lot of errors in the logs.
  server_.reset();
  IPEndPoint bind_address(IPAddress::IPv6AllZeros(), port_);
  auto noop_socket =
      std::make_unique<UDPServerSocket>(/*net_log=*/nullptr, NetLogSource());
  noop_socket->AllowAddressReuse();
  ASSERT_GE(noop_socket->Listen(bind_address), 0);

  client_->Close(std::nullopt);
  EXPECT_CALL(visitor_, OnError(_)).WillOnce(StopRunning());
  Run();
}

TEST_F(DedicatedWebTransportHttp3Test, CloseReason) {
  StartServer();
  client_ = std::make_unique<DedicatedWebTransportHttp3Client>(
      GetURL("/session-close"), origin_, &visitor_, anonymization_key_,
      handles::kInvalidNetworkHandle, context_.get(), WebTransportParameters());

  EXPECT_CALL(visitor_, OnBeforeConnect);
  EXPECT_CALL(visitor_, OnConnected).WillOnce(StopRunning());
  client_->Connect();
  Run();
  ASSERT_TRUE(client_->session() != nullptr);

  quic::WebTransportStream* stream =
      client_->session()->OpenOutgoingUnidirectionalStream();
  ASSERT_TRUE(stream != nullptr);
  EXPECT_TRUE(stream->Write("42 test error"));
  EXPECT_TRUE(stream->SendFin());

  WebTransportCloseInfo close_info(42, "test error");
  std::optional<WebTransportCloseInfo> received_close_info;
  EXPECT_CALL(visitor_, OnClosed(_))
      .WillOnce(DoAll(StopRunning(), SaveArg<0>(&received_close_info)));
  Run();
  EXPECT_THAT(received_close_info, Optional(close_info));
}

TEST_F(DedicatedWebTransportHttp3Test, CloseWithStopSendingBeforeCloseCapsule) {
  StartServer();
  client_ = std::make_unique<DedicatedWebTransportHttp3Client>(
      GetURL("/echo"), origin_, &visitor_, anonymization_key_,
      handles::kInvalidNetworkHandle, context_.get(), WebTransportParameters());

  EXPECT_CALL(visitor_, OnBeforeConnect);
  EXPECT_CALL(visitor_, OnConnected).WillOnce(StopRunning());
  client_->Connect();
  Run();
  ASSERT_TRUE(client_->session() != nullptr);

  quic::QuicSession* server_session =
      quic::test::QuicDispatcherPeer::GetFirstSessionIfAny(
          server_->dispatcher());
  ASSERT_TRUE(server_session != nullptr);
  quic::QuicStreamId connect_stream_id =
      quic::QuicUtils::GetFirstBidirectionalStreamId(
          server_session->transport_version(), quic::Perspective::IS_CLIENT);
  auto* server_connect_stream = static_cast<quic::QuicSpdyStream*>(
      server_session->GetActiveStream(connect_stream_id));
  ASSERT_TRUE(server_connect_stream != nullptr);
  ASSERT_TRUE(server_connect_stream->web_transport() != nullptr);

  // Send STOP_SENDING ahead of WT_CLOSE_SESSION + FIN on the CONNECT stream.
  server_connect_stream->SendStopSending(quic::QuicResetStreamError::FromIetf(
      quic::QuicHttp3ErrorCode::HTTP3_NO_ERROR));
  server_connect_stream->web_transport()->CloseSession(42, "test error");

  WebTransportCloseInfo close_info(42, "test error");
  std::optional<WebTransportCloseInfo> received_close_info;
  EXPECT_CALL(visitor_, OnError(_)).Times(0);
  EXPECT_CALL(visitor_, OnClosed(_))
      .WillOnce(DoAll(StopRunning(), SaveArg<0>(&received_close_info)));
  Run();
  EXPECT_THAT(received_close_info, Optional(close_info));
}

TEST_F(DedicatedWebTransportHttp3Test, CloseWithStopSendingAndFinOnly) {
  StartServer();
  client_ = std::make_unique<DedicatedWebTransportHttp3Client>(
      GetURL("/echo"), origin_, &visitor_, anonymization_key_,
      handles::kInvalidNetworkHandle, context_.get(), WebTransportParameters());

  EXPECT_CALL(visitor_, OnBeforeConnect);
  EXPECT_CALL(visitor_, OnConnected).WillOnce(StopRunning());
  client_->Connect();
  Run();
  ASSERT_TRUE(client_->session() != nullptr);

  quic::QuicSession* server_session =
      quic::test::QuicDispatcherPeer::GetFirstSessionIfAny(
          server_->dispatcher());
  ASSERT_TRUE(server_session != nullptr);
  quic::QuicStreamId connect_stream_id =
      quic::QuicUtils::GetFirstBidirectionalStreamId(
          server_session->transport_version(), quic::Perspective::IS_CLIENT);
  auto* server_connect_stream = static_cast<quic::QuicSpdyStream*>(
      server_session->GetActiveStream(connect_stream_id));
  ASSERT_TRUE(server_connect_stream != nullptr);
  ASSERT_TRUE(server_connect_stream->web_transport() != nullptr);

  // Send STOP_SENDING ahead of FIN (without a WT_CLOSE_SESSION capsule).
  server_connect_stream->SendStopSending(quic::QuicResetStreamError::FromIetf(
      quic::QuicHttp3ErrorCode::HTTP3_NO_ERROR));
  server_connect_stream->web_transport()->CloseSessionWithFinOnlyForTests();

  WebTransportCloseInfo close_info(0, "");
  std::optional<WebTransportCloseInfo> received_close_info;
  EXPECT_CALL(visitor_, OnError(_)).Times(0);
  EXPECT_CALL(visitor_, OnClosed(_))
      .WillOnce(DoAll(StopRunning(), SaveArg<0>(&received_close_info)));
  Run();
  EXPECT_THAT(received_close_info, Optional(close_info));
}

TEST_F(DedicatedWebTransportHttp3Test, AbruptResetWithStopSendingReportsError) {
  StartServer();
  client_ = std::make_unique<DedicatedWebTransportHttp3Client>(
      GetURL("/echo"), origin_, &visitor_, anonymization_key_,
      handles::kInvalidNetworkHandle, context_.get(), WebTransportParameters());

  EXPECT_CALL(visitor_, OnBeforeConnect);
  EXPECT_CALL(visitor_, OnConnected).WillOnce(StopRunning());
  client_->Connect();
  Run();
  ASSERT_TRUE(client_->session() != nullptr);

  quic::QuicSession* server_session =
      quic::test::QuicDispatcherPeer::GetFirstSessionIfAny(
          server_->dispatcher());
  ASSERT_TRUE(server_session != nullptr);
  quic::QuicStreamId connect_stream_id =
      quic::QuicUtils::GetFirstBidirectionalStreamId(
          server_session->transport_version(), quic::Perspective::IS_CLIENT);
  auto* server_connect_stream = static_cast<quic::QuicSpdyStream*>(
      server_session->GetActiveStream(connect_stream_id));
  ASSERT_TRUE(server_connect_stream != nullptr);

  // Resetting the CONNECT stream without a close capsule or FIN should still
  // report a session error.
  server_connect_stream->ResetWithError(quic::QuicResetStreamError::FromIetf(
      quic::QuicHttp3ErrorCode::HTTP3_NO_ERROR));

  EXPECT_CALL(visitor_, OnClosed(_)).Times(0);
  EXPECT_CALL(visitor_, OnError(_)).WillOnce(StopRunning());
  Run();
}

TEST_F(DedicatedWebTransportHttp3Test, SessionDraining) {
  StartServer();
  client_ = std::make_unique<DedicatedWebTransportHttp3Client>(
      GetURL("/session-close"), origin_, &visitor_, anonymization_key_,
      handles::kInvalidNetworkHandle, context_.get(), WebTransportParameters());

  EXPECT_CALL(visitor_, OnBeforeConnect);
  EXPECT_CALL(visitor_, OnConnected).WillOnce(StopRunning());
  EXPECT_CALL(visitor_, OnClosed(_)).Times(0);
  EXPECT_CALL(visitor_, OnDraining()).WillOnce(StopRunning());
  client_->Connect();
  Run();
  ASSERT_TRUE(client_->session() != nullptr);

  // The "/session-close" endpoint sends a DRAIN_WEBTRANSPORT_SESSION capsule
  // when it receives the string "DRAIN" on a stream.
  quic::WebTransportStream* stream =
      client_->session()->OpenOutgoingUnidirectionalStream();
  ASSERT_TRUE(stream != nullptr);
  EXPECT_TRUE(stream->Write("DRAIN"));
  EXPECT_TRUE(stream->SendFin());

  Run();
}

TEST_F(DedicatedWebTransportHttp3Test,
       DrainingAfterConnectionFailureIsIgnored) {
  StartServer();
  client_ = std::make_unique<DedicatedWebTransportHttp3Client>(
      GetURL("/not-found"), origin_, &visitor_, anonymization_key_,
      handles::kInvalidNetworkHandle, context_.get(), WebTransportParameters());

  EXPECT_CALL(visitor_, OnBeforeConnect);
  EXPECT_CALL(visitor_, OnConnectionFailed).WillOnce(StopRunning());
  EXPECT_CALL(visitor_, OnDraining()).Times(0);
  client_->Connect();
  Run();
  ASSERT_EQ(client_->state(), WebTransportState::FAILED);

  client_->OnSessionDraining();
}

// Test negotiation of the application protocol via
// https://www.ietf.org/archive/id/draft-ietf-webtrans-http3-12.html#name-application-protocol-negoti
TEST_F(DedicatedWebTransportHttp3Test, SubprotocolHeader) {
  StartServer();
  WebTransportParameters parameters;
  parameters.application_protocols = {"first", "second", "third"};
  // The selected-subprotocol endpoint selects the first of the offered
  // protocols by default, and echoes it on a unidirectional stream.
  client_ = std::make_unique<DedicatedWebTransportHttp3Client>(
      GetURL("/selected-subprotocol"), origin_, &visitor_, anonymization_key_,
      handles::kInvalidNetworkHandle, context_.get(), parameters);

  bool stream_received = false;
  EXPECT_CALL(visitor_, OnConnected).WillOnce(StopRunning());
  EXPECT_CALL(visitor_, OnIncomingUnidirectionalStreamAvailable).WillOnce([&] {
    stream_received = true;
    StopRunning();
  });
  client_->Connect();
  Run();
  ASSERT_TRUE(client_->session() != nullptr);

  EXPECT_EQ(client_->session()->GetNegotiatedSubprotocol(), "first");

  if (!stream_received) {
    Run();
  }

  quic::WebTransportStream* stream =
      client_->session()->AcceptIncomingUnidirectionalStream();
  ASSERT_TRUE(stream != nullptr);
  std::string read_buffer;
  webtransport::Stream::ReadResult read_result = stream->Read(&read_buffer);
  ASSERT_TRUE(read_result.fin);
  EXPECT_EQ(read_buffer, "first");
}

// Test backend that captures request headers for inspection.
class HeaderCapturingBackend : public quic::test::QuicTestBackend {
 public:
  quic::QuicSimpleServerBackend::WebTransportResponse
  ProcessWebTransportRequest(const quiche::HttpHeaderBlock& request_headers,
                             quic::WebTransportSession* session) override {
    for (const auto& [name, value] : request_headers) {
      captured_headers_.emplace_back(std::string(name), std::string(value));
    }
    return QuicTestBackend::ProcessWebTransportRequest(request_headers,
                                                       session);
  }

  const std::vector<std::pair<std::string, std::string>>& captured_headers()
      const {
    return captured_headers_;
  }

 private:
  std::vector<std::pair<std::string, std::string>> captured_headers_;
};

class DedicatedWebTransportHttp3HeadersTest
    : public DedicatedWebTransportHttp3Test {
 public:
  ~DedicatedWebTransportHttp3HeadersTest() override {
    if (server_ != nullptr) {
      server_->Shutdown();
      server_.reset();
    }
  }

  void StartServerWithCapture() {
    capturing_backend_.set_enable_webtransport(true);
    server_ = std::make_unique<QuicSimpleServer>(
        quic::test::crypto_test_utils::ProofSourceForTesting(),
        quic::QuicConfig(), quic::QuicCryptoServerConfig::ConfigOptions(),
        AllSupportedQuicVersions(), &capturing_backend_);
    ASSERT_TRUE(server_->CreateUDPSocketAndListen(
        quic::QuicSocketAddress(quiche::QuicheIpAddress::Any6(), /*port=*/0)));
    port_ = server_->server_address().port();
  }

 protected:
  HeaderCapturingBackend capturing_backend_;
};

// Verify that additional_headers with mixed casing are lowercased and that
// duplicate names (differing only in case) have their values combined.
TEST_F(DedicatedWebTransportHttp3HeadersTest,
       AdditionalHeadersCasingAndDuplicates) {
  StartServerWithCapture();
  WebTransportParameters parameters;
  parameters.additional_headers = {
      {"X-Custom", "first"},
      {"x-custom", "second"},
  };
  client_ = std::make_unique<DedicatedWebTransportHttp3Client>(
      GetURL("/echo"), origin_, &visitor_, anonymization_key_,
      handles::kInvalidNetworkHandle, context_.get(), parameters);

  EXPECT_CALL(visitor_, OnBeforeConnect);
  EXPECT_CALL(visitor_, OnConnected).WillOnce(StopRunning());
  client_->Connect();
  Run();
  ASSERT_TRUE(client_->session() != nullptr);

  // Find x-custom in the captured headers. With AppendValueOrAddHeader, both
  // values are combined with a null separator (quiche's internal format).
  // With operator[], only "second" would be present.
  std::string custom_value;
  for (const auto& [name, value] : capturing_backend_.captured_headers()) {
    if (name == "x-custom") {
      custom_value = value;
      break;
    }
  }
  EXPECT_THAT(custom_value, ::testing::HasSubstr("first"));
  EXPECT_THAT(custom_value, ::testing::HasSubstr("second"));
}

TEST_F(DedicatedWebTransportHttp3Test, DefaultPragueCubicDisabledByDefault) {
  StartServer();
  client_ = std::make_unique<DedicatedWebTransportHttp3Client>(
      GetURL("/echo"), origin_, &visitor_, anonymization_key_,
      handles::kInvalidNetworkHandle, context_.get(), WebTransportParameters());

  EXPECT_CALL(visitor_, OnConnected).WillOnce(StopRunning());
  client_->Connect();
  Run();
  ASSERT_TRUE(client_->connection_for_testing() != nullptr);
  EXPECT_EQ(client_->connection_for_testing()
                ->sent_packet_manager()
                .GetSendAlgorithm()
                ->GetCongestionControlType(),
            quic::kCubicBytes);
}

TEST_F(DedicatedWebTransportHttp3Test, DefaultPragueCubicEnabled) {
  AddScopedFeatureList().InitAndEnableFeature(
      features::kQuicDefaultPragueCubic);
  StartServer();
  client_ = std::make_unique<DedicatedWebTransportHttp3Client>(
      GetURL("/echo"), origin_, &visitor_, anonymization_key_,
      handles::kInvalidNetworkHandle, context_.get(), WebTransportParameters());

  EXPECT_CALL(visitor_, OnConnected).WillOnce(StopRunning());
  client_->Connect();
  Run();
  ASSERT_TRUE(client_->connection_for_testing() != nullptr);
  EXPECT_EQ(client_->connection_for_testing()
                ->sent_packet_manager()
                .GetSendAlgorithm()
                ->GetCongestionControlType(),
            quic::kPragueCubic);
}

TEST_F(DedicatedWebTransportHttp3Test,
       DefaultPragueCubicDoesNotOverrideReloadableFlag) {
  AddScopedFeatureList().InitAndEnableFeature(
      features::kQuicDefaultPragueCubic);
  SetQuicReloadableFlag(quic_default_to_bbr, true);
  StartServer();
  client_ = std::make_unique<DedicatedWebTransportHttp3Client>(
      GetURL("/echo"), origin_, &visitor_, anonymization_key_,
      handles::kInvalidNetworkHandle, context_.get(), WebTransportParameters());

  EXPECT_CALL(visitor_, OnConnected).WillOnce(StopRunning());
  client_->Connect();
  Run();
  ASSERT_TRUE(client_->connection_for_testing() != nullptr);
  EXPECT_EQ(client_->connection_for_testing()
                ->sent_packet_manager()
                .GetSendAlgorithm()
                ->GetCongestionControlType(),
            quic::kBBR);
}

TEST_F(DedicatedWebTransportHttp3Test,
       DefaultPragueCubicOverriddenByCongestionControlHint) {
  AddScopedFeatureList().InitAndEnableFeature(
      features::kQuicDefaultPragueCubic);
  StartServer();
  WebTransportParameters parameters;
  parameters.congestion_control_hint =
      WebTransportParameters::CongestionControlHint::kThroughput;
  client_ = std::make_unique<DedicatedWebTransportHttp3Client>(
      GetURL("/echo"), origin_, &visitor_, anonymization_key_,
      handles::kInvalidNetworkHandle, context_.get(), parameters);

  EXPECT_CALL(visitor_, OnConnected).WillOnce(StopRunning());
  client_->Connect();
  Run();
  ASSERT_TRUE(client_->connection_for_testing() != nullptr);
  EXPECT_EQ(client_->connection_for_testing()
                ->sent_packet_manager()
                .GetSendAlgorithm()
                ->GetCongestionControlType(),
            quic::kBBRv2);
}

TEST_F(DedicatedWebTransportHttp3Test,
       DefaultPragueCubicOverriddenByClientConnectionOption) {
  AddScopedFeatureList().InitAndEnableFeature(
      features::kQuicDefaultPragueCubic);
  context_->quic_context()->params()->client_connection_options = {quic::kCQBC};
  StartServer();
  client_ = std::make_unique<DedicatedWebTransportHttp3Client>(
      GetURL("/echo"), origin_, &visitor_, anonymization_key_,
      handles::kInvalidNetworkHandle, context_.get(), WebTransportParameters());

  EXPECT_CALL(visitor_, OnConnected).WillOnce(StopRunning());
  client_->Connect();
  Run();
  ASSERT_TRUE(client_->connection_for_testing() != nullptr);
  EXPECT_EQ(client_->connection_for_testing()
                ->sent_packet_manager()
                .GetSendAlgorithm()
                ->GetCongestionControlType(),
            quic::kCubicBytes);
}

class TestingDedicatedWebTransportHttp3Client
    : public DedicatedWebTransportHttp3Client {
 public:
  using DedicatedWebTransportHttp3Client::DedicatedWebTransportHttp3Client;

  bool OnPacket(const quic::QuicReceivedPacket& packet,
                const quic::QuicSocketAddress& local_address,
                const quic::QuicSocketAddress& peer_address) override {
    const bool result = DedicatedWebTransportHttp3Client::OnPacket(
        packet, local_address, peer_address);
    if (on_packet_callback_) {
      // Copy before running so the callback may destroy `this`.
      base::RepeatingClosure callback = on_packet_callback_;
      callback.Run();
    }
    return result;
  }

  void set_on_packet_callback(base::RepeatingClosure callback) {
    on_packet_callback_ = std::move(callback);
  }

 private:
  base::RepeatingClosure on_packet_callback_;
};

TEST_F(DedicatedWebTransportHttp3Test, DeletedDuringOnPacketWithDaop) {
  // UDPSocketWin::ReadMultiple() is not implemented (NOTREACHED), so only
  // enable kQuicUseReadMultiple on POSIX and Fuchsia; on Windows this still
  // exercises DAOP teardown in the single-read loop.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatureState(
      features::kQuicUseReadMultiple,
      BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_FUCHSIA));
  context_->quic_context()->params()->client_connection_options = {quic::kDAOP};

  StartServer();
  auto testing_client =
      std::make_unique<TestingDedicatedWebTransportHttp3Client>(
          GetURL("/echo"), origin_, &visitor_, anonymization_key_,
          handles::kInvalidNetworkHandle, context_.get(),
          WebTransportParameters());
  raw_ptr<TestingDedicatedWebTransportHttp3Client> raw_client =
      testing_client.get();
  client_ = std::move(testing_client);

  EXPECT_CALL(visitor_, OnBeforeConnect);
  EXPECT_CALL(visitor_, OnConnected).WillOnce(StopRunning());
  client_->Connect();
  Run();
  ASSERT_TRUE(client_->session() != nullptr);

  // Teardown must not notify `visitor_`.
  EXPECT_CALL(visitor_, OnClosed(_)).Times(0);
  EXPECT_CALL(visitor_, OnError(_)).Times(0);
  EXPECT_CALL(visitor_, OnConnectionFailed(_)).Times(0);

  int packets_seen = 0;
  raw_client->set_on_packet_callback(base::BindLambdaForTesting([&]() {
    if (++packets_seen == 2) {
      raw_client = nullptr;
      client_.reset();
      if (run_loop_) {
        run_loop_->Quit();
      }
    }
  }));

  // Send enough data for the echo server to respond with multiple packets so
  // an ACK is due while the packet reader holds a ScopedAckDeferrer.
  quic::WebTransportStream* stream =
      client_->session()->OpenOutgoingUnidirectionalStream();
  ASSERT_TRUE(stream != nullptr);
  EXPECT_TRUE(stream->Write(std::string(4096, 'a')));
  EXPECT_TRUE(stream->SendFin());

  Run();
  EXPECT_FALSE(client_);

  base::RunLoop pending_tasks;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, pending_tasks.QuitClosure());
  pending_tasks.Run();
}

}  // namespace
}  // namespace net::test
