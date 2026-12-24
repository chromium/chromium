// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/websockets/websocket_handshake_stream_create_helper.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/default_tick_clock.h"
#include "base/time/time.h"
#include "net/base/auth.h"
#include "net/base/completion_once_callback.h"
#include "net/base/connection_endpoint_metadata.h"
#include "net/base/features.h"
#include "net/base/host_port_pair.h"
#include "net/base/ip_address.h"
#include "net/base/ip_endpoint.h"
#include "net/base/load_flags.h"
#include "net/base/load_timing_info.h"
#include "net/base/net_error_details.h"
#include "net/base/net_errors.h"
#include "net/base/network_anonymization_key.h"
#include "net/base/network_handle.h"
#include "net/base/privacy_mode.h"
#include "net/base/proxy_chain.h"
#include "net/base/proxy_server.h"
#include "net/base/request_priority.h"
#include "net/base/session_usage.h"
#include "net/base/test_completion_callback.h"
#include "net/cert/cert_verify_result.h"
#include "net/dns/public/host_resolver_results.h"
#include "net/dns/public/secure_dns_policy.h"
#include "net/http/http_connection_info.h"
#include "net/http/http_request_info.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_response_info.h"
#include "net/http/transport_security_state.h"
#include "net/log/net_log.h"
#include "net/log/net_log_with_source.h"
#include "net/quic/address_utils.h"
#include "net/quic/crypto/proof_verifier_chromium.h"
#include "net/quic/mock_crypto_client_stream_factory.h"
#include "net/quic/mock_quic_data.h"
#include "net/quic/quic_chromium_alarm_factory.h"
#include "net/quic/quic_chromium_client_session_peer.h"
#include "net/quic/quic_chromium_connection_helper.h"
#include "net/quic/quic_chromium_packet_reader.h"
#include "net/quic/quic_chromium_packet_writer.h"
#include "net/quic/quic_context.h"
#include "net/quic/quic_http_stream.h"
#include "net/quic/quic_http_utils.h"
#include "net/quic/quic_server_info.h"
#include "net/quic/quic_session_alias_key.h"
#include "net/quic/quic_session_key.h"
#include "net/quic/quic_test_packet_maker.h"
#include "net/quic/test_quic_crypto_client_config_handle.h"
#include "net/quic/test_task_runner.h"
#include "net/socket/client_socket_handle.h"
#include "net/socket/client_socket_pool.h"
#include "net/socket/connect_job.h"
#include "net/socket/socket_tag.h"
#include "net/socket/socket_test_util.h"
#include "net/socket/websocket_endpoint_lock_manager.h"
#include "net/spdy/multiplexed_session_creation_initiator.h"
#include "net/spdy/spdy_session_key.h"
#include "net/spdy/spdy_stream_test_util.h"
#include "net/spdy/spdy_test_util_common.h"
#include "net/ssl/ssl_config_service_defaults.h"
#include "net/ssl/ssl_info.h"
#include "net/test/cert_test_util.h"
#include "net/test/gtest_util.h"
#include "net/test/test_data_directory.h"
#include "net/test/test_with_task_environment.h"
#include "net/third_party/quiche/src/quiche/common/http/http_header_block.h"
#include "net/third_party/quiche/src/quiche/common/platform/api/quiche_flags.h"
#include "net/third_party/quiche/src/quiche/http2/core/spdy_protocol.h"
#include "net/third_party/quiche/src/quiche/quic/core/crypto/quic_crypto_client_config.h"
#include "net/third_party/quiche/src/quiche/quic/core/http/http_constants.h"
#include "net/third_party/quiche/src/quiche/quic/core/http/http_encoder.h"
#include "net/third_party/quiche/src/quiche/quic/core/http/http_frames.h"
#include "net/third_party/quiche/src/quiche/quic/core/qpack/qpack_decoder.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_connection.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_connection_id.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_error_codes.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_packets.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_stream_priority.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_time.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_types.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_utils.h"
#include "net/third_party/quiche/src/quiche/quic/core/quic_versions.h"
#include "net/third_party/quiche/src/quiche/quic/platform/api/quic_socket_address.h"
#include "net/third_party/quiche/src/quiche/quic/platform/api/quic_test.h"
#include "net/third_party/quiche/src/quiche/quic/test_tools/crypto_test_utils.h"
#include "net/third_party/quiche/src/quiche/quic/test_tools/mock_clock.h"
#include "net/third_party/quiche/src/quiche/quic/test_tools/mock_connection_id_generator.h"
#include "net/third_party/quiche/src/quiche/quic/test_tools/mock_random.h"
#include "net/third_party/quiche/src/quiche/quic/test_tools/qpack/qpack_test_utils.h"
#include "net/third_party/quiche/src/quiche/quic/test_tools/quic_test_utils.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "net/websockets/websocket_basic_handshake_stream.h"
#include "net/websockets/websocket_event_interface.h"
#include "net/websockets/websocket_stream.h"
#include "net/websockets/websocket_test_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/scheme_host_port.h"
#include "url/url_constants.h"

namespace net {
class HttpNetworkSession;
class URLRequest;
class WebSocketHttp2HandshakeStream;
class WebSocketHttp3HandshakeStream;
class X509Certificate;
struct WebSocketHandshakeRequestInfo;
struct WebSocketHandshakeResponseInfo;
}  // namespace net

using ::net::test::IsError;
using ::net::test::IsOk;
using ::testing::_;
using ::testing::StrictMock;
using ::testing::TestWithParam;
using ::testing::Values;

namespace net {
namespace {

enum HandshakeStreamType {
  BASIC_HANDSHAKE_STREAM,
  HTTP2_HANDSHAKE_STREAM,
  HTTP3_HANDSHAKE_STREAM
};

constexpr char kPath[] = "/";
constexpr char kHost[] = "www.example.org";
constexpr char kOrigin[] = "http://origin.example.org";
const GURL kUrl("wss://www.example.org/");

HttpRequestInfo CreateDefaultRequestInfo() {
  HttpRequestInfo request_info;
  request_info.url = kUrl;
  request_info.method = "GET";
  request_info.load_flags = LOAD_DISABLE_CACHE;
  request_info.traffic_annotation =
      MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS);
  return request_info;
}

// This class encapsulates the details of creating a mock ClientSocketHandle.
class MockClientSocketHandleFactory {
 public:
  MockClientSocketHandleFactory()
      : common_connect_job_params_(
            socket_factory_maker_.factory(),
            /*host_resolver=*/nullptr,
            /*http_auth_cache=*/nullptr,
            /*http_auth_handler_factory=*/nullptr,
            /*spdy_session_pool=*/nullptr,
            /*quic_supported_versions=*/nullptr,
            /*quic_session_pool=*/nullptr,
            /*proxy_delegate=*/nullptr,
            /*http_user_agent_settings=*/nullptr,
            /*ssl_client_context=*/nullptr,
            /*socket_performance_watcher_factory=*/nullptr,
            /*network_quality_estimator=*/nullptr,
            /*net_log=*/nullptr,
            /*websocket_endpoint_lock_manager=*/nullptr,
            /*http_server_properties=*/nullptr,
            /*alpn_protos=*/nullptr,
            /*application_settings=*/nullptr,
            /*ignore_certificate_errors=*/nullptr,
            /*early_data_enabled=*/nullptr),
        pool_(1, 1, &common_connect_job_params_) {
    ssl_data_.ssl_info.cert =
        ImportCertFromFile(GetTestCertsDirectory(), "wildcard.pem");
  }

  MockClientSocketHandleFactory(const MockClientSocketHandleFactory&) = delete;
  MockClientSocketHandleFactory& operator=(
      const MockClientSocketHandleFactory&) = delete;

  // The created socket expects |expect_written| to be written to the socket,
  // and will respond with |return_to_read|. The test will fail if the expected
  // text is not written, or if all the bytes are not read.
  std::unique_ptr<ClientSocketHandle> CreateClientSocketHandle(
      const std::string& expect_written,
      const std::string& return_to_read) {
    socket_factory_maker_.SetExpectations(expect_written, return_to_read);
    return CreateInitializedSocketHandle();
  }

  std::unique_ptr<ClientSocketHandle> CreateFailingClientSocketHandle() {
    static const MockWrite kWrites[] = {
        MockWrite(SYNCHRONOUS, ERR_CONNECTION_REFUSED, 0)};
    auto socket_data = std::make_unique<SequencedSocketData>(
        base::span<const MockRead>(), kWrites);
    socket_data->set_connect_data(MockConnect(SYNCHRONOUS, OK));
    socket_factory_maker_.AddRawExpectations(std::move(socket_data));
    return CreateInitializedSocketHandle();
  }

 private:
  std::unique_ptr<ClientSocketHandle> CreateInitializedSocketHandle() {
    auto socket_handle = std::make_unique<ClientSocketHandle>();
    socket_handle->Init(
        ClientSocketPool::GroupId(
            url::SchemeHostPort(url::kHttpScheme, "a", 80),
            PrivacyMode::PRIVACY_MODE_DISABLED, NetworkAnonymizationKey(),
            SecureDnsPolicy::kAllow, /*disable_cert_network_fetches=*/false,
            handles::kInvalidNetworkHandle),
        scoped_refptr<ClientSocketPool::SocketParams>(),
        /*proxy_annotation_tag=*/std::nullopt, MEDIUM, SocketTag(),
        ClientSocketPool::RespectLimits::ENABLED, CompletionOnceCallback(),
        ClientSocketPool::ProxyAuthCallback(), &pool_, NetLogWithSource());

    // Wrap the transport socket with an SSL layer so that GetSSLInfo() returns
    // valid certificate information.
    std::unique_ptr<StreamSocket> transport = socket_handle->PassSocket();
    auto ssl_socket = std::make_unique<MockSSLClientSocket>(
        std::move(transport), HostPortPair(kHost, 443), SSLConfig(),
        &ssl_data_);
    EXPECT_THAT(ssl_socket->Connect(CompletionOnceCallback()), IsOk());
    socket_handle->SetSocket(std::move(ssl_socket));

    return socket_handle;
  }
  WebSocketMockClientSocketFactoryMaker socket_factory_maker_;
  const CommonConnectJobParams common_connect_job_params_;
  MockTransportClientSocketPool pool_;
  SSLSocketDataProvider ssl_data_{SYNCHRONOUS, OK};
};

class TestConnectDelegate : public WebSocketStream::ConnectDelegate {
 public:
  ~TestConnectDelegate() override = default;

  void OnCreateRequest(URLRequest* request) override {}
  int OnURLRequestConnected(URLRequest* request,
                            const TransportInfo& info,
                            CompletionOnceCallback) override {
    return OK;
  }
  void OnSuccess(
      std::unique_ptr<WebSocketStream> stream,
      std::unique_ptr<WebSocketHandshakeResponseInfo> response) override {}
  void OnFailure(const std::string& failure_message,
                 int net_error,
                 std::optional<int> response_code) override {}
  void OnStartOpeningHandshake(
      std::unique_ptr<WebSocketHandshakeRequestInfo> request) override {}
  void OnSSLCertificateError(
      std::unique_ptr<WebSocketEventInterface::SSLErrorCallbacks>
          ssl_error_callbacks,
      int net_error,
      const SSLInfo& ssl_info,
      bool fatal) override {}
  int OnAuthRequired(const AuthChallengeInfo& auth_info,
                     scoped_refptr<HttpResponseHeaders> response_headers,
                     const IPEndPoint& host_port_pair,
                     base::OnceCallback<void(const AuthCredentials*)> callback,
                     std::optional<AuthCredentials>* credentials) override {
    *credentials = std::nullopt;
    return OK;
  }
};

class MockWebSocketStreamRequestAPI : public WebSocketStreamRequestAPI {
 public:
  ~MockWebSocketStreamRequestAPI() override = default;

  MOCK_METHOD1(OnBasicHandshakeStreamCreated,
               void(WebSocketBasicHandshakeStream* handshake_stream));
  MOCK_METHOD1(OnHttp2HandshakeStreamCreated,
               void(WebSocketHttp2HandshakeStream* handshake_stream));
  MOCK_METHOD1(OnHttp3HandshakeStreamCreated,
               void(WebSocketHttp3HandshakeStream* handshake_stream));
  MOCK_METHOD3(OnFailure,
               void(const std::string& message,
                    int net_error,
                    std::optional<int> response_code));
};

// Interface for stream-type-specific handshake test setup. Implementations
// provide mock data, session creation, and handshake logic for each transport.
class HandshakeStreamTestSetup {
 public:
  virtual ~HandshakeStreamTestSetup() = default;

  // Sets up EXPECT_CALLs on the stream request mock.
  virtual void SetUpExpectations(
      MockWebSocketStreamRequestAPI& stream_request) = 0;

  // Sets up mock data and creates the handshake stream.
  virtual std::unique_ptr<WebSocketHandshakeStreamBase> CreateStream(
      WebSocketHandshakeStreamCreateHelper& create_helper,
      const WebSocketExtraHeaders& extra_request_headers,
      const WebSocketExtraHeaders& extra_response_headers,
      std::optional<RequestPriority> request_priority) = 0;

  // Sets up mock data where writing the request headers fails synchronously,
  // and creates the handshake stream.
  virtual std::unique_ptr<WebSocketHandshakeStreamBase>
  CreateStreamWithWriteError(
      WebSocketHandshakeStreamCreateHelper& create_helper) = 0;

  // Performs the SendRequest + ReadResponseHeaders handshake steps,
  // handling sync/async differences per stream type.
  virtual void DoHandshake(WebSocketHandshakeStreamBase* handshake,
                           const HttpRequestHeaders& headers,
                           HttpResponseInfo* response) = 0;
};

class BasicHandshakeStreamTestSetup : public HandshakeStreamTestSetup {
 public:
  void SetUpExpectations(
      MockWebSocketStreamRequestAPI& stream_request) override {
    EXPECT_CALL(stream_request, OnBasicHandshakeStreamCreated(_))
        .WillOnce([](WebSocketBasicHandshakeStream* handshake_stream) {
          handshake_stream->SetWebSocketKeyForTesting(
              "dGhlIHNhbXBsZSBub25jZQ==");
        });
  }

  std::unique_ptr<WebSocketHandshakeStreamBase> CreateStream(
      WebSocketHandshakeStreamCreateHelper& create_helper,
      const WebSocketExtraHeaders& extra_request_headers,
      const WebSocketExtraHeaders& extra_response_headers,
      std::optional<RequestPriority> request_priority) override {
    std::unique_ptr<ClientSocketHandle> socket_handle =
        socket_handle_factory_.CreateClientSocketHandle(
            WebSocketStandardRequest(
                kPath, kHost, url::Origin::Create(GURL(kOrigin)),
                /*send_additional_request_headers=*/{}, extra_request_headers),
            WebSocketStandardResponse(
                WebSocketExtraHeadersToString(extra_response_headers)));

    return create_helper.CreateBasicStream(std::move(socket_handle), false,
                                           &websocket_endpoint_lock_manager_);
  }

  std::unique_ptr<WebSocketHandshakeStreamBase> CreateStreamWithWriteError(
      WebSocketHandshakeStreamCreateHelper& create_helper) override {
    return create_helper.CreateBasicStream(
        socket_handle_factory_.CreateFailingClientSocketHandle(), false,
        &websocket_endpoint_lock_manager_);
  }

  void DoHandshake(WebSocketHandshakeStreamBase* handshake,
                   const HttpRequestHeaders& headers,
                   HttpResponseInfo* response) override {
    TestCompletionCallback request_callback;
    int rv =
        handshake->SendRequest(headers, response, request_callback.callback());
    EXPECT_THAT(rv, IsOk());

    TestCompletionCallback response_callback;
    rv = handshake->ReadResponseHeaders(response_callback.callback());
    EXPECT_THAT(rv, IsOk());
    EXPECT_EQ(101, response->headers->response_code());
    EXPECT_TRUE(response->headers->HasHeaderValue("Connection", "Upgrade"));
    EXPECT_TRUE(response->headers->HasHeaderValue("Upgrade", "websocket"));
  }

 private:
  MockClientSocketHandleFactory socket_handle_factory_;
  WebSocketEndpointLockManager websocket_endpoint_lock_manager_;
};

class Http2HandshakeStreamTestSetup : public HandshakeStreamTestSetup {
 public:
  void SetUpExpectations(
      MockWebSocketStreamRequestAPI& stream_request) override {
    EXPECT_CALL(stream_request, OnHttp2HandshakeStreamCreated(_)).Times(1);
  }

  std::unique_ptr<WebSocketHandshakeStreamBase> CreateStream(
      WebSocketHandshakeStreamCreateHelper& create_helper,
      const WebSocketExtraHeaders& extra_request_headers,
      const WebSocketExtraHeaders& extra_response_headers,
      std::optional<RequestPriority> request_priority) override {
    SpdyTestUtil spdy_util;
    quiche::HttpHeaderBlock request_header_block =
        WebSocketHttp2Request(kPath, kHost, kOrigin, extra_request_headers);
    request_headers_frame_ = spdy_util.ConstructSpdyHeaders(
        1, std::move(request_header_block), DEFAULT_PRIORITY, false);

    quiche::HttpHeaderBlock response_header_block =
        WebSocketHttp2Response(extra_response_headers);
    response_headers_frame_ = spdy_util.ConstructSpdyResponseHeaders(
        1, std::move(response_header_block), false);

    writes_.push_back(CreateMockWrite(request_headers_frame_, 0));
    reads_.push_back(CreateMockRead(response_headers_frame_, 1));
    reads_.emplace_back(ASYNC, 0, 2);

    return CreateHttp2StreamFromSocketData(create_helper);
  }

  std::unique_ptr<WebSocketHandshakeStreamBase> CreateStreamWithWriteError(
      WebSocketHandshakeStreamCreateHelper& create_helper) override {
    // The first write fails the HEADERS frame; SpdySession::DoDrainSession()
    // then attempts to write a GOAWAY frame for ERR_CONNECTION_REFUSED, which
    // fails on the second write.
    writes_.emplace_back(SYNCHRONOUS, ERR_CONNECTION_REFUSED, 0);
    writes_.emplace_back(SYNCHRONOUS, ERR_CONNECTION_REFUSED, 1);
    reads_.emplace_back(ASYNC, 0, 2);

    return CreateHttp2StreamFromSocketData(create_helper);
  }

  void DoHandshake(WebSocketHandshakeStreamBase* handshake,
                   const HttpRequestHeaders& headers,
                   HttpResponseInfo* response) override {
    TestCompletionCallback request_callback;
    int rv =
        handshake->SendRequest(headers, response, request_callback.callback());
    EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
    rv = request_callback.WaitForResult();
    EXPECT_THAT(rv, IsOk());

    TestCompletionCallback response_callback;
    rv = handshake->ReadResponseHeaders(response_callback.callback());
    EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
    rv = response_callback.WaitForResult();
    EXPECT_THAT(rv, IsOk());

    EXPECT_EQ(200, response->headers->response_code());
    EXPECT_EQ(response->connection_info, HttpConnectionInfo::kHTTP2);

    // HTTP/2 streams don't populate net error details.
    NetErrorDetails details;
    handshake->PopulateNetErrorDetails(&details);
    EXPECT_EQ(details.connection_info, HttpConnectionInfo::kUNKNOWN);
  }

  std::unique_ptr<WebSocketHandshakeStreamBase> CreateStreamForRawSocketData(
      WebSocketHandshakeStreamCreateHelper& create_helper,
      std::vector<MockRead> reads,
      std::vector<MockWrite> writes) {
    reads_ = std::move(reads);
    writes_ = std::move(writes);
    return CreateHttp2StreamFromSocketData(create_helper);
  }

  SequencedSocketData* data() { return data_.get(); }
  base::WeakPtr<SpdySession> spdy_session() { return spdy_session_; }

 private:
  std::unique_ptr<WebSocketHandshakeStreamBase> CreateHttp2StreamFromSocketData(
      WebSocketHandshakeStreamCreateHelper& create_helper) {
    data_ = std::make_unique<SequencedSocketData>(reads_, writes_);
    ssl_ = std::make_unique<SSLSocketDataProvider>(ASYNC, OK);
    ssl_->ssl_info.cert =
        ImportCertFromFile(GetTestCertsDirectory(), "wildcard.pem");

    session_deps_ = std::make_unique<SpdySessionDependencies>();
    session_deps_->socket_factory->AddSocketDataProvider(data_.get());
    session_deps_->socket_factory->AddSSLSocketDataProvider(ssl_.get());

    http_network_session_ =
        SpdySessionDependencies::SpdyCreateSession(session_deps_.get());
    const SpdySessionKey key(
        HostPortPair::FromURL(kUrl), PRIVACY_MODE_DISABLED,
        ProxyChain::Direct(), SessionUsage::kDestination, SocketTag(),
        NetworkAnonymizationKey(), SecureDnsPolicy::kAllow,
        /*disable_cert_verification_network_fetches=*/false,
        handles::kInvalidNetworkHandle);
    spdy_session_ =
        CreateSpdySession(http_network_session_.get(), key, NetLogWithSource());

    return create_helper.CreateHttp2Stream(spdy_session_, /*dns_aliases=*/{});
  }
  spdy::SpdySerializedFrame request_headers_frame_;
  spdy::SpdySerializedFrame response_headers_frame_;
  std::vector<MockWrite> writes_;
  std::vector<MockRead> reads_;
  std::unique_ptr<SequencedSocketData> data_;
  std::unique_ptr<SSLSocketDataProvider> ssl_;
  std::unique_ptr<SpdySessionDependencies> session_deps_;
  std::unique_ptr<HttpNetworkSession> http_network_session_;
  base::WeakPtr<SpdySession> spdy_session_;
};

class Http3HandshakeStreamTestSetup : public HandshakeStreamTestSetup {
 public:
  Http3HandshakeStreamTestSetup()
      : quic_version_(quic::QuicTransportVersion::QUIC_VERSION_IETF_RFC_V1),
        connection_id_(quic::test::TestConnectionId(2)),
        client_maker_(quic_version_,
                      connection_id_,
                      &clock_,
                      "mail.example.org",
                      quic::Perspective::IS_CLIENT,
                      /*client_priority_uses_incremental=*/false),
        server_maker_(quic_version_,
                      connection_id_,
                      &clock_,
                      "mail.example.org",
                      quic::Perspective::IS_SERVER,
                      /*client_priority_uses_incremental=*/false),
        mock_quic_data_(quic_version_) {
    FLAGS_quic_enable_http3_grease_randomness = false;
    clock_.AdvanceTime(quic::QuicTime::Delta::FromMilliseconds(20));
    quic::QuicEnableVersion(quic_version_);
  }

  void SetUpExpectations(
      MockWebSocketStreamRequestAPI& stream_request) override {
    EXPECT_CALL(stream_request, OnHttp3HandshakeStreamCreated(_)).Times(1);
  }

  std::unique_ptr<WebSocketHandshakeStreamBase> CreateStream(
      WebSocketHandshakeStreamCreateHelper& create_helper,
      const WebSocketExtraHeaders& extra_request_headers,
      const WebSocketExtraHeaders& extra_response_headers,
      std::optional<RequestPriority> request_priority) override {
    SetUpMockQuicData(extra_request_headers, extra_response_headers,
                      request_priority);
    InitializeQuicSession();
    return CreateHttp3StreamFromSession(create_helper);
  }

  std::unique_ptr<WebSocketHandshakeStreamBase> CreateStreamWithWriteError(
      WebSocketHandshakeStreamCreateHelper& create_helper) override {
    mock_quic_data_.AddWrite(
        SYNCHRONOUS,
        client_maker_.MakeInitialSettingsPacket(/*packet_number=*/1));
    mock_quic_data_.AddWrite(SYNCHRONOUS, ERR_CONNECTION_REFUSED);
    mock_quic_data_.AddRead(SYNCHRONOUS, ERR_IO_PENDING);

    InitializeQuicSession();
    return CreateHttp3StreamFromSession(create_helper);
  }

  std::unique_ptr<WebSocketHandshakeStreamBase>
  CreateStreamWithExhaustedStreamLimit(
      WebSocketHandshakeStreamCreateHelper& create_helper,
      size_t max_open_streams) {
    const quic::QuicStreamId client_data_stream_id(
        quic::QuicUtils::GetFirstBidirectionalStreamId(
            quic_version_.transport_version, quic::Perspective::IS_CLIENT) +
        max_open_streams *
            quic::QuicUtils::StreamIdDelta(quic_version_.transport_version));

    quiche::HttpHeaderBlock request_header_block =
        WebSocketHttp2Request(kPath, kHost, kOrigin, {});

    int packet_number = 1;
    mock_quic_data_.AddWrite(
        SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(packet_number++));
    mock_quic_data_.AddWrite(
        SYNCHRONOUS,
        client_maker_.Packet(packet_number++)
            .AddStreamsBlockedFrame(/*control_frame_id=*/1, max_open_streams,
                                    /*unidirectional=*/false)
            .Build());
    mock_quic_data_.AddWrite(
        ASYNC, client_maker_.MakeRequestHeadersPacket(
                   packet_number++, client_data_stream_id,
                   /*fin=*/false, ConvertRequestPriorityToQuicPriority(LOWEST),
                   std::move(request_header_block), nullptr));

    quiche::HttpHeaderBlock response_header_block = WebSocketHttp2Response({});
    mock_quic_data_.AddRead(ASYNC,
                            server_maker_.MakeResponseHeadersPacket(
                                /*packet_number=*/1, client_data_stream_id,
                                /*fin=*/false, std::move(response_header_block),
                                /*spdy_headers_frame_length=*/nullptr));
    mock_quic_data_.AddRead(SYNCHRONOUS, ERR_IO_PENDING);
    mock_quic_data_.AddWrite(
        SYNCHRONOUS,
        client_maker_.Packet(packet_number++)
            .AddAckFrame(/*first_received=*/1, /*largest_received=*/1,
                         /*smallest_received=*/0)
            .AddStopSendingFrame(client_data_stream_id,
                                 quic::QUIC_STREAM_CANCELLED)
            .AddRstStreamFrame(client_data_stream_id,
                               quic::QUIC_STREAM_CANCELLED)
            .Build());

    InitializeQuicSession();

    for (size_t i = 0; i < max_open_streams; ++i) {
      EXPECT_TRUE(test::QuicChromiumClientSessionPeer::CreateOutgoingStream(
          session_.get()));
    }

    return CreateHttp3StreamFromSession(create_helper);
  }

  std::unique_ptr<WebSocketHandshakeStreamBase> CreateIdleStreamForGoingAway(
      WebSocketHandshakeStreamCreateHelper& create_helper) {
    mock_quic_data_.AddWrite(
        SYNCHRONOUS,
        client_maker_.MakeInitialSettingsPacket(/*packet_number=*/1));
    mock_quic_data_.AddWrite(
        SYNCHRONOUS,
        client_maker_.Packet(2)
            .AddConnectionCloseFrame(quic::QUIC_PEER_GOING_AWAY,
                                     "Going away with no active streams")
            .Build());
    mock_quic_data_.AddRead(SYNCHRONOUS, ERR_IO_PENDING);

    InitializeQuicSession();
    return CreateHttp3StreamFromSession(create_helper);
  }

  QuicChromiumClientSession* session() { return session_.get(); }
  void ResetSession() { session_.reset(); }

  void DoHandshake(WebSocketHandshakeStreamBase* handshake,
                   const HttpRequestHeaders& headers,
                   HttpResponseInfo* response) override {
    TestCompletionCallback request_callback;
    int rv =
        handshake->SendRequest(headers, response, request_callback.callback());
    EXPECT_THAT(rv, IsOk());

    session_->StartReading();

    TestCompletionCallback response_callback;
    rv = handshake->ReadResponseHeaders(response_callback.callback());
    EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
    rv = response_callback.WaitForResult();
    EXPECT_THAT(rv, IsOk());

    EXPECT_EQ(200, response->headers->response_code());

    // After the handshake, byte counts should reflect the HEADERS
    // frames exchanged over the QUIC stream.
    EXPECT_GT(handshake->GetTotalReceivedBytes().InBytes(), 0);
    EXPECT_GT(handshake->GetTotalSentBytes().InBytes(), 0);

    HttpConnectionInfo expected_connection_info =
        QuicHttpStream::ConnectionInfoFromQuicVersion(quic_version_);
    EXPECT_EQ(response->connection_info, expected_connection_info);

    // HTTP/3 streams populate QUIC-specific net error details.
    NetErrorDetails details;
    handshake->PopulateNetErrorDetails(&details);
    EXPECT_EQ(details.connection_info, expected_connection_info);
  }

 private:
  std::unique_ptr<WebSocketHandshakeStreamBase> CreateHttp3StreamFromSession(
      WebSocketHandshakeStreamCreateHelper& create_helper) {
    std::unique_ptr<QuicChromiumClientSession::Handle> session_handle =
        session_->CreateHandle(
            url::SchemeHostPort(url::kHttpsScheme, "mail.example.org", 80));

    return create_helper.CreateHttp3Stream(std::move(session_handle),
                                           /*dns_aliases=*/{});
  }

  // Configures the mock QUIC packet sequence: initial settings, request
  // headers, response headers, and ACK/cleanup frames.
  void SetUpMockQuicData(const WebSocketExtraHeaders& extra_request_headers,
                         const WebSocketExtraHeaders& extra_response_headers,
                         std::optional<RequestPriority> request_priority) {
    const quic::QuicStreamId client_data_stream_id(
        quic::QuicUtils::GetFirstBidirectionalStreamId(
            quic_version_.transport_version, quic::Perspective::IS_CLIENT));

    quiche::HttpHeaderBlock request_header_block =
        WebSocketHttp2Request(kPath, kHost, kOrigin, extra_request_headers);

    int packet_number = 1;
    mock_quic_data_.AddWrite(
        SYNCHRONOUS, client_maker_.MakeInitialSettingsPacket(packet_number++));

    mock_quic_data_.AddWrite(
        ASYNC, client_maker_.MakeRequestHeadersPacket(
                   packet_number++, client_data_stream_id,
                   /*fin=*/false, ConvertRequestPriorityToQuicPriority(LOWEST),
                   std::move(request_header_block), nullptr));

    quiche::HttpHeaderBlock response_header_block =
        WebSocketHttp2Response(extra_response_headers);

    mock_quic_data_.AddRead(ASYNC,
                            server_maker_.MakeResponseHeadersPacket(
                                /*packet_number=*/1, client_data_stream_id,
                                /*fin=*/false, std::move(response_header_block),
                                /*spdy_headers_frame_length=*/nullptr));

    mock_quic_data_.AddRead(SYNCHRONOUS, ERR_IO_PENDING);

    if (request_priority.has_value()) {
      // `SetPriority()` sends a PRIORITY_UPDATE frame bundled with the
      // ACK, followed by a separate cleanup packet.
      quic::PriorityUpdateFrame priority_update;
      priority_update.prioritized_element_id = client_data_stream_id;
      priority_update.priority_field_value = quic::SerializePriorityFieldValue(
          {ConvertRequestPriorityToQuicPriority(*request_priority),
           quic::HttpStreamPriority::kDefaultIncremental});
      std::string priority_data =
          quic::HttpEncoder::SerializePriorityUpdateFrame(priority_update);
      mock_quic_data_.AddWrite(
          SYNCHRONOUS,
          client_maker_.Packet(packet_number++)
              .AddAckFrame(/*first_received=*/1, /*largest_received=*/1,
                           /*smallest_received=*/0)
              .AddStreamFrame(2, false, priority_data)
              .Build());

      mock_quic_data_.AddWrite(
          SYNCHRONOUS, client_maker_.Packet(packet_number++)
                           .AddStopSendingFrame(client_data_stream_id,
                                                quic::QUIC_STREAM_CANCELLED)
                           .AddRstStreamFrame(client_data_stream_id,
                                              quic::QUIC_STREAM_CANCELLED)
                           .Build());
    } else {
      // ACK and cleanup are sent in a single packet.
      mock_quic_data_.AddWrite(
          SYNCHRONOUS,
          client_maker_.Packet(packet_number++)
              .AddAckFrame(/*first_received=*/1, /*largest_received=*/1,
                           /*smallest_received=*/0)
              .AddStopSendingFrame(client_data_stream_id,
                                   quic::QUIC_STREAM_CANCELLED)
              .AddRstStreamFrame(client_data_stream_id,
                                 quic::QUIC_STREAM_CANCELLED)
              .Build());
    }
  }

  // Creates the QUIC connection, session, and performs the crypto handshake.
  void InitializeQuicSession() {
    IPEndPoint peer_addr(IPAddress(192, 0, 2, 23), 443);

    auto socket = std::make_unique<MockUDPClientSocket>(
        mock_quic_data_.InitializeAndGetSequencedSocketData(), NetLog::Get());
    socket->Connect(peer_addr);

    runner_ = base::MakeRefCounted<test::TestTaskRunner>(&clock_);
    helper_ = std::make_unique<QuicChromiumConnectionHelper>(
        &clock_, &random_generator_);
    alarm_factory_ =
        std::make_unique<QuicChromiumAlarmFactory>(runner_.get(), &clock_);
    auto writer = std::make_unique<QuicChromiumPacketWriter>(
        socket.get(), base::SingleThreadTaskRunner::GetCurrentDefault().get());
    auto connection = std::make_unique<quic::QuicConnection>(
        connection_id_, quic::QuicSocketAddress(),
        net::ToQuicSocketAddress(peer_addr), helper_.get(),
        alarm_factory_.get(), writer.release(), true /* owns_writer */,
        quic::Perspective::IS_CLIENT,
        quic::test::SupportedVersions(quic_version_), connection_id_generator_);
    connection->set_visitor(&visitor_);

    // Load a certificate that is valid for *.example.org
    scoped_refptr<X509Certificate> test_cert(
        ImportCertFromFile(GetTestCertsDirectory(), "wildcard.pem"));
    EXPECT_TRUE(test_cert.get());

    verify_details_.cert_verify_result.verified_cert = test_cert;
    verify_details_.cert_verify_result.is_issued_by_known_root = true;
    crypto_client_stream_factory_.AddProofVerifyDetails(&verify_details_);

    base::TimeTicks dns_end = base::TimeTicks::Now();
    base::TimeTicks dns_start = dns_end - base::Milliseconds(1);

    session_ = std::make_unique<QuicChromiumClientSession>(
        connection.release(), std::move(socket),
        /*stream_factory=*/nullptr, &crypto_client_stream_factory_, &clock_,
        &transport_security_state_, &ssl_config_service_,
        /*server_info=*/nullptr,
        QuicSessionAliasKey(
            url::SchemeHostPort(),
            QuicSessionKey("mail.example.org", 80, PRIVACY_MODE_DISABLED,
                           ProxyChain::Direct(), SessionUsage::kDestination,
                           SocketTag(), NetworkAnonymizationKey(),
                           SecureDnsPolicy::kAllow,
                           /*require_dns_https_alpn=*/false,
                           /*disable_cert_verification_network_fetches=*/false,
                           handles::kInvalidNetworkHandle)),
        /*require_confirmation=*/false,
        /*migrate_session_early_v2=*/false,
        /*migrate_session_on_network_change_v2=*/false,
        /*default_network=*/handles::kInvalidNetworkHandle,
        quic::QuicTime::Delta::FromMilliseconds(
            kDefaultRetransmittableOnWireTimeout.InMilliseconds()),
        /*migrate_idle_session=*/true, /*allow_port_migration=*/false,
        kDefaultIdleSessionMigrationPeriod,
        /*multi_port_probing_interval=*/0, kMaxTimeOnNonDefaultNetwork,
        kMaxMigrationsToNonDefaultNetworkOnWriteError,
        kMaxMigrationsToNonDefaultNetworkOnPathDegrading,
        kQuicYieldAfterPacketsRead,
        quic::QuicTime::Delta::FromMilliseconds(
            kQuicYieldAfterDurationMilliseconds),
        /*cert_verify_flags=*/0, quic::test::DefaultQuicConfig(),
        std::make_unique<TestQuicCryptoClientConfigHandle>(&crypto_config_),
        "CONNECTION_UNKNOWN", dns_start, dns_end,
        /*resolution_details=*/std::nullopt,
        base::DefaultTickClock::GetInstance(),
        base::SingleThreadTaskRunner::GetCurrentDefault().get(),
        /*socket_performance_watcher=*/nullptr, ConnectionEndpointMetadata(),
        /*enable_origin_frame=*/true,
        /*allow_server_preferred_address=*/true,
        MultiplexedSessionCreationInitiator::kUnknown,
        NetLogWithSource::Make(NetLogSourceType::NONE),
        QuicConnectionReuseDetails());

    session_->Initialize();

    // Enable extended CONNECT protocol (required for WebSocket over HTTP/3).
    session_->OnSetting(quic::SETTINGS_ENABLE_CONNECT_PROTOCOL, 1);

    // Blackhole QPACK decoder stream instead of constructing mock writes.
    session_->qpack_decoder()->set_qpack_stream_sender_delegate(
        &noop_qpack_stream_sender_delegate_);
    TestCompletionCallback callback;
    EXPECT_THAT(session_->CryptoConnect(callback.callback()), IsOk());
    EXPECT_TRUE(session_->OneRttKeysAvailable());
  }

  quic::test::QuicFlagSaver flag_saver_;
  const quic::ParsedQuicVersion quic_version_;
  const quic::QuicConnectionId connection_id_;
  quic::MockClock clock_;
  test::QuicTestPacketMaker client_maker_;
  test::QuicTestPacketMaker server_maker_;
  quic::test::MockRandom random_generator_{0};
  quic::test::MockConnectionIdGenerator connection_id_generator_;
  testing::StrictMock<quic::test::MockQuicConnectionVisitor> visitor_;
  quic::QuicCryptoClientConfig crypto_config_{
      quic::test::crypto_test_utils::ProofVerifierForTesting()};
  ProofVerifyDetailsChromium verify_details_;
  MockCryptoClientStreamFactory crypto_client_stream_factory_;
  TransportSecurityState transport_security_state_;
  SSLConfigServiceDefaults ssl_config_service_;
  scoped_refptr<test::TestTaskRunner> runner_;
  std::unique_ptr<QuicChromiumConnectionHelper> helper_;
  std::unique_ptr<QuicChromiumAlarmFactory> alarm_factory_;
  // session_ must be declared after all objects it holds pointers to.
  std::unique_ptr<QuicChromiumClientSession> session_;
  test::MockQuicData mock_quic_data_;
  quic::test::NoopQpackStreamSenderDelegate noop_qpack_stream_sender_delegate_;
};

class WebSocketHandshakeStreamCreateHelperTest
    : public TestWithParam<HandshakeStreamType>,
      public WithTaskEnvironment {
 protected:
  // Performs the handshake without calling Upgrade(), returning the stream
  // for testing HttpStream-level methods.
  std::unique_ptr<WebSocketHandshakeStreamBase> CreateHandshakeStream(
      const std::vector<std::string>& sub_protocols,
      const WebSocketExtraHeaders& extra_request_headers,
      const WebSocketExtraHeaders& extra_response_headers,
      std::optional<RequestPriority> request_priority = std::nullopt) {
    NetLogWithSource net_log;

    WebSocketHandshakeStreamCreateHelper create_helper(
        &connect_delegate_, sub_protocols, &stream_request_);

    setup_ = CreateSetup();
    setup_->SetUpExpectations(stream_request_);
    EXPECT_CALL(stream_request_, OnFailure(_, _, _)).Times(0);

    request_info_ = CreateDefaultRequestInfo();

    auto headers = WebSocketCommonTestHeaders();

    auto handshake =
        setup_->CreateStream(create_helper, extra_request_headers,
                             extra_response_headers, request_priority);

    handshake->RegisterRequest(&request_info_);
    int rv = handshake->InitializeStream(true, DEFAULT_PRIORITY, net_log,
                                         CompletionOnceCallback());
    EXPECT_THAT(rv, IsOk());

    setup_->DoHandshake(handshake.get(), headers, &response_);

    if (request_priority.has_value()) {
      handshake->SetPriority(*request_priority);
    }

    return handshake;
  }

  std::unique_ptr<WebSocketStream> CreateAndInitializeStream(
      const std::vector<std::string>& sub_protocols,
      const WebSocketExtraHeaders& extra_request_headers,
      const WebSocketExtraHeaders& extra_response_headers,
      std::optional<RequestPriority> request_priority = std::nullopt) {
    return CreateHandshakeStream(sub_protocols, extra_request_headers,
                                 extra_response_headers, request_priority)
        ->Upgrade();
  }

  std::unique_ptr<HandshakeStreamTestSetup> CreateSetup() {
    switch (GetParam()) {
      case BASIC_HANDSHAKE_STREAM:
        return std::make_unique<BasicHandshakeStreamTestSetup>();
      case HTTP2_HANDSHAKE_STREAM:
        return std::make_unique<Http2HandshakeStreamTestSetup>();
      case HTTP3_HANDSHAKE_STREAM:
        return std::make_unique<Http3HandshakeStreamTestSetup>();
      default:
        NOTREACHED();
    }
  }

  TestConnectDelegate connect_delegate_;
  StrictMock<MockWebSocketStreamRequestAPI> stream_request_;
  std::unique_ptr<HandshakeStreamTestSetup> setup_;
  HttpRequestInfo request_info_;
  HttpResponseInfo response_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         WebSocketHandshakeStreamCreateHelperTest,
                         Values(BASIC_HANDSHAKE_STREAM,
                                HTTP2_HANDSHAKE_STREAM,
                                HTTP3_HANDSHAKE_STREAM));

// Confirm that the basic case works as expected.
TEST_P(WebSocketHandshakeStreamCreateHelperTest, BasicStream) {
  std::unique_ptr<WebSocketStream> stream =
      CreateAndInitializeStream({}, {}, {});
  EXPECT_EQ("", stream->GetExtensions());
  EXPECT_EQ("", stream->GetSubProtocol());
}

// Verify that the sub-protocols are passed through.
TEST_P(WebSocketHandshakeStreamCreateHelperTest, SubProtocols) {
  std::vector<std::string> sub_protocols;
  sub_protocols.push_back("chat");
  sub_protocols.push_back("superchat");
  std::unique_ptr<WebSocketStream> stream = CreateAndInitializeStream(
      sub_protocols, {{"Sec-WebSocket-Protocol", "chat, superchat"}},
      {{"Sec-WebSocket-Protocol", "superchat"}});
  EXPECT_EQ("superchat", stream->GetSubProtocol());
}

// Verify that extension name is available. Bad extension names are tested in
// websocket_stream_test.cc.
TEST_P(WebSocketHandshakeStreamCreateHelperTest, Extensions) {
  std::unique_ptr<WebSocketStream> stream = CreateAndInitializeStream(
      {}, {}, {{"Sec-WebSocket-Extensions", "permessage-deflate"}});
  EXPECT_EQ("permessage-deflate", stream->GetExtensions());
}

// Verify that extension parameters are available. Bad parameters are tested in
// websocket_stream_test.cc.
TEST_P(WebSocketHandshakeStreamCreateHelperTest, ExtensionParameters) {
  std::unique_ptr<WebSocketStream> stream = CreateAndInitializeStream(
      {}, {},
      {{"Sec-WebSocket-Extensions",
        "permessage-deflate;"
        " client_max_window_bits=14; server_max_window_bits=14;"
        " server_no_context_takeover; client_no_context_takeover"}});

  EXPECT_EQ(
      "permessage-deflate;"
      " client_max_window_bits=14; server_max_window_bits=14;"
      " server_no_context_takeover; client_no_context_takeover",
      stream->GetExtensions());
}

// Verify that `SetPriority()` propagates to the underlying stream.
TEST_P(WebSocketHandshakeStreamCreateHelperTest, BasicStreamWithPriority) {
  std::unique_ptr<WebSocketStream> stream =
      CreateAndInitializeStream({}, {}, {}, MEDIUM);
  EXPECT_EQ("", stream->GetExtensions());
  EXPECT_EQ("", stream->GetSubProtocol());
  EXPECT_TRUE(stream);
}

// Verify that GetLoadTimingInfo, GetSSLInfo, and GetRemoteEndpoint return
// correct results for WebSocket handshake streams.
TEST_P(WebSocketHandshakeStreamCreateHelperTest, GetConnectionDetails) {
  std::unique_ptr<WebSocketHandshakeStreamBase> handshake =
      CreateHandshakeStream({}, {}, {});

  LoadTimingInfo load_timing_info;
  EXPECT_TRUE(handshake->GetLoadTimingInfo(&load_timing_info));

  EXPECT_FALSE(load_timing_info.connect_timing.connect_start.is_null());
  EXPECT_FALSE(load_timing_info.connect_timing.connect_end.is_null());
  EXPECT_LE(load_timing_info.connect_timing.connect_start,
            load_timing_info.connect_timing.connect_end);

  SSLInfo ssl_info;
  handshake->GetSSLInfo(&ssl_info);
  EXPECT_TRUE(ssl_info.is_valid());

  IPEndPoint endpoint;
  EXPECT_THAT(handshake->GetRemoteEndpoint(&endpoint), IsOk());
}

// Verify that a synchronous socket write error during SendRequest does not
// invoke the completion callback re-entrantly while SendRequest is on the
// stack.
TEST_P(WebSocketHandshakeStreamCreateHelperTest, WriteErrorDuringSendRequest) {
  WebSocketHandshakeStreamCreateHelper create_helper(
      &connect_delegate_, /*requested_subprotocols=*/{}, &stream_request_);

  setup_ = CreateSetup();
  setup_->SetUpExpectations(stream_request_);
  EXPECT_CALL(stream_request_, OnFailure(_, _, _)).Times(testing::AtMost(1));

  request_info_ = CreateDefaultRequestInfo();
  bool in_sync_call = false;
  std::unique_ptr<WebSocketHandshakeStreamBase> handshake =
      setup_->CreateStreamWithWriteError(create_helper);
  handshake->RegisterRequest(&request_info_);
  ASSERT_THAT(
      handshake->InitializeStream(true, DEFAULT_PRIORITY, NetLogWithSource(),
                                  CompletionOnceCallback()),
      IsOk());

  auto make_callback = [&](TestCompletionCallback& completion) {
    return base::BindLambdaForTesting(
        [&in_sync_call, &handshake,
         cb = completion.callback()](int result) mutable {
          EXPECT_FALSE(in_sync_call);
          if (result < 0) {
            handshake.reset();
          }
          std::move(cb).Run(result);
        });
  };

  TestCompletionCallback send_callback;
  in_sync_call = true;
  int rv = handshake->SendRequest(WebSocketCommonTestHeaders(), &response_,
                                  make_callback(send_callback));
  in_sync_call = false;

  if (rv == ERR_IO_PENDING) {
    rv = send_callback.WaitForResult();
  } else if (rv == OK) {
    ASSERT_TRUE(handshake);
    TestCompletionCallback read_callback;
    in_sync_call = true;
    rv = handshake->ReadResponseHeaders(make_callback(read_callback));
    in_sync_call = false;
    if (rv == ERR_IO_PENDING) {
      rv = read_callback.WaitForResult();
    }
  }
  EXPECT_LT(rv, 0);
}

class WebSocketHttp3HandshakeStreamTest : public TestWithTaskEnvironment {
 protected:
  void RegisterAndInitializeStream(WebSocketHandshakeStreamBase* handshake) {
    handshake->RegisterRequest(&request_info_);
    ASSERT_THAT(
        handshake->InitializeStream(true, DEFAULT_PRIORITY, NetLogWithSource(),
                                    CompletionOnceCallback()),
        IsOk());
  }

  TestConnectDelegate connect_delegate_;
  StrictMock<MockWebSocketStreamRequestAPI> stream_request_;
  WebSocketHandshakeStreamCreateHelper create_helper_{&connect_delegate_,
                                                      {},
                                                      &stream_request_};
  Http3HandshakeStreamTestSetup setup_;
  HttpRequestInfo request_info_ = CreateDefaultRequestInfo();
  HttpResponseInfo response_;
};

// Verify that when a synchronous socket write error during HTTP/3 SendRequest
// runs its deferred OnClose task before ReadResponseHeaders is called, the
// SendRequest callback is not invoked after SendRequest returned synchronously,
// and ReadResponseHeaders reports the error.
TEST_F(WebSocketHttp3HandshakeStreamTest,
       SendRequestSyncWriteErrorBeforeReadHeaders) {
  setup_.SetUpExpectations(stream_request_);
  base::RunLoop on_failure_run_loop;
  EXPECT_CALL(
      stream_request_,
      OnFailure("Stream closed with error: net::ERR_QUIC_PROTOCOL_ERROR",
                ERR_QUIC_PROTOCOL_ERROR, std::optional<int>()))
      .WillOnce([&] { on_failure_run_loop.Quit(); });

  std::unique_ptr<WebSocketHandshakeStreamBase> handshake =
      setup_.CreateStreamWithWriteError(create_helper_);
  RegisterAndInitializeStream(handshake.get());

  int rv = handshake->SendRequest(
      WebSocketCommonTestHeaders(), &response_,
      base::BindOnce([](int) { ADD_FAILURE() << "Unexpected callback"; }));
  EXPECT_THAT(rv, IsOk());

  // Wait for the deferred OnClose task to run before ReadResponseHeaders is
  // called; the SendRequest callback must not be invoked because SendRequest
  // completed synchronously.
  on_failure_run_loop.Run();

  TestCompletionCallback response_callback;
  rv = handshake->ReadResponseHeaders(response_callback.callback());
  EXPECT_THAT(rv, IsError(ERR_QUIC_PROTOCOL_ERROR));
}

// Verify that when CreateWebSocketQuicStreamAdapter() completes asynchronously
// after MAX_STREAMS arrives, ReceiveAdapterAndStartRequest() invokes
// OnHeadersSent() to complete the pending SendRequest() call.
TEST_F(WebSocketHttp3HandshakeStreamTest, SendRequestAsyncAdapterCreation) {
  constexpr size_t kMaxOpenStreams = 50;
  setup_.SetUpExpectations(stream_request_);
  EXPECT_CALL(stream_request_, OnFailure(_, _, _)).Times(0);

  std::unique_ptr<WebSocketHandshakeStreamBase> handshake =
      setup_.CreateStreamWithExhaustedStreamLimit(create_helper_,
                                                  kMaxOpenStreams);
  RegisterAndInitializeStream(handshake.get());

  TestCompletionCallback request_callback;
  int rv = handshake->SendRequest(WebSocketCommonTestHeaders(), &response_,
                                  request_callback.callback());
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // Allow two extra streams because
  // QuicChromiumClientSession::OnCanCreateNewOutgoingStream() checks
  // CanOpenNextOutgoingBidirectionalStream() before !stream_requests_.empty();
  // + 1 would emit an extra STREAMS_BLOCKED frame after opening the stream.
  setup_.session()->OnMaxStreamsFrame(
      quic::QuicMaxStreamsFrame(1, kMaxOpenStreams + 2,
                                /*unidirectional=*/false));
  EXPECT_THAT(request_callback.WaitForResult(), IsOk());

  setup_.session()->StartReading();

  TestCompletionCallback response_callback;
  rv = handshake->ReadResponseHeaders(response_callback.callback());
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
  EXPECT_THAT(response_callback.WaitForResult(), IsOk());
  EXPECT_EQ(200, response_.headers->response_code());

  handshake.reset();
  // Silently close so teardown does not emit an unmocked CONNECTION_CLOSE for
  // the dummy streams opened to exhaust the stream limit.
  setup_.session()->connection()->CloseConnection(
      quic::QUIC_NO_ERROR, "test complete",
      quic::ConnectionCloseBehavior::SILENT_CLOSE);
}

TEST_F(WebSocketHttp3HandshakeStreamTest,
       InitializeAndSendAfterLocalGoingAway) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kRetryPreStreamRequestsOnSessionGoingAway);
  setup_.SetUpExpectations(stream_request_);
  EXPECT_CALL(stream_request_, OnFailure(_, _, _)).Times(0);

  std::unique_ptr<WebSocketHandshakeStreamBase> handshake =
      setup_.CreateIdleStreamForGoingAway(create_helper_);
  handshake->RegisterRequest(&request_info_);

  setup_.session()->MarkGoingAway();
  // Before the deferred idle close runs, `InitializeStream()` and
  // `SendRequest()` must return `ERR_SESSION_GOING_AWAY` without opening a
  // stream on the going-away session.
  for (bool can_send_early : {true, false}) {
    EXPECT_THAT(handshake->InitializeStream(can_send_early, DEFAULT_PRIORITY,
                                            NetLogWithSource(),
                                            CompletionOnceCallback()),
                IsError(ERR_SESSION_GOING_AWAY));
  }
  EXPECT_THAT(handshake->SendRequest(WebSocketCommonTestHeaders(), &response_,
                                     CompletionOnceCallback()),
              IsError(ERR_SESSION_GOING_AWAY));
  EXPECT_EQ(0u, setup_.session()->GetNumActiveStreams());

  // After the idle session closes and is destroyed, `GetRemoteEndpoint()`,
  // `InitializeStream()`, and `SendRequest()` still return
  // `ERR_SESSION_GOING_AWAY`.
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !setup_.session()->connection()->connected(); }));
  setup_.ResetSession();

  IPEndPoint endpoint;
  EXPECT_THAT(handshake->GetRemoteEndpoint(&endpoint),
              IsError(ERR_SESSION_GOING_AWAY));
  for (bool can_send_early : {true, false}) {
    EXPECT_THAT(handshake->InitializeStream(can_send_early, DEFAULT_PRIORITY,
                                            NetLogWithSource(),
                                            CompletionOnceCallback()),
                IsError(ERR_SESSION_GOING_AWAY));
  }
  EXPECT_THAT(handshake->SendRequest(WebSocketCommonTestHeaders(), &response_,
                                     CompletionOnceCallback()),
              IsError(ERR_SESSION_GOING_AWAY));
}

class WebSocketHttp2HandshakeStreamTest : public TestWithTaskEnvironment {
 protected:
  class RecordingConnectDelegate : public TestConnectDelegate {
   public:
    void OnStartOpeningHandshake(
        std::unique_ptr<WebSocketHandshakeRequestInfo> request) override {
      start_opening_handshake_called_ = true;
    }

    bool start_opening_handshake_called() const {
      return start_opening_handshake_called_;
    }

   private:
    bool start_opening_handshake_called_ = false;
  };

  RecordingConnectDelegate connect_delegate_;
  StrictMock<MockWebSocketStreamRequestAPI> stream_request_;
  WebSocketHandshakeStreamCreateHelper create_helper_{&connect_delegate_,
                                                      {},
                                                      &stream_request_};
  Http2HandshakeStreamTestSetup setup_;
  HttpRequestInfo request_info_ = CreateDefaultRequestInfo();
  HttpResponseInfo response_;
};

// When an idle HTTP/2 session receives a graceful `GOAWAY(NO_ERROR)` and
// destroys itself before `InitializeStream()`, both `can_send_early = true`
// (default WebSocket GET) and `can_send_early = false` surface
// `ERR_HTTP2_SERVER_REFUSED_STREAM` from `InitializeStream()` and
// `GetRemoteEndpoint()` without latching `OnFailure()`.
TEST_F(WebSocketHttp2HandshakeStreamTest,
       InitializeStreamAfterGracefulGoAwaySessionDestroyed) {
  setup_.SetUpExpectations(stream_request_);
  EXPECT_CALL(stream_request_, OnFailure(_, _, _)).Times(0);

  SpdyTestUtil spdy_util;
  spdy::SpdySerializedFrame goaway(
      spdy_util.ConstructSpdyGoAway(0, spdy::ERROR_CODE_NO_ERROR, "go away"));
  std::unique_ptr<WebSocketHandshakeStreamBase> handshake =
      setup_.CreateStreamForRawSocketData(
          create_helper_,
          {MockRead(ASYNC, ERR_IO_PENDING, 0), CreateMockRead(goaway, 1)}, {});
  handshake->RegisterRequest(&request_info_);

  setup_.data()->RunUntilPaused();
  setup_.data()->Resume();
  ASSERT_TRUE(base::test::RunUntil([&] { return !setup_.spdy_session(); }));

  IPEndPoint endpoint;
  EXPECT_THAT(handshake->GetRemoteEndpoint(&endpoint),
              IsError(ERR_HTTP2_SERVER_REFUSED_STREAM));
  EXPECT_THAT(
      handshake->InitializeStream(/*can_send_early=*/true, DEFAULT_PRIORITY,
                                  NetLogWithSource(), CompletionOnceCallback()),
      IsError(ERR_HTTP2_SERVER_REFUSED_STREAM));
  EXPECT_THAT(
      handshake->InitializeStream(/*can_send_early=*/false, DEFAULT_PRIORITY,
                                  NetLogWithSource(), CompletionOnceCallback()),
      IsError(ERR_HTTP2_SERVER_REFUSED_STREAM));
}

// When the HTTP/2 session is aborted and destroyed before `InitializeStream()`,
// both `can_send_early = true` and `can_send_early = false` fail with
// `ERR_CONNECTION_CLOSED` (and `GetRemoteEndpoint()` returns
// `ERR_SOCKET_NOT_CONNECTED`).
TEST_F(WebSocketHttp2HandshakeStreamTest,
       InitializeStreamAfterAbortedSessionDestroyed) {
  setup_.SetUpExpectations(stream_request_);
  EXPECT_CALL(stream_request_, OnFailure(_, _, _)).Times(0);

  std::unique_ptr<WebSocketHandshakeStreamBase> handshake =
      setup_.CreateStreamForRawSocketData(
          create_helper_,
          {MockRead(ASYNC, ERR_IO_PENDING, 0), MockRead(ASYNC, 0, 1)}, {});
  handshake->RegisterRequest(&request_info_);

  setup_.data()->RunUntilPaused();
  setup_.spdy_session()->CloseSessionOnError(ERR_ABORTED, "Aborting");
  ASSERT_TRUE(base::test::RunUntil([&] { return !setup_.spdy_session(); }));

  IPEndPoint endpoint;
  EXPECT_THAT(handshake->GetRemoteEndpoint(&endpoint),
              IsError(ERR_SOCKET_NOT_CONNECTED));
  EXPECT_THAT(
      handshake->InitializeStream(/*can_send_early=*/true, DEFAULT_PRIORITY,
                                  NetLogWithSource(), CompletionOnceCallback()),
      IsError(ERR_CONNECTION_CLOSED));
  EXPECT_THAT(
      handshake->InitializeStream(/*can_send_early=*/false, DEFAULT_PRIORITY,
                                  NetLogWithSource(), CompletionOnceCallback()),
      IsError(ERR_CONNECTION_CLOSED));
}

// When a live HTTP/2 session enters `STATE_DRAINING` on `GOAWAY(NO_ERROR)` +
// TCP EOF (with `GetPeerAddress()` returning `ERR_SOCKET_NOT_CONNECTED`), both
// `GetRemoteEndpoint()` and `SendRequest()` return
// `ERR_HTTP2_SERVER_REFUSED_STREAM` without latching `OnFailure()`.
TEST_F(WebSocketHttp2HandshakeStreamTest,
       SendRequestAfterGracefulGoAwayWithDisconnectedPeerAddress) {
  setup_.SetUpExpectations(stream_request_);
  EXPECT_CALL(stream_request_, OnFailure(_, _, _)).Times(0);

  SpdyTestUtil spdy_util;
  spdy::SpdySerializedFrame goaway(
      spdy_util.ConstructSpdyGoAway(0, spdy::ERROR_CODE_NO_ERROR, "go away"));
  std::unique_ptr<WebSocketHandshakeStreamBase> handshake =
      setup_.CreateStreamForRawSocketData(
          create_helper_,
          {MockRead(ASYNC, ERR_IO_PENDING, 0), CreateMockRead(goaway, 1)}, {});
  handshake->RegisterRequest(&request_info_);

  setup_.data()->RunUntilPaused();
  setup_.data()->set_force_get_peer_address_failure(true);
  // Synchronously deliver `GOAWAY(NO_ERROR)` so the idle session enters
  // `STATE_DRAINING` while `PumpWriteLoop()` is still queued.
  setup_.data()->Resume();
  ASSERT_TRUE(setup_.spdy_session());
  ASSERT_TRUE(setup_.spdy_session()->IsDraining());

  IPEndPoint endpoint;
  EXPECT_THAT(handshake->GetRemoteEndpoint(&endpoint),
              IsError(ERR_HTTP2_SERVER_REFUSED_STREAM));
  EXPECT_THAT(handshake->SendRequest(WebSocketCommonTestHeaders(), &response_,
                                     CompletionOnceCallback()),
              IsError(ERR_HTTP2_SERVER_REFUSED_STREAM));
  EXPECT_FALSE(connect_delegate_.start_opening_handshake_called());

  ASSERT_TRUE(base::test::RunUntil([&] { return !setup_.spdy_session(); }));
}

// When a live HTTP/2 session is in `STATE_GOING_AWAY` after `GOAWAY(NO_ERROR)`,
// `InitializeStream()` returns `ERR_HTTP2_SERVER_REFUSED_STREAM` immediately
// for both `can_send_early = true` (default WebSocket GET) and
// `can_send_early = false`.
TEST_F(WebSocketHttp2HandshakeStreamTest,
       InitializeStreamAfterGracefulGoAwayWhileGoingAway) {
  setup_.SetUpExpectations(stream_request_);
  EXPECT_CALL(stream_request_, OnFailure(_, _, _)).Times(0);

  SpdyTestUtil spdy_util;
  spdy::SpdySerializedFrame req1(
      spdy_util.ConstructSpdyGet("https://mail.example.org/", 1, MEDIUM));
  spdy::SpdySerializedFrame goaway(
      spdy_util.ConstructSpdyGoAway(1, spdy::ERROR_CODE_NO_ERROR, "go away"));
  std::unique_ptr<WebSocketHandshakeStreamBase> handshake =
      setup_.CreateStreamForRawSocketData(
          create_helper_,
          {MockRead(ASYNC, ERR_IO_PENDING, 1), CreateMockRead(goaway, 2),
           MockRead(ASYNC, ERR_IO_PENDING, 3), MockRead(ASYNC, 0, 4)},
          {CreateMockWrite(req1, 0)});
  handshake->RegisterRequest(&request_info_);

  // Open an active stream 1 so `spdy_session()` stays in `STATE_GOING_AWAY`.
  SpdyStreamRequest active_request;
  ASSERT_THAT(active_request.StartRequest(
                  SPDY_REQUEST_RESPONSE_STREAM, setup_.spdy_session(),
                  GURL("https://mail.example.org/"), /*can_send_early=*/true,
                  MEDIUM, SocketTag(), NetLogWithSource(),
                  CompletionOnceCallback(), TRAFFIC_ANNOTATION_FOR_TESTS),
              IsOk());
  base::WeakPtr<SpdyStream> active_stream = active_request.ReleaseStream();
  test::StreamDelegateDoNothing active_delegate(active_stream);
  active_stream->SetDelegate(&active_delegate);
  quiche::HttpHeaderBlock headers(
      spdy_util.ConstructGetHeaderBlock("https://mail.example.org/"));
  active_stream->SendRequestHeaders(std::move(headers), NO_MORE_DATA_TO_SEND);
  setup_.data()->RunUntilPaused();

  setup_.data()->Resume();
  setup_.data()->RunUntilPaused();
  ASSERT_TRUE(setup_.spdy_session());
  ASSERT_TRUE(setup_.spdy_session()->IsGoingAway());

  EXPECT_THAT(
      handshake->InitializeStream(/*can_send_early=*/true, DEFAULT_PRIORITY,
                                  NetLogWithSource(), CompletionOnceCallback()),
      IsError(ERR_HTTP2_SERVER_REFUSED_STREAM));
  EXPECT_THAT(
      handshake->InitializeStream(/*can_send_early=*/false, DEFAULT_PRIORITY,
                                  NetLogWithSource(), CompletionOnceCallback()),
      IsError(ERR_HTTP2_SERVER_REFUSED_STREAM));

  setup_.data()->Resume();
  ASSERT_TRUE(base::test::RunUntil([&] { return !setup_.spdy_session(); }));
}

TEST_F(WebSocketHttp2HandshakeStreamTest,
       InitializeAndSendAfterLocalGoingAwaySessionDestroyed) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kRetryPreStreamRequestsOnSessionGoingAway);
  setup_.SetUpExpectations(stream_request_);
  EXPECT_CALL(stream_request_, OnFailure(_, _, _)).Times(0);

  std::unique_ptr<WebSocketHandshakeStreamBase> handshake =
      setup_.CreateStreamForRawSocketData(
          create_helper_,
          {MockRead(ASYNC, ERR_IO_PENDING, 0), MockRead(ASYNC, 0, 1)}, {});
  handshake->RegisterRequest(&request_info_);

  setup_.data()->RunUntilPaused();
  setup_.spdy_session()->MarkGoingAwayLocally(ERR_NETWORK_CHANGED);
  setup_.spdy_session()->StartGoingAway(kLastStreamId, ERR_NETWORK_CHANGED);
  setup_.spdy_session()->MaybeFinishGoingAway();
  ASSERT_TRUE(base::test::RunUntil([&] { return !setup_.spdy_session(); }));

  IPEndPoint endpoint;
  EXPECT_THAT(handshake->GetRemoteEndpoint(&endpoint),
              IsError(ERR_SESSION_GOING_AWAY));
  for (bool can_send_early : {true, false}) {
    EXPECT_THAT(handshake->InitializeStream(can_send_early, DEFAULT_PRIORITY,
                                            NetLogWithSource(),
                                            CompletionOnceCallback()),
                IsError(ERR_SESSION_GOING_AWAY));
  }
  EXPECT_THAT(handshake->SendRequest(WebSocketCommonTestHeaders(), &response_,
                                     CompletionOnceCallback()),
              IsError(ERR_SESSION_GOING_AWAY));
  EXPECT_FALSE(connect_delegate_.start_opening_handshake_called());
}

}  // namespace

}  // namespace net
