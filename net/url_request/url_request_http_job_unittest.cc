// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/url_request/url_request_http_job.h"

#include <stdint.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <sstream>
#include <string_view>
#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/compiler_specific.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/memory/ref_counted.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "net/base/auth.h"
#include "net/base/features.h"
#include "net/base/isolation_info.h"
#include "net/base/load_flags.h"
#include "net/base/net_errors.h"
#include "net/base/proxy_chain.h"
#include "net/base/proxy_server.h"
#include "net/base/proxy_string_util.h"
#include "net/base/request_priority.h"
#include "net/base/test_proxy_delegate.h"
#include "net/cert/cert_status_flags.h"
#include "net/cert/ct_policy_status.h"
#include "net/cookies/canonical_cookie_test_helpers.h"
#include "net/cookies/cookie_monster.h"
#include "net/cookies/cookie_store_test_callbacks.h"
#include "net/cookies/cookie_store_test_helpers.h"
#include "net/cookies/test_cookie_access_delegate.h"
#include "net/filter/source_stream.h"
#include "net/filter/source_stream_type.h"
#include "net/http/http_transaction_factory.h"
#include "net/http/http_transaction_test_util.h"
#include "net/http/transport_security_state.h"
#include "net/log/net_log_event_type.h"
#include "net/log/test_net_log.h"
#include "net/log/test_net_log_util.h"
#include "net/net_buildflags.h"
#include "net/proxy_resolution/configured_proxy_resolution_service.h"
#include "net/socket/next_proto.h"
#include "net/socket/socket_test_util.h"
#include "net/test/cert_test_util.h"
#include "net/test/embedded_test_server/default_handlers.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "net/test/gtest_util.h"
#include "net/test/test_data_directory.h"
#include "net/test/test_with_task_environment.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "net/url_request/device_bound_session_mode.h"
#include "net/url_request/url_request.h"
#include "net/url_request/url_request_context.h"
#include "net/url_request/url_request_context_builder.h"
#include "net/url_request/url_request_test_util.h"
#include "net/url_request/websocket_handshake_userdata_key.h"
#include "net/websockets/websocket_test_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/jni_android.h"
#include "net/android/net_test_support_jni/AndroidNetworkLibraryTestUtil_jni.h"
#endif

#if BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)
#include "base/containers/map_util.h"
#include "base/containers/span.h"
#include "base/location.h"
#include "base/synchronization/lock.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/test_future.h"
#include "base/thread_annotations.h"
#include "base/types/expected.h"
#include "net/base/chunked_upload_data_stream.h"
#include "net/base/elements_upload_data_stream.h"
#include "net/base/schemeful_site.h"
#include "net/base/upload_bytes_element_reader.h"
#include "net/device_bound_sessions/mock_session_service.h"
#include "net/device_bound_sessions/refresh_result.h"
#include "net/device_bound_sessions/session_error.h"
#include "net/device_bound_sessions/session_key.h"
#include "net/device_bound_sessions/session_service.h"
#include "net/device_bound_sessions/session_usage.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#endif

using net::test::IsError;
using net::test::IsOk;

namespace net {

namespace {

using ::testing::_;
using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::InSequence;
using ::testing::IsEmpty;
using ::testing::NiceMock;
using ::testing::Pair;
using ::testing::Return;
using ::testing::SizeIs;
using ::testing::UnorderedElementsAre;
using ::testing::Unused;

const std::string_view kSimpleGetMockWrite =
    "GET / HTTP/1.1\r\n"
    "Host: www.example.com\r\n"
    "Connection: keep-alive\r\n"
    "User-Agent: \r\n"
    "Accept-Encoding: gzip, deflate\r\n"
    "Accept-Language: en-us,fr\r\n\r\n";

const std::string_view kSimpleHeadMockWrite =
    "HEAD / HTTP/1.1\r\n"
    "Host: www.example.com\r\n"
    "Connection: keep-alive\r\n"
    "User-Agent: \r\n"
    "Accept-Encoding: gzip, deflate\r\n"
    "Accept-Language: en-us,fr\r\n\r\n";

const char kTrustAnchorRequestHistogram[] =
    "Net.Certificate.TrustAnchor.Request";
#if BUILDFLAG(CHROME_ROOT_STORE_SUPPORTED)
const char kTrustAnchorRequestHistogram2[] =
    "Net.Certificate.TrustAnchor2.Request";
#endif

// Inherit from URLRequestHttpJob to expose the priority and some
// other hidden functions.
class TestURLRequestHttpJob : public URLRequestHttpJob {
 public:
  explicit TestURLRequestHttpJob(URLRequest* request)
      : URLRequestHttpJob(request,
                          request->context()->http_user_agent_settings()) {}

  TestURLRequestHttpJob(const TestURLRequestHttpJob&) = delete;
  TestURLRequestHttpJob& operator=(const TestURLRequestHttpJob&) = delete;

  ~TestURLRequestHttpJob() override = default;

  // URLRequestJob implementation:
  std::unique_ptr<SourceStream> SetUpSourceStream() override {
    if (use_null_source_stream_) {
      return nullptr;
    }
    return URLRequestHttpJob::SetUpSourceStream();
  }

  void set_use_null_source_stream(bool use_null_source_stream) {
    use_null_source_stream_ = use_null_source_stream;
  }

  using URLRequestHttpJob::Kill;
  using URLRequestHttpJob::priority;
  using URLRequestHttpJob::SetPriority;
  using URLRequestHttpJob::Start;

 private:
  bool use_null_source_stream_ = false;
};

class URLRequestHttpJobSetUpSourceTest : public TestWithTaskEnvironment {
 public:
  URLRequestHttpJobSetUpSourceTest() {
    auto context_builder = CreateTestURLRequestContextBuilder();
    context_builder->set_client_socket_factory_for_testing(&socket_factory_);
    context_ = context_builder->Build();
  }

 protected:
  MockClientSocketFactory socket_factory_;

  std::unique_ptr<URLRequestContext> context_;
  TestDelegate delegate_;
};

// Tests that if SetUpSourceStream() returns nullptr, the request fails.
TEST_F(URLRequestHttpJobSetUpSourceTest, SetUpSourceFails) {
  MockWrite writes[] = {MockWrite(kSimpleGetMockWrite)};
  MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                               "Content-Length: 12\r\n\r\n"),
                      MockRead("Test Content")};

  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate_,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
  auto job = std::make_unique<TestURLRequestHttpJob>(request.get());
  job->set_use_null_source_stream(true);
  TestScopedURLInterceptor interceptor(request->url(), std::move(job));
  request->Start();

  delegate_.RunUntilComplete();
  EXPECT_EQ(ERR_CONTENT_DECODING_INIT_FAILED, delegate_.request_status());
  // The error should be reported through OnResponseStarted(), not through
  // OnReadCompleted().
  EXPECT_EQ(1, delegate_.response_started_count());
  EXPECT_FALSE(delegate_.received_data_before_response());
}

// Tests that if there is an unknown content-encoding type, the raw response
// body is passed through.
TEST_F(URLRequestHttpJobSetUpSourceTest, UnknownEncoding) {
  MockWrite writes[] = {MockWrite(kSimpleGetMockWrite)};
  MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                               "Content-Encoding: foo, gzip\r\n"
                               "Content-Length: 12\r\n\r\n"),
                      MockRead("Test Content")};

  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate_,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
  auto job = std::make_unique<TestURLRequestHttpJob>(request.get());
  TestScopedURLInterceptor interceptor(request->url(), std::move(job));
  request->Start();

  delegate_.RunUntilComplete();
  EXPECT_EQ(OK, delegate_.request_status());
  EXPECT_EQ("Test Content", delegate_.data_received());
}

// Tests that nested source streams of 10 layers shall be handled
TEST_F(URLRequestHttpJobSetUpSourceTest, NestedStreamsDepth10) {
  const unsigned char payload[] = {
      0x1f, 0x8b, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x93, 0xef,
      0xe6, 0x60, 0x00, 0x03, 0x66, 0xc6, 0xd9, 0x0c, 0x29, 0xff, 0xe5, 0xe1,
      0xdc, 0xc9, 0xef, 0x9f, 0x25, 0x30, 0x30, 0xa7, 0x1d, 0x0b, 0x6a, 0x5b,
      0xf7, 0xff, 0x53, 0xc1, 0xbb, 0x27, 0xdf, 0xcf, 0x0b, 0x49, 0xcc, 0x98,
      0x3f, 0xb7, 0xc6, 0x3e, 0xfe, 0xea, 0x81, 0x03, 0xf7, 0x7e, 0xa5, 0xdf,
      0xdd, 0x17, 0xda, 0xdb, 0x5b, 0xbd, 0x7f, 0xde, 0xfd, 0xd0, 0xdd, 0x51,
      0x5e, 0xbf, 0xaa, 0xe7, 0xbe, 0xfd, 0x77, 0x35, 0x35, 0xda, 0xf5, 0xd5,
      0xfb, 0x75, 0x7b, 0xf7, 0xff, 0xff, 0x5f, 0xf9, 0x7b, 0xfd, 0xfa, 0xdf,
      0xd3, 0xf3, 0xfb, 0xad, 0xb7, 0xfe, 0x3e, 0xfe, 0xef, 0x57, 0xf5, 0xfb,
      0x67, 0x6f, 0x2e, 0xc5, 0x14, 0xff, 0xee, 0x7f, 0xdf, 0xf4, 0xb8, 0xfe,
      0xe8, 0xcd, 0xa3, 0xef, 0xd7, 0x6c, 0xbf, 0x53, 0x1f, 0x9d, 0x7a, 0x71,
      0xde, 0x81, 0xe0, 0x69, 0xfe, 0x71, 0x6f, 0xf7, 0x4f, 0x3f, 0x5b, 0x3e,
      0xe9, 0xf9, 0x8b, 0xbb, 0x7b, 0xfe, 0x9b, 0xf6, 0x66, 0x9d, 0xe1, 0xd9,
      0x6d, 0xfe, 0xfa, 0x8d, 0x0f, 0xc3, 0xad, 0xa9, 0x1b, 0x3e, 0xf4, 0xd6,
      0x6b, 0x5e, 0x88, 0x62, 0xe0, 0x60, 0x78, 0xf3, 0xbf, 0x07, 0xe8, 0xa2,
      0xad, 0x1c, 0x92, 0xbf, 0x66, 0x03, 0x1d, 0x07, 0x00, 0x74, 0xd5, 0x75,
      0x8b, 0xb2, 0x00, 0x00, 0x00,
  };
  MockWrite writes[] = {MockWrite(kSimpleGetMockWrite)};
  MockRead reads[] = {
      MockRead(
          "HTTP/1.1 200 OK\r\n"
          "Content-Encoding: gzip, gzip, gzip, gzip, gzip, gzip, gzip, gzip, "
          "gzip, gzip\r\n"
          "Content-Length: 197\r\n\r\n"),
      MockRead(base::as_string_view(payload))};

  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate_,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
  auto job = std::make_unique<TestURLRequestHttpJob>(request.get());
  TestScopedURLInterceptor interceptor(request->url(), std::move(job));
  request->Start();

  delegate_.RunUntilComplete();
  EXPECT_EQ(OK, delegate_.request_status());
  EXPECT_EQ("foobar", delegate_.data_received());
}

// Tests that nested source streams of 11 layers shall fail to initialize
TEST_F(URLRequestHttpJobSetUpSourceTest, NestedStreamsDepth11) {
  MockWrite writes[] = {MockWrite(kSimpleGetMockWrite)};
  MockRead reads[] = {
      MockRead(
          "HTTP/1.1 200 OK\r\n"
          "Content-Encoding: gzip, gzip, gzip, gzip, gzip, gzip, gzip, gzip, "
          "gzip, gzip, gzip\r\n\r\n"),
      MockRead("")};

  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate_,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
  auto job = std::make_unique<TestURLRequestHttpJob>(request.get());
  TestScopedURLInterceptor interceptor(request->url(), std::move(job));
  request->Start();

  delegate_.RunUntilComplete();
  EXPECT_EQ(ERR_CONTENT_DECODING_INIT_FAILED, delegate_.request_status());
  // The error should be reported through OnResponseStarted(), not through
  // OnReadCompleted().
  EXPECT_EQ(1, delegate_.response_started_count());
  EXPECT_FALSE(delegate_.received_data_before_response());
}

// TaskEnvironment is required to instantiate a
// net::ConfiguredProxyResolutionService, which registers itself as an IP
// Address Observer with the NetworkChangeNotifier.
using URLRequestHttpJobWithProxyTest = TestWithTaskEnvironment;

class URLRequestHttpJobWithProxy {
 public:
  explicit URLRequestHttpJobWithProxy(
      std::unique_ptr<ProxyResolutionService> proxy_resolution_service) {
    auto context_builder = CreateTestURLRequestContextBuilder();
    context_builder->set_client_socket_factory_for_testing(&socket_factory_);
    if (proxy_resolution_service) {
      context_builder->set_proxy_resolution_service(
          std::move(proxy_resolution_service));
    }
    context_ = context_builder->Build();
  }

  URLRequestHttpJobWithProxy(const URLRequestHttpJobWithProxy&) = delete;
  URLRequestHttpJobWithProxy& operator=(const URLRequestHttpJobWithProxy&) =
      delete;

  MockClientSocketFactory socket_factory_;
  std::unique_ptr<URLRequestContext> context_;
};

// Tests that when a proxy is not used, the proxy chain is set correctly on the
// URLRequest.
TEST_F(URLRequestHttpJobWithProxyTest, TestFailureWithoutProxy) {
  URLRequestHttpJobWithProxy http_job_with_proxy(nullptr);

  MockWrite writes[] = {MockWrite(kSimpleGetMockWrite)};
  MockRead reads[] = {MockRead(SYNCHRONOUS, ERR_CONNECTION_RESET)};

  StaticSocketDataProvider socket_data(reads, writes);
  http_job_with_proxy.socket_factory_.AddSocketDataProvider(&socket_data);

  TestDelegate delegate;
  std::unique_ptr<URLRequest> request =
      http_job_with_proxy.context_->CreateRequest(
          GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate,
          TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);

  request->Start();
  ASSERT_TRUE(request->is_pending());
  delegate.RunUntilComplete();

  EXPECT_THAT(delegate.request_status(), IsError(ERR_CONNECTION_RESET));
  EXPECT_EQ(ProxyChain::Direct(), request->proxy_chain());
  EXPECT_EQ(0, request->received_response_content_length());
  EXPECT_EQ(CountWriteByteSize(writes), request->GetTotalSentBytes());
  EXPECT_EQ(CountReadByteSize(reads), request->GetTotalReceivedBytes());
}

// Tests that when one proxy chain is in use and the connection to a proxy
// server in the proxy chain fails, the proxy chain is still set correctly on
// the URLRequest.
TEST_F(URLRequestHttpJobWithProxyTest, TestSuccessfulWithOneProxy) {
  const std::string_view kSimpleProxyGetMockWrite =
      "GET http://www.example.com/ HTTP/1.1\r\n"
      "Host: www.example.com\r\n"
      "Proxy-Connection: keep-alive\r\n"
      "User-Agent: \r\n"
      "Accept-Encoding: gzip, deflate\r\n"
      "Accept-Language: en-us,fr\r\n\r\n";

  const ProxyChain proxy_chain =
      ProxyUriToProxyChain("http://origin.net:80", ProxyServer::SCHEME_HTTP);

  std::unique_ptr<ProxyResolutionService> proxy_resolution_service =
      ConfiguredProxyResolutionService::CreateFixedFromPacResultForTest(
          ProxyServerToPacResultElement(proxy_chain.First()),
          TRAFFIC_ANNOTATION_FOR_TESTS);

  MockWrite writes[] = {MockWrite(kSimpleProxyGetMockWrite)};
  MockRead reads[] = {MockRead(SYNCHRONOUS, ERR_CONNECTION_RESET)};

  StaticSocketDataProvider socket_data(reads, writes);

  URLRequestHttpJobWithProxy http_job_with_proxy(
      std::move(proxy_resolution_service));
  http_job_with_proxy.socket_factory_.AddSocketDataProvider(&socket_data);

  TestDelegate delegate;
  std::unique_ptr<URLRequest> request =
      http_job_with_proxy.context_->CreateRequest(
          GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate,
          TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);

  request->Start();
  ASSERT_TRUE(request->is_pending());
  delegate.RunUntilComplete();

  EXPECT_THAT(delegate.request_status(), IsError(ERR_CONNECTION_RESET));
  // When request fails due to proxy connection errors, the proxy chain should
  // still be set on the `request`.
  EXPECT_EQ(proxy_chain, request->proxy_chain());
  EXPECT_EQ(0, request->received_response_content_length());
  EXPECT_EQ(CountWriteByteSize(writes), request->GetTotalSentBytes());
  EXPECT_EQ(base::ByteSize(0), request->GetTotalReceivedBytes());
}

// Tests that requests to hostnames that are not valid DNS names are rejected
// before being sent to an HTTP proxy. Such requests would fail at the DNS layer
// without a proxy, but a proxy could otherwise be sent them in cleartext,
// bypassing HSTS.
TEST_F(URLRequestHttpJobWithProxyTest, NonCompliantHostNotSentToProxy) {
  const ProxyChain proxy_chain =
      ProxyUriToProxyChain("http://origin.net:80", ProxyServer::SCHEME_HTTP);
  URLRequestHttpJobWithProxy http_job_with_proxy(
      ConfiguredProxyResolutionService::CreateFixedFromPacResultForTest(
          ProxyServerToPacResultElement(proxy_chain.First()),
          TRAFFIC_ANNOTATION_FOR_TESTS));

  // No socket data is added, so the test would crash if a connection to the
  // proxy were attempted.
  for (const char* url : {"http://a!b.test/", "https://a!b.test/"}) {
    SCOPED_TRACE(url);
    TestDelegate delegate;
    std::unique_ptr<URLRequest> request =
        http_job_with_proxy.context_->CreateRequest(
            GURL(url), DEFAULT_PRIORITY, &delegate,
            TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);

    request->Start();
    delegate.RunUntilComplete();

    EXPECT_THAT(delegate.request_status(), IsError(ERR_INVALID_URL));
    EXPECT_EQ(base::ByteSize(0), request->GetTotalSentBytes());
  }
}

// Same as above, but with kRejectNonCompliantHttpHosts disabled, in which case
// the request is sent to the proxy.
TEST_F(URLRequestHttpJobWithProxyTest,
       NonCompliantHostSentToProxyWithFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kRejectNonCompliantHttpHosts);

  const std::string_view kProxyGetMockWrite =
      "GET http://a!b.test/ HTTP/1.1\r\n"
      "Host: a!b.test\r\n"
      "Proxy-Connection: keep-alive\r\n"
      "User-Agent: \r\n"
      "Accept-Encoding: gzip, deflate\r\n"
      "Accept-Language: en-us,fr\r\n\r\n";

  const ProxyChain proxy_chain =
      ProxyUriToProxyChain("http://origin.net:80", ProxyServer::SCHEME_HTTP);

  MockWrite writes[] = {MockWrite(kProxyGetMockWrite)};
  MockRead reads[] = {MockRead(SYNCHRONOUS, ERR_CONNECTION_RESET)};
  StaticSocketDataProvider socket_data(reads, writes);

  URLRequestHttpJobWithProxy http_job_with_proxy(
      ConfiguredProxyResolutionService::CreateFixedFromPacResultForTest(
          ProxyServerToPacResultElement(proxy_chain.First()),
          TRAFFIC_ANNOTATION_FOR_TESTS));
  http_job_with_proxy.socket_factory_.AddSocketDataProvider(&socket_data);

  TestDelegate delegate;
  std::unique_ptr<URLRequest> request =
      http_job_with_proxy.context_->CreateRequest(
          GURL("http://a!b.test/"), DEFAULT_PRIORITY, &delegate,
          TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);

  request->Start();
  delegate.RunUntilComplete();

  EXPECT_THAT(delegate.request_status(), IsError(ERR_CONNECTION_RESET));
  EXPECT_EQ(proxy_chain, request->proxy_chain());
  EXPECT_EQ(CountWriteByteSize(writes), request->GetTotalSentBytes());
}

// Tests that when two proxy chains are in use and the connection to a proxy
// server in the first proxy chain fails, the proxy chain is set correctly on
// the URLRequest.
TEST_F(URLRequestHttpJobWithProxyTest,
       TestContentLengthSuccessfulRequestWithTwoProxies) {
  const ProxyChain proxy_chain =
      ProxyUriToProxyChain("http://origin.net:80", ProxyServer::SCHEME_HTTP);

  // Connection to `proxy_chain` would fail. Request should be fetched over
  // DIRECT.
  std::unique_ptr<ProxyResolutionService> proxy_resolution_service =
      ConfiguredProxyResolutionService::CreateFixedFromPacResultForTest(
          ProxyServerToPacResultElement(proxy_chain.First()) + "; DIRECT",
          TRAFFIC_ANNOTATION_FOR_TESTS);

  MockWrite writes[] = {MockWrite(kSimpleGetMockWrite)};
  MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                               "Content-Length: 12\r\n\r\n"),
                      MockRead("Test Content"), MockRead(ASYNC, OK)};

  MockConnect mock_connect_1(SYNCHRONOUS, ERR_CONNECTION_RESET);
  StaticSocketDataProvider connect_data_1;
  connect_data_1.set_connect_data(mock_connect_1);

  StaticSocketDataProvider socket_data(reads, writes);

  URLRequestHttpJobWithProxy http_job_with_proxy(
      std::move(proxy_resolution_service));
  http_job_with_proxy.socket_factory_.AddSocketDataProvider(&connect_data_1);
  http_job_with_proxy.socket_factory_.AddSocketDataProvider(&socket_data);

  TestDelegate delegate;
  std::unique_ptr<URLRequest> request =
      http_job_with_proxy.context_->CreateRequest(
          GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate,
          TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);

  request->Start();
  ASSERT_TRUE(request->is_pending());
  delegate.RunUntilComplete();

  EXPECT_THAT(delegate.request_status(), IsOk());
  EXPECT_EQ(ProxyChain::Direct(), request->proxy_chain());
  EXPECT_EQ(12, request->received_response_content_length());
  EXPECT_EQ(CountWriteByteSize(writes), request->GetTotalSentBytes());
  EXPECT_EQ(CountReadByteSize(reads), request->GetTotalReceivedBytes());
}

class URLRequestHttpJobTest : public TestWithTaskEnvironment {
 protected:
  URLRequestHttpJobTest() {
    auto context_builder = CreateTestURLRequestContextBuilder();
    context_builder->SetHttpTransactionFactoryForTesting(
        std::make_unique<MockNetworkLayer>());
    context_builder->DisableHttpCache();
    context_builder->set_net_log(NetLog::Get());
    context_ = context_builder->Build();

    req_ = context_->CreateRequest(
        GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate_,
        TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
  }

  MockNetworkLayer& network_layer() {
    // This cast is safe because we set a MockNetworkLayer in the constructor.
    return *static_cast<MockNetworkLayer*>(
        context_->http_transaction_factory());
  }

  std::unique_ptr<URLRequest> CreateFirstPartyRequest(
      const URLRequestContext& context,
      const GURL& url,
      URLRequest::Delegate* delegate) {
    auto req = context.CreateRequest(url, DEFAULT_PRIORITY, delegate,
                                     TRAFFIC_ANNOTATION_FOR_TESTS,
                                     net::handles::kInvalidNetworkHandle);
    req->set_initiator(url::Origin::Create(url));
    req->set_site_for_cookies(SiteForCookies::FromUrl(url));
    return req;
  }

  std::unique_ptr<URLRequestContext> context_;
  TestDelegate delegate_;
  RecordingNetLogObserver net_log_observer_;
  std::unique_ptr<URLRequest> req_;
};

class URLRequestHttpJobWithMockSocketsTest : public TestWithTaskEnvironment {
 protected:
  URLRequestHttpJobWithMockSocketsTest() {
    auto context_builder = CreateTestURLRequestContextBuilder();
    context_builder->set_client_socket_factory_for_testing(&socket_factory_);
    context_ = context_builder->Build();
  }

  MockClientSocketFactory socket_factory_;
  std::unique_ptr<URLRequestContext> context_;
};

TEST_F(URLRequestHttpJobWithMockSocketsTest,
       TestContentLengthSuccessfulRequest) {
  MockWrite writes[] = {MockWrite(kSimpleGetMockWrite)};
  MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                               "Content-Length: 12\r\n\r\n"),
                      MockRead("Test Content")};

  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  TestDelegate delegate;
  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);

  request->Start();
  ASSERT_TRUE(request->is_pending());
  delegate.RunUntilComplete();

  EXPECT_THAT(delegate.request_status(), IsOk());
  EXPECT_EQ(12, request->received_response_content_length());
  EXPECT_EQ(CountWriteByteSize(writes), request->GetTotalSentBytes());
  EXPECT_EQ(CountReadByteSize(reads), request->GetTotalReceivedBytes());
}

// Tests a successful HEAD request.
TEST_F(URLRequestHttpJobWithMockSocketsTest, TestSuccessfulHead) {
  MockWrite writes[] = {MockWrite(kSimpleHeadMockWrite)};
  MockRead reads[] = {
      MockRead("HTTP/1.1 200 OK\r\n"
               "Content-Length: 0\r\n\r\n")};

  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  TestDelegate delegate;
  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);

  request->set_method("HEAD");
  request->Start();
  ASSERT_TRUE(request->is_pending());
  delegate.RunUntilComplete();

  EXPECT_THAT(delegate.request_status(), IsOk());
  EXPECT_EQ(0, request->received_response_content_length());
  EXPECT_EQ(CountWriteByteSize(writes), request->GetTotalSentBytes());
  EXPECT_EQ(CountReadByteSize(reads), request->GetTotalReceivedBytes());
}

// Similar to above test but tests that even if response body is there in the
// HEAD response stream, it should not be read due to HttpStreamParser's logic.
TEST_F(URLRequestHttpJobWithMockSocketsTest, TestSuccessfulHeadWithContent) {
  MockWrite writes[] = {MockWrite(kSimpleHeadMockWrite)};
  MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                               "Content-Length: 12\r\n\r\n"),
                      MockRead("Test Content")};

  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  TestDelegate delegate;
  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);

  request->set_method("HEAD");
  request->Start();
  ASSERT_TRUE(request->is_pending());
  delegate.RunUntilComplete();

  EXPECT_THAT(delegate.request_status(), IsOk());
  EXPECT_EQ(0, request->received_response_content_length());
  EXPECT_EQ(CountWriteByteSize(writes), request->GetTotalSentBytes());
  EXPECT_EQ(CountReadByteSize(reads) - base::ByteSize(12),
            request->GetTotalReceivedBytes());
}

TEST_F(URLRequestHttpJobWithMockSocketsTest, TestSuccessfulCachedHeadRequest) {
  const url::Origin kOrigin1 =
      url::Origin::Create(GURL("http://www.example.com"));
  const IsolationInfo kTestIsolationInfo =
      IsolationInfo::CreateForInternalRequest(kOrigin1);

  // Cache the response.
  {
    MockWrite writes[] = {MockWrite(kSimpleGetMockWrite)};
    MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                                 "Content-Length: 12\r\n\r\n"),
                        MockRead("Test Content")};

    StaticSocketDataProvider socket_data(reads, writes);
    socket_factory_.AddSocketDataProvider(&socket_data);

    TestDelegate delegate;
    std::unique_ptr<URLRequest> request = context_->CreateRequest(
        GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate,
        TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);

    request->set_isolation_info(kTestIsolationInfo);
    request->Start();
    ASSERT_TRUE(request->is_pending());
    delegate.RunUntilComplete();

    EXPECT_THAT(delegate.request_status(), IsOk());
    EXPECT_EQ(12, request->received_response_content_length());
    EXPECT_EQ(CountWriteByteSize(writes), request->GetTotalSentBytes());
    EXPECT_EQ(CountReadByteSize(reads), request->GetTotalReceivedBytes());
  }

  // Send a HEAD request for the cached response.
  {
    MockWrite writes[] = {MockWrite(kSimpleHeadMockWrite)};
    MockRead reads[] = {
        MockRead("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 0\r\n\r\n")};

    StaticSocketDataProvider socket_data(reads, writes);
    socket_factory_.AddSocketDataProvider(&socket_data);

    TestDelegate delegate;
    std::unique_ptr<URLRequest> request = context_->CreateRequest(
        GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate,
        TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);

    // Use the cached version.
    request->SetLoadFlags(LOAD_SKIP_CACHE_VALIDATION);
    request->set_method("HEAD");
    request->set_isolation_info(kTestIsolationInfo);
    request->Start();
    ASSERT_TRUE(request->is_pending());
    delegate.RunUntilComplete();

    EXPECT_THAT(delegate.request_status(), IsOk());
    EXPECT_EQ(0, request->received_response_content_length());
    EXPECT_EQ(base::ByteSize(0), request->GetTotalSentBytes());
    EXPECT_EQ(base::ByteSize(0), request->GetTotalReceivedBytes());
  }
}

TEST_F(URLRequestHttpJobWithMockSocketsTest,
       TestContentLengthSuccessfulHttp09Request) {
  MockWrite writes[] = {MockWrite(kSimpleGetMockWrite)};
  MockRead reads[] = {MockRead("Test Content"),
                      MockRead(net::SYNCHRONOUS, net::OK)};

  StaticSocketDataProvider socket_data(reads, base::span<MockWrite>());
  socket_factory_.AddSocketDataProvider(&socket_data);

  TestDelegate delegate;
  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);

  request->Start();
  ASSERT_TRUE(request->is_pending());
  delegate.RunUntilComplete();

  EXPECT_THAT(delegate.request_status(), IsOk());
  EXPECT_EQ(12, request->received_response_content_length());
  EXPECT_EQ(CountWriteByteSize(writes), request->GetTotalSentBytes());
  EXPECT_EQ(CountReadByteSize(reads), request->GetTotalReceivedBytes());
}

TEST_F(URLRequestHttpJobWithMockSocketsTest, TestContentLengthFailedRequest) {
  MockWrite writes[] = {MockWrite(kSimpleGetMockWrite)};
  MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                               "Content-Length: 20\r\n\r\n"),
                      MockRead("Test Content"),
                      MockRead(net::SYNCHRONOUS, net::ERR_FAILED)};

  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  TestDelegate delegate;
  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);

  request->Start();
  ASSERT_TRUE(request->is_pending());
  delegate.RunUntilComplete();

  EXPECT_THAT(delegate.request_status(), IsError(ERR_FAILED));
  EXPECT_EQ(12, request->received_response_content_length());
  EXPECT_EQ(CountWriteByteSize(writes), request->GetTotalSentBytes());
  EXPECT_EQ(CountReadByteSize(reads), request->GetTotalReceivedBytes());
}

TEST_F(URLRequestHttpJobWithMockSocketsTest,
       TestContentLengthCancelledRequest) {
  MockWrite writes[] = {MockWrite(kSimpleGetMockWrite)};
  MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                               "Content-Length: 20\r\n\r\n"),
                      MockRead("Test Content"),
                      MockRead(net::SYNCHRONOUS, net::ERR_IO_PENDING)};

  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  TestDelegate delegate;
  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);

  delegate.set_cancel_in_received_data(true);
  request->Start();
  delegate.RunUntilComplete();

  EXPECT_THAT(delegate.request_status(), IsError(ERR_ABORTED));
  EXPECT_EQ(12, request->received_response_content_length());
  EXPECT_EQ(CountWriteByteSize(writes), request->GetTotalSentBytes());
  EXPECT_EQ(CountReadByteSize(reads), request->GetTotalReceivedBytes());
}

TEST_F(URLRequestHttpJobWithMockSocketsTest,
       TestNetworkBytesRedirectedRequest) {
  MockWrite redirect_writes[] = {
      MockWrite("GET / HTTP/1.1\r\n"
                "Host: www.redirect.com\r\n"
                "Connection: keep-alive\r\n"
                "User-Agent: \r\n"
                "Accept-Encoding: gzip, deflate\r\n"
                "Accept-Language: en-us,fr\r\n\r\n")};

  MockRead redirect_reads[] = {
      MockRead("HTTP/1.1 302 Found\r\n"
               "Location: http://www.example.com\r\n\r\n"),
  };
  StaticSocketDataProvider redirect_socket_data(redirect_reads,
                                                redirect_writes);
  socket_factory_.AddSocketDataProvider(&redirect_socket_data);

  MockWrite final_writes[] = {MockWrite(kSimpleGetMockWrite)};
  MockRead final_reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                                     "Content-Length: 12\r\n\r\n"),
                            MockRead("Test Content")};
  StaticSocketDataProvider final_socket_data(final_reads, final_writes);
  socket_factory_.AddSocketDataProvider(&final_socket_data);

  TestDelegate delegate;
  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("http://www.redirect.com"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);

  request->Start();
  ASSERT_TRUE(request->is_pending());
  delegate.RunUntilComplete();

  EXPECT_THAT(delegate.request_status(), IsOk());
  EXPECT_EQ(12, request->received_response_content_length());
  // Should not include the redirect.
  EXPECT_EQ(CountWriteByteSize(final_writes), request->GetTotalSentBytes());
  EXPECT_EQ(CountReadByteSize(final_reads), request->GetTotalReceivedBytes());
}

// Tests that redirects to invalid hostnames fail with ERR_INVALID_URL.
TEST_F(URLRequestHttpJobWithMockSocketsTest, RedirectToNonCompliantHost) {
  MockWrite redirect_writes[] = {
      MockWrite("GET / HTTP/1.1\r\n"
                "Host: www.redirect.com\r\n"
                "Connection: keep-alive\r\n"
                "User-Agent: \r\n"
                "Accept-Encoding: gzip, deflate\r\n"
                "Accept-Language: en-us,fr\r\n\r\n")};

  MockRead redirect_reads[] = {
      MockRead("HTTP/1.1 302 Found\r\n"
               "Location: http://a!b.test/\r\n\r\n"),
  };
  StaticSocketDataProvider redirect_socket_data(redirect_reads,
                                                redirect_writes);
  socket_factory_.AddSocketDataProvider(&redirect_socket_data);
  // No more socket data is added, so the test would crash if another
  // connection were attempted.

  TestDelegate delegate;
  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("http://www.redirect.com"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);

  request->Start();
  delegate.RunUntilComplete();

  EXPECT_EQ(1, delegate.received_redirect_count());
  EXPECT_EQ(GURL("http://a!b.test/"), request->url());
  EXPECT_THAT(delegate.request_status(), IsError(ERR_INVALID_URL));
}

TEST_F(URLRequestHttpJobWithMockSocketsTest,
       TestNetworkBytesCancelledAfterHeaders) {
  MockWrite writes[] = {MockWrite(kSimpleGetMockWrite)};
  MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n\r\n")};
  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  TestDelegate delegate;
  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);

  delegate.set_cancel_in_response_started(true);
  request->Start();
  delegate.RunUntilComplete();

  EXPECT_THAT(delegate.request_status(), IsError(ERR_ABORTED));
  EXPECT_EQ(0, request->received_response_content_length());
  EXPECT_EQ(CountWriteByteSize(writes), request->GetTotalSentBytes());
  EXPECT_EQ(CountReadByteSize(reads), request->GetTotalReceivedBytes());
}

TEST_F(URLRequestHttpJobWithMockSocketsTest,
       TestNetworkBytesCancelledImmediately) {
  StaticSocketDataProvider socket_data;
  socket_factory_.AddSocketDataProvider(&socket_data);

  TestDelegate delegate;
  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);

  request->Start();
  request->Cancel();
  delegate.RunUntilComplete();

  EXPECT_THAT(delegate.request_status(), IsError(ERR_ABORTED));
  EXPECT_EQ(0, request->received_response_content_length());
  EXPECT_EQ(base::ByteSize(0), request->GetTotalSentBytes());
  EXPECT_EQ(base::ByteSize(0), request->GetTotalReceivedBytes());
}

TEST_F(URLRequestHttpJobWithMockSocketsTest, TestHttpTimeToFirstByte) {
  base::HistogramTester histograms;
  MockWrite writes[] = {MockWrite(kSimpleGetMockWrite)};
  MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                               "Content-Length: 12\r\n\r\n"),
                      MockRead("Test Content")};

  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  TestDelegate delegate;
  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
  histograms.ExpectTotalCount("Net.HttpTimeToFirstByte", 0);

  request->Start();
  delegate.RunUntilComplete();

  EXPECT_THAT(delegate.request_status(), IsOk());
  histograms.ExpectTotalCount("Net.HttpTimeToFirstByte", 1);
}

TEST_F(URLRequestHttpJobWithMockSocketsTest,
       TestHttpTimeToFirstByteForCancelledTask) {
  base::HistogramTester histograms;
  MockWrite writes[] = {MockWrite(kSimpleGetMockWrite)};
  MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                               "Content-Length: 12\r\n\r\n"),
                      MockRead("Test Content")};

  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  TestDelegate delegate;
  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);

  request->Start();
  request->Cancel();
  delegate.RunUntilComplete();

  EXPECT_THAT(delegate.request_status(), IsError(ERR_ABORTED));
  histograms.ExpectTotalCount("Net.HttpTimeToFirstByte", 0);
}

TEST_F(URLRequestHttpJobWithMockSocketsTest,
       TestHttpJobSuccessPriorityKeyedTotalTime) {
  base::HistogramTester histograms;

  for (int priority = 0; priority < net::NUM_PRIORITIES; ++priority) {
    for (int request_index = 0; request_index <= priority; ++request_index) {
      MockWrite writes[] = {MockWrite(kSimpleGetMockWrite)};
      MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                                   "Content-Length: 12\r\n\r\n"),
                          MockRead("Test Content")};

      StaticSocketDataProvider socket_data(reads, writes);
      socket_factory_.AddSocketDataProvider(&socket_data);

      TestDelegate delegate;
      std::unique_ptr<URLRequest> request = context_->CreateRequest(
          GURL("http://www.example.com/"),
          static_cast<net::RequestPriority>(priority), &delegate,
          TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);

      request->Start();
      delegate.RunUntilComplete();
      EXPECT_THAT(delegate.request_status(), IsOk());
    }
  }

  for (int priority = 0; priority < net::NUM_PRIORITIES; ++priority) {
    histograms.ExpectTotalCount("Net.HttpJob.TotalTimeSuccess.Priority" +
                                    base::NumberToString(priority),
                                priority + 1);
  }
}

#if BUILDFLAG(CHROME_ROOT_STORE_SUPPORTED)
TEST_F(URLRequestHttpJobWithMockSocketsTest,
       TestHttpJobRecordsCrsTrustAnchorHistograms) {
  SSLSocketDataProvider ssl_socket_data(net::ASYNC, net::OK);
  ssl_socket_data.ssl_info.cert =
      ImportCertFromFile(GetTestCertsDirectory(), "ok_cert.pem");

  const int32_t kFakeCrsID = 8379;
  ssl_socket_data.ssl_info.crs_root_id = kFakeCrsID;

  socket_factory_.AddSSLSocketDataProvider(&ssl_socket_data);

  MockWrite writes[] = {MockWrite(kSimpleGetMockWrite)};
  MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                               "Content-Length: 12\r\n\r\n"),
                      MockRead("Test Content")};
  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  base::HistogramTester histograms;
  TestDelegate delegate;
  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("https://www.example.com/"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
  request->Start();
  delegate.RunUntilComplete();
  EXPECT_THAT(delegate.request_status(), IsOk());

  histograms.ExpectUniqueSample(kTrustAnchorRequestHistogram2, kFakeCrsID, 1);
}

TEST_F(URLRequestHttpJobWithMockSocketsTest,
       TestHttpJobDoesNotRecordCrsTrustAnchorHistogramsWhenNoNetworkLoad) {
  SSLSocketDataProvider ssl_socket_data(net::ASYNC, net::OK);
  ssl_socket_data.ssl_info.cert =
      ImportCertFromFile(GetTestCertsDirectory(), "ok_cert.pem");
  // Simulate a request loaded from a non-network source, such as a disk
  // cache.
  ssl_socket_data.ssl_info.crs_root_id = std::nullopt;

  socket_factory_.AddSSLSocketDataProvider(&ssl_socket_data);

  MockWrite writes[] = {MockWrite(kSimpleGetMockWrite)};
  MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                               "Content-Length: 12\r\n\r\n"),
                      MockRead("Test Content")};
  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  base::HistogramTester histograms;
  TestDelegate delegate;
  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("https://www.example.com/"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
  request->Start();
  delegate.RunUntilComplete();
  EXPECT_THAT(delegate.request_status(), IsOk());

  histograms.ExpectTotalCount(kTrustAnchorRequestHistogram2, 0);
}
#endif

TEST_F(URLRequestHttpJobWithMockSocketsTest,
       TestHttpJobRecordsTrustAnchorHistograms) {
  SSLSocketDataProvider ssl_socket_data(net::ASYNC, net::OK);
  ssl_socket_data.ssl_info.cert =
      ImportCertFromFile(GetTestCertsDirectory(), "ok_cert.pem");
  // Simulate a certificate chain issued by "C=US, O=Google Trust Services LLC,
  // CN=GTS Root R4". This publicly-trusted root was chosen as it was included
  // in 2017 and is not anticipated to be removed from all supported platforms
  // for a few decades.
  // Note: The actual cert in |cert| does not matter for this testing.
  SHA256HashValue leaf_hash = {{0}};
  SHA256HashValue intermediate_hash = {{1}};
  SHA256HashValue root_hash = {
      {0x98, 0x47, 0xe5, 0x65, 0x3e, 0x5e, 0x9e, 0x84, 0x75, 0x16, 0xe5,
       0xcb, 0x81, 0x86, 0x06, 0xaa, 0x75, 0x44, 0xa1, 0x9b, 0xe6, 0x7f,
       0xd7, 0x36, 0x6d, 0x50, 0x69, 0x88, 0xe8, 0xd8, 0x43, 0x47}};
  ssl_socket_data.ssl_info.public_key_hashes.push_back(leaf_hash);
  ssl_socket_data.ssl_info.public_key_hashes.push_back(intermediate_hash);
  ssl_socket_data.ssl_info.public_key_hashes.push_back(root_hash);

  const base::HistogramBase::Sample32 kGTSRootR4HistogramID = 486;

  socket_factory_.AddSSLSocketDataProvider(&ssl_socket_data);

  MockWrite writes[] = {MockWrite(kSimpleGetMockWrite)};
  MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                               "Content-Length: 12\r\n\r\n"),
                      MockRead("Test Content")};
  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  base::HistogramTester histograms;
  histograms.ExpectTotalCount(kTrustAnchorRequestHistogram, 0);

  TestDelegate delegate;
  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("https://www.example.com/"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
  request->Start();
  delegate.RunUntilComplete();
  EXPECT_THAT(delegate.request_status(), IsOk());

  histograms.ExpectTotalCount(kTrustAnchorRequestHistogram, 1);
  histograms.ExpectUniqueSample(kTrustAnchorRequestHistogram,
                                kGTSRootR4HistogramID, 1);
}

TEST_F(URLRequestHttpJobWithMockSocketsTest,
       TestHttpJobDoesNotRecordTrustAnchorHistogramsWhenNoNetworkLoad) {
  SSLSocketDataProvider ssl_socket_data(net::ASYNC, net::OK);
  ssl_socket_data.ssl_info.cert =
      ImportCertFromFile(GetTestCertsDirectory(), "ok_cert.pem");
  // Simulate a request loaded from a non-network source, such as a disk
  // cache.
  ssl_socket_data.ssl_info.public_key_hashes.clear();

  socket_factory_.AddSSLSocketDataProvider(&ssl_socket_data);

  MockWrite writes[] = {MockWrite(kSimpleGetMockWrite)};
  MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                               "Content-Length: 12\r\n\r\n"),
                      MockRead("Test Content")};
  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  base::HistogramTester histograms;
  histograms.ExpectTotalCount(kTrustAnchorRequestHistogram, 0);

  TestDelegate delegate;
  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("https://www.example.com/"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
  request->Start();
  delegate.RunUntilComplete();
  EXPECT_THAT(delegate.request_status(), IsOk());

  histograms.ExpectTotalCount(kTrustAnchorRequestHistogram, 0);
}

TEST_F(URLRequestHttpJobWithMockSocketsTest,
       TestHttpJobRecordsMostSpecificTrustAnchorHistograms) {
  SSLSocketDataProvider ssl_socket_data(net::ASYNC, net::OK);
  ssl_socket_data.ssl_info.cert =
      ImportCertFromFile(GetTestCertsDirectory(), "ok_cert.pem");
  // Simulate a certificate chain issued by "C=US, O=Google Trust Services LLC,
  // CN=GTS Root R4". This publicly-trusted root was chosen as it was included
  // in 2017 and is not anticipated to be removed from all supported platforms
  // for a few decades.
  // Note: The actual cert in |cert| does not matter for this testing.
  SHA256HashValue leaf_hash = {{0}};
  SHA256HashValue intermediate_hash = {{1}};
  SHA256HashValue gts_root_r3_hash = {
      {0x41, 0x79, 0xed, 0xd9, 0x81, 0xef, 0x74, 0x74, 0x77, 0xb4, 0x96,
       0x26, 0x40, 0x8a, 0xf4, 0x3d, 0xaa, 0x2c, 0xa7, 0xab, 0x7f, 0x9e,
       0x08, 0x2c, 0x10, 0x60, 0xf8, 0x40, 0x96, 0x77, 0x43, 0x48}};
  SHA256HashValue gts_root_r4_hash = {
      {0x98, 0x47, 0xe5, 0x65, 0x3e, 0x5e, 0x9e, 0x84, 0x75, 0x16, 0xe5,
       0xcb, 0x81, 0x86, 0x06, 0xaa, 0x75, 0x44, 0xa1, 0x9b, 0xe6, 0x7f,
       0xd7, 0x36, 0x6d, 0x50, 0x69, 0x88, 0xe8, 0xd8, 0x43, 0x47}};
  ssl_socket_data.ssl_info.public_key_hashes.push_back(leaf_hash);
  ssl_socket_data.ssl_info.public_key_hashes.push_back(intermediate_hash);
  ssl_socket_data.ssl_info.public_key_hashes.push_back(gts_root_r3_hash);
  ssl_socket_data.ssl_info.public_key_hashes.push_back(gts_root_r4_hash);

  const base::HistogramBase::Sample32 kGTSRootR3HistogramID = 485;

  socket_factory_.AddSSLSocketDataProvider(&ssl_socket_data);

  MockWrite writes[] = {MockWrite(kSimpleGetMockWrite)};
  MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                               "Content-Length: 12\r\n\r\n"),
                      MockRead("Test Content")};
  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  base::HistogramTester histograms;
  histograms.ExpectTotalCount(kTrustAnchorRequestHistogram, 0);

  TestDelegate delegate;
  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("https://www.example.com/"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
  request->Start();
  delegate.RunUntilComplete();
  EXPECT_THAT(delegate.request_status(), IsOk());

  histograms.ExpectTotalCount(kTrustAnchorRequestHistogram, 1);
  histograms.ExpectUniqueSample(kTrustAnchorRequestHistogram,
                                kGTSRootR3HistogramID, 1);
}

TEST_F(URLRequestHttpJobWithMockSocketsTest, EncodingAdvertisementOnRange) {
  MockWrite writes[] = {
      MockWrite("GET / HTTP/1.1\r\n"
                "Host: www.example.com\r\n"
                "Connection: keep-alive\r\n"
                "User-Agent: \r\n"
                "Accept-Encoding: identity\r\n"
                "Accept-Language: en-us,fr\r\n"
                "Range: bytes=0-1023\r\n\r\n")};

  MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                               "Accept-Ranges: bytes\r\n"
                               "Content-Length: 12\r\n\r\n"),
                      MockRead("Test Content")};

  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  TestDelegate delegate;
  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);

  // Make the extra header to trigger the change in "Accepted-Encoding"
  HttpRequestHeaders headers;
  headers.SetHeader("Range", "bytes=0-1023");
  request->SetExtraRequestHeaders(headers);

  request->Start();
  delegate.RunUntilComplete();

  EXPECT_THAT(delegate.request_status(), IsOk());
  EXPECT_EQ(12, request->received_response_content_length());
  EXPECT_EQ(CountWriteByteSize(writes), request->GetTotalSentBytes());
  EXPECT_EQ(CountReadByteSize(reads), request->GetTotalReceivedBytes());
}

TEST_F(URLRequestHttpJobWithMockSocketsTest, RangeRequestOverrideEncoding) {
  MockWrite writes[] = {
      MockWrite("GET / HTTP/1.1\r\n"
                "Host: www.example.com\r\n"
                "Connection: keep-alive\r\n"
                "Accept-Encoding: gzip, deflate\r\n"
                "User-Agent: \r\n"
                "Accept-Language: en-us,fr\r\n"
                "Range: bytes=0-1023\r\n\r\n")};

  MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                               "Accept-Ranges: bytes\r\n"
                               "Content-Length: 12\r\n\r\n"),
                      MockRead("Test Content")};

  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  TestDelegate delegate;
  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);

  // Explicitly set "Accept-Encoding" to make sure it's not overridden by
  // AddExtraHeaders
  HttpRequestHeaders headers;
  headers.SetHeader("Accept-Encoding", "gzip, deflate");
  headers.SetHeader("Range", "bytes=0-1023");
  request->SetExtraRequestHeaders(headers);

  request->Start();
  delegate.RunUntilComplete();

  EXPECT_THAT(delegate.request_status(), IsOk());
  EXPECT_EQ(12, request->received_response_content_length());
  EXPECT_EQ(CountWriteByteSize(writes), request->GetTotalSentBytes());
  EXPECT_EQ(CountReadByteSize(reads), request->GetTotalReceivedBytes());
}

TEST_F(URLRequestHttpJobTest, TestCancelWhileReadingCookies) {
  auto context_builder = CreateTestURLRequestContextBuilder();
  context_builder->SetCookieStore(std::make_unique<DelayedCookieMonster>());
  auto context = context_builder->Build();

  TestDelegate delegate;
  std::unique_ptr<URLRequest> request = context->CreateRequest(
      GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);

  request->Start();
  request->Cancel();
  delegate.RunUntilComplete();

  EXPECT_THAT(delegate.request_status(), IsError(ERR_ABORTED));
}

// Make sure that SetPriority actually sets the URLRequestHttpJob's
// priority, before start.  Other tests handle the after start case.
TEST_F(URLRequestHttpJobTest, SetPriorityBasic) {
  auto job = std::make_unique<TestURLRequestHttpJob>(req_.get());
  EXPECT_EQ(DEFAULT_PRIORITY, job->priority());

  job->SetPriority(LOWEST);
  EXPECT_EQ(LOWEST, job->priority());

  job->SetPriority(LOW);
  EXPECT_EQ(LOW, job->priority());
}

// Make sure that URLRequestHttpJob passes on its priority to its
// transaction on start.
TEST_F(URLRequestHttpJobTest, SetTransactionPriorityOnStart) {
  TestScopedURLInterceptor interceptor(
      req_->url(), std::make_unique<TestURLRequestHttpJob>(req_.get()));
  req_->SetPriority(LOW);

  EXPECT_FALSE(network_layer().last_transaction());

  req_->Start();

  ASSERT_TRUE(network_layer().last_transaction());
  EXPECT_EQ(LOW, network_layer().last_transaction()->priority());
}

// Make sure that URLRequestHttpJob passes on its priority updates to
// its transaction.
TEST_F(URLRequestHttpJobTest, SetTransactionPriority) {
  TestScopedURLInterceptor interceptor(
      req_->url(), std::make_unique<TestURLRequestHttpJob>(req_.get()));
  req_->SetPriority(LOW);
  req_->Start();
  ASSERT_TRUE(network_layer().last_transaction());
  EXPECT_EQ(LOW, network_layer().last_transaction()->priority());

  req_->SetPriority(HIGHEST);
  EXPECT_EQ(HIGHEST, network_layer().last_transaction()->priority());
}

TEST_F(URLRequestHttpJobTest, ConnectedCallbackAfterDestruction) {
  req_->Start();
  ASSERT_TRUE(network_layer().last_transaction());
  HttpTransaction::ConnectedCallback callback =
      network_layer().last_transaction()->connected_callback();
  ASSERT_TRUE(callback);

  req_.reset();

  EXPECT_EQ(ERR_ABORTED, callback.Run(TransportInfo(), base::DoNothing()));
}

TEST_F(URLRequestHttpJobTest, HSTSInternalRedirectTest) {
  // Setup HSTS state.
  context_->transport_security_state()->AddHSTS(
      "upgrade.test", base::Time::Now() + base::Seconds(10), true);
  // Setting `is_top_level_nav` true prevents the upgrade from being blocked by
  // kHstsTopLevelNavigationsOnly.
  ASSERT_TRUE(context_->transport_security_state()->ShouldUpgradeToSSL(
      "upgrade.test", /*is_top_level_nav=*/true));
  ASSERT_FALSE(context_->transport_security_state()->ShouldUpgradeToSSL(
      "no-upgrade.test", /*is_top_level_nav=*/true));

  struct TestCase {
    const char* url;
    bool upgrade_expected;
    const char* upgraded_url;
  } cases[] = {
      {"http://upgrade.test/", true, "https://upgrade.test/"},
      {"http://upgrade.test:123/", true, "https://upgrade.test:123/"},
      {"http://no-upgrade.test/", false, "http://no-upgrade.test/"},
      {"http://no-upgrade.test:123/", false, "http://no-upgrade.test:123/"},
#if BUILDFLAG(ENABLE_WEBSOCKETS)
      {"ws://upgrade.test/", true, "wss://upgrade.test/"},
      {"ws://upgrade.test:123/", true, "wss://upgrade.test:123/"},
      {"ws://no-upgrade.test/", false, "ws://no-upgrade.test/"},
      {"ws://no-upgrade.test:123/", false, "ws://no-upgrade.test:123/"},
#endif  // BUILDFLAG(ENABLE_WEBSOCKETS)
  };

  // This test has a few different test configurations, a combination of:
  // * kHstsTopLevelNavigationsOnly enabled/disabled.
  // * Request is considered a main frame navigation or not.
  for (bool top_level_only_enabled : {false, true}) {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeatureState(
        features::kHstsTopLevelNavigationsOnly, top_level_only_enabled);

    for (bool is_main_frame_navigation : {false, true}) {
      for (const auto& test : cases) {
        std::stringstream scoped_trace_message;
        scoped_trace_message
            << "url: " << test.url << ", feature state: "
            << (top_level_only_enabled ? "enabled" : "disabled")
            << ", main frame navigation: "
            << (is_main_frame_navigation ? "yes" : "no");
        SCOPED_TRACE(scoped_trace_message.str());

        GURL url = GURL(test.url);
        url::Origin origin = url::Origin::Create(url);

        bool is_for_websockets = url.SchemeIsWSOrWSS();

        if (is_for_websockets && is_main_frame_navigation) {
          // Websockets are never main frame navigations, so skip this case.
          continue;
        }

        TestDelegate d;
        TestNetworkDelegate network_delegate;
        std::unique_ptr<URLRequest> r(context_->CreateRequest(
            url, DEFAULT_PRIORITY, &d, TRAFFIC_ANNOTATION_FOR_TESTS,
            net::handles::kInvalidNetworkHandle, is_for_websockets));

        // Only apply for main frame navigation based runs.
        if (is_main_frame_navigation) {
          r->set_isolation_info(IsolationInfo::Create(
              IsolationInfo::RequestType::kMainFrame, origin, origin,
              SiteForCookies::FromOrigin(origin)));
        }
        net_log_observer_.Clear();
        r->Start();
        d.RunUntilComplete();

        // An upgrade should be expected when
        // * The test case expects an upgrade AND
        // * The run isn't a non-main frame navigation with
        // `top_level_only_enabled`.
        const bool upgrade_expected =
            test.upgrade_expected &&
            !(!is_main_frame_navigation && top_level_only_enabled);

        if (upgrade_expected) {
          auto entries = net_log_observer_.GetEntriesWithType(
              net::NetLogEventType::URL_REQUEST_REDIRECT_JOB);
          int redirects = entries.size();
          for (const auto& entry : entries) {
            EXPECT_EQ("HSTS", GetStringValueFromParams(entry, "reason"));
          }
          EXPECT_EQ(1, redirects);
          EXPECT_EQ(1, d.received_redirect_count());
          EXPECT_EQ(2u, r->url_chain().size());

          EXPECT_EQ(GURL(test.upgraded_url), r->url());
        } else {
          EXPECT_EQ(0, d.received_redirect_count());
          EXPECT_EQ(1u, r->url_chain().size());

          EXPECT_EQ(GURL(test.url), r->url());
        }
      }
    }
  }
}

// Tests that requests to hosts that IsCanonicalizedHostCompliant() rejects fail
// with ERR_INVALID_URL without creating a transaction, and that valid hosts and
// IP literals are not affected.
TEST_F(URLRequestHttpJobTest, NonCompliantHosts) {
  // Ensure HSTS applies to subresource requests.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kHstsTopLevelNavigationsOnly);

  // TransportSecurityState can't canonicalize invalid hostnames, so
  // includeSubdomains entries don't apply to them. Without the host check, the
  // invalid subdomains of example.test below would not be upgraded.
  context_->transport_security_state()->AddHSTS(
      "example.test", base::Time::Now() + base::Seconds(10),
      /*include_subdomains=*/true);

  const std::string kLabel63(63, 'a');
  const struct {
    std::string url;
    bool expect_rejected;
    bool expect_hsts_redirect = false;
    bool is_for_websockets = false;
  } kTestCases[] = {
      {"http://a!b.example.test/", true},
      {"https://a!b.example.test/", true},
      {"http://a$b.test/", true},
      {"http://a..b.test/", true},
      {"http://foo.-bar/", true},
      {"http://" + kLabel63 + "a.example.test/", true},
      // Total hostname length of 255.
      {"http://" + kLabel63 + "." + kLabel63 + "." + kLabel63 + "." + kLabel63 +
           "/",
       true},
#if BUILDFLAG(ENABLE_WEBSOCKETS)
      {"ws://a!b.example.test/", true, /*expect_hsts_redirect=*/false,
       /*is_for_websockets=*/true},
#endif  // BUILDFLAG(ENABLE_WEBSOCKETS)

      // Positive control for HSTS being applied.
      {"http://valid.example.test/", false, /*expect_hsts_redirect=*/true},
      {"http://" + kLabel63 + ".test/", false},
      {"http://under_score.test/", false},
      {"http://trailing-dot.test./", false},
      {"http://127.0.0.1/", false},
      {"http://[::1]/", false},
  };

  for (const auto& test : kTestCases) {
    SCOPED_TRACE(test.url);
    GURL url(test.url);
    ASSERT_TRUE(url.is_valid());

    int initial_transaction_count = network_layer().transaction_count();
    TestDelegate d;
    std::unique_ptr<URLRequest> r(context_->CreateRequest(
        url, DEFAULT_PRIORITY, &d, TRAFFIC_ANNOTATION_FOR_TESTS,
        net::handles::kInvalidNetworkHandle, test.is_for_websockets));
    r->Start();
    d.RunUntilComplete();

    if (test.expect_rejected) {
      EXPECT_THAT(d.request_status(), IsError(ERR_INVALID_URL));
      EXPECT_EQ(0, d.received_redirect_count());
      EXPECT_EQ(initial_transaction_count, network_layer().transaction_count());
    } else {
      EXPECT_EQ(test.expect_hsts_redirect ? 1 : 0, d.received_redirect_count());
      // The HSTS redirect itself doesn't create a transaction, so there should
      // be one transaction in either case.
      EXPECT_EQ(initial_transaction_count + 1,
                network_layer().transaction_count());
    }
  }
}

// Tests HSTS upgrades for MPArch frames (such as Fenced Frames). MPArch frames
// are similar to "normal" frames except that they set the IsolationInfo's
// nonce.
TEST_F(URLRequestHttpJobTest, HSTSInternalRedirectTestMPArchFrames) {
  // Setup HSTS state.
  context_->transport_security_state()->AddHSTS(
      "upgrade.test", base::Time::Now() + base::Seconds(10), true);
  // Setting `is_top_level_nav` true prevents the upgrade from being blocked by
  // kHstsTopLevelNavigationsOnly.
  ASSERT_TRUE(context_->transport_security_state()->ShouldUpgradeToSSL(
      "upgrade.test", /*is_top_level_nav=*/true));
  ASSERT_FALSE(context_->transport_security_state()->ShouldUpgradeToSSL(
      "no-upgrade.test", /*is_top_level_nav=*/true));

  struct TestCase {
    const char* url;
    // Upgrades for MPArch frames should only occur when
    // kHstsTopLevelNavigationsOnly is disabled.
    bool upgrade_expected;
    const char* upgraded_url;
  } cases[] = {
      {"http://upgrade.test/", true, "https://upgrade.test/"},
      {"http://upgrade.test:123/", true, "https://upgrade.test:123/"},
      {"http://no-upgrade.test/", false, "http://no-upgrade.test/"},
      {"http://no-upgrade.test:123/", false, "http://no-upgrade.test:123/"},
  };

  // This test has a few different test configurations, a combination of:
  // * kHstsTopLevelNavigationsOnly enabled/disabled.
  // * Request is considered a main frame navigation or not.
  for (bool top_level_only_enabled : {false, true}) {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeatureState(
        features::kHstsTopLevelNavigationsOnly, top_level_only_enabled);

    // Even though MPArch frames are embedded within a "normal" frame their
    // navigations are still considered "main frame navigations".
    for (bool is_main_frame_navigation : {false, true}) {
      for (const auto& test : cases) {
        std::stringstream scoped_trace_message;
        scoped_trace_message
            << "url: " << test.url << ", feature state: "
            << (top_level_only_enabled ? "enabled" : "disabled")
            << ", main frame navigation: "
            << (is_main_frame_navigation ? "yes" : "no");
        SCOPED_TRACE(scoped_trace_message.str());

        GURL url = GURL(test.url);
        url::Origin origin = url::Origin::Create(url);

        TestDelegate d;
        TestNetworkDelegate network_delegate;
        std::unique_ptr<URLRequest> r(context_->CreateRequest(
            url, DEFAULT_PRIORITY, &d, TRAFFIC_ANNOTATION_FOR_TESTS,
            net::handles::kInvalidNetworkHandle, false));

        // Only apply for main frame navigation based runs.
        if (is_main_frame_navigation) {
          r->set_isolation_info(IsolationInfo::Create(
              IsolationInfo::RequestType::kMainFrame, origin, origin,
              SiteForCookies::FromOrigin(origin),
              /*nonce=*/base::UnguessableToken::Create()));
        } else {
          r->set_isolation_info(IsolationInfo::Create(
              IsolationInfo::RequestType::kOther, origin, origin,
              SiteForCookies::FromOrigin(origin),
              /*nonce=*/base::UnguessableToken::Create()));
        }
        net_log_observer_.Clear();
        r->Start();
        d.RunUntilComplete();

        // An upgrade should be expected when
        // * The test case expects an upgrade AND
        // * `top_level_only_enabled` is false.
        //
        // This is because since these frames' "main frame" navigations aren't
        // true top-level navgiations (or, outermost main frame navigations)
        // they should never be upgraded when the feature is enabled.
        const bool upgrade_expected =
            test.upgrade_expected && !top_level_only_enabled;

        if (upgrade_expected) {
          auto entries = net_log_observer_.GetEntriesWithType(
              net::NetLogEventType::URL_REQUEST_REDIRECT_JOB);
          int redirects = entries.size();
          for (const auto& entry : entries) {
            EXPECT_EQ("HSTS", GetStringValueFromParams(entry, "reason"));
          }
          EXPECT_EQ(1, redirects);
          EXPECT_EQ(1, d.received_redirect_count());
          EXPECT_EQ(2u, r->url_chain().size());

          EXPECT_EQ(GURL(test.upgraded_url), r->url());
        } else {
          EXPECT_EQ(0, d.received_redirect_count());
          EXPECT_EQ(1u, r->url_chain().size());

          EXPECT_EQ(GURL(test.url), r->url());
        }
      }
    }
  }
}

TEST_F(URLRequestHttpJobTest, ShouldBypassHSTS) {
  // Setup HSTS state.
  context_->transport_security_state()->AddHSTS(
      "upgrade.test", base::Time::Now() + base::Seconds(30), true);
  // Setting `is_top_level_nav` true prevents the upgrade from being blocked by
  // kHstsTopLevelNavigationsOnly.
  ASSERT_TRUE(context_->transport_security_state()->ShouldUpgradeToSSL(
      "upgrade.test", /*is_top_level_nav=*/true));

  struct TestCase {
    const char* url;
    bool bypass_hsts;
    const char* url_expected;
  } cases[] = {
      {"http://upgrade.test/example.crl", true,
       "http://upgrade.test/example.crl"},
      // This test ensures that the HSTS check and upgrade happens prior to
      // cache and socket pool checks
      {"http://upgrade.test/example.crl", false,
       "https://upgrade.test/example.crl"},
      {"http://upgrade.test", false, "https://upgrade.test"},
      {"http://upgrade.test:1080", false, "https://upgrade.test:1080"},
#if BUILDFLAG(ENABLE_WEBSOCKETS)
      {"ws://upgrade.test/example.crl", true, "ws://upgrade.test/example.crl"},
      {"ws://upgrade.test/example.crl", false,
       "wss://upgrade.test/example.crl"},
      {"ws://upgrade.test", false, "wss://upgrade.test"},
      {"ws://upgrade.test:1080", false, "wss://upgrade.test:1080"},
#endif  // BUILDFLAG(ENABLE_WEBSOCKETS)
  };

  for (bool top_level_only_enabled : {false, true}) {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeatureState(
        features::kHstsTopLevelNavigationsOnly, top_level_only_enabled);

    for (const auto& test : cases) {
      std::stringstream scoped_trace_message;
      scoped_trace_message << "url: " << test.url << ", feature state: "
                           << (top_level_only_enabled ? "enabled" : "disabled");
      SCOPED_TRACE(scoped_trace_message.str());

      GURL url = GURL(test.url);
      url::Origin origin = url::Origin::Create(url);
      // This is needed to bypass logic that rejects using URLRequests directly
      // for WebSocket requests.
      bool is_for_websockets = url.SchemeIsWSOrWSS();

      if (is_for_websockets && top_level_only_enabled) {
        // Websocket upgrades can't happen when only top-level navigations are
        // upgraded, so skip these test cases
        continue;
      }

      TestDelegate d;
      TestNetworkDelegate network_delegate;
      std::unique_ptr<URLRequest> r(context_->CreateRequest(
          url, DEFAULT_PRIORITY, &d, TRAFFIC_ANNOTATION_FOR_TESTS,
          net::handles::kInvalidNetworkHandle, is_for_websockets));
      if (!is_for_websockets) {
        r->set_isolation_info(IsolationInfo::Create(
            IsolationInfo::RequestType::kMainFrame, origin, origin,
            SiteForCookies::FromOrigin(origin)));
      }
      if (test.bypass_hsts) {
        r->SetLoadFlags(net::LOAD_SHOULD_BYPASS_HSTS);
        r->set_disallow_credentials();
      }

      net_log_observer_.Clear();
      r->Start();
      d.RunUntilComplete();

      if (test.bypass_hsts) {
        EXPECT_EQ(0, d.received_redirect_count());
        EXPECT_EQ(1u, r->url_chain().size());
      } else {
        auto entries = net_log_observer_.GetEntriesWithType(
            net::NetLogEventType::URL_REQUEST_REDIRECT_JOB);
        int redirects = entries.size();
        for (const auto& entry : entries) {
          EXPECT_EQ("HSTS", GetStringValueFromParams(entry, "reason"));
        }
        EXPECT_EQ(1, redirects);
        EXPECT_EQ(1, d.received_redirect_count());
        EXPECT_EQ(2u, r->url_chain().size());
      }
      EXPECT_EQ(GURL(test.url_expected), r->url());
    }
  }
}

#if BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)

class URLRequestHttpJobWithMockSocketsDeviceBoundSessionServiceTest
    : public TestWithTaskEnvironment {
 protected:
  explicit URLRequestHttpJobWithMockSocketsDeviceBoundSessionServiceTest(
      base::test::TaskEnvironment::TimeSource time_source =
          base::test::TaskEnvironment::TimeSource::DEFAULT)
      : TestWithTaskEnvironment(time_source) {
    auto context_builder = CreateTestURLRequestContextBuilder();
    context_builder->set_client_socket_factory_for_testing(&socket_factory_);
    context_builder->set_device_bound_session_service(
        std::make_unique<
            testing::StrictMock<device_bound_sessions::SessionServiceMock>>());
    context_ = context_builder->Build();
    request_ = context_->CreateRequest(
        GURL("https://www.example.com"), DEFAULT_PRIORITY, &delegate_,
        TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
    request_->set_device_bound_session_mode(
        net::DeviceBoundSessionMode::kAllowed);
    EXPECT_CALL(GetMockService(), HandleGenerateKeyHeader)
        .WillRepeatedly(Return(false));
  }

  device_bound_sessions::SessionServiceMock& GetMockService() {
    return *static_cast<device_bound_sessions::SessionServiceMock*>(
        context_->device_bound_session_service());
  }

  void SetMainFrameNavigation(
      const GURL& url = GURL("https://www.example.com")) {
    url::Origin origin = url::Origin::Create(url);
    request_->set_isolation_info(
        IsolationInfo::Create(IsolationInfo::RequestType::kMainFrame, origin,
                              origin, SiteForCookies::FromOrigin(origin)));
  }

  void AddMockSuccessResponse(std::string_view host = "www.example.com") {
    auto data = std::make_unique<MockSocketData>();
    data->ssl_data =
        std::make_unique<net::SSLSocketDataProvider>(net::ASYNC, net::OK);
    data->ssl_data->ssl_info.cert =
        ImportCertFromFile(GetTestCertsDirectory(), "ok_cert.pem");
    socket_factory_.AddSSLSocketDataProvider(data->ssl_data.get());

    data->write_headers = base::StrCat(
        {"GET / HTTP/1.1\r\nHost: ", host,
         "\r\nConnection: keep-alive\r\nUser-Agent: \r\nAccept-Encoding: gzip, "
         "deflate\r\nAccept-Language: en-us,fr\r\n\r\n"});
    data->writes = {MockWrite(base::span(data->write_headers))};

    data->reads = {MockRead("HTTP/1.1 200 OK\r\n"
                            "Accept-Ranges: bytes\r\n"
                            "Content-Length: 12\r\n\r\n"),
                   MockRead("Test Content")};
    data->socket_data =
        std::make_unique<StaticSocketDataProvider>(data->reads, data->writes);
    socket_factory_.AddSocketDataProvider(data->socket_data.get());
    mock_socket_data_.push_back(std::move(data));
  }

  struct MockSocketData {
    std::string write_headers;
    std::vector<MockWrite> writes;
    std::vector<MockRead> reads;
    std::unique_ptr<net::SSLSocketDataProvider> ssl_data;
    std::unique_ptr<StaticSocketDataProvider> socket_data;
  };

  MockClientSocketFactory socket_factory_;
  std::vector<std::unique_ptr<MockSocketData>> mock_socket_data_;
  std::unique_ptr<URLRequestContext> context_;
  TestDelegate delegate_;
  std::unique_ptr<URLRequest> request_;
};

TEST_F(URLRequestHttpJobWithMockSocketsDeviceBoundSessionServiceTest,
       ShouldRespondToDeviceBoundSessionHeader) {
  const MockWrite writes[] = {
      MockWrite("GET / HTTP/1.1\r\n"
                "Host: www.example.com\r\n"
                "Connection: keep-alive\r\n"
                "User-Agent: \r\n"
                "Accept-Encoding: gzip, deflate\r\n"
                "Accept-Language: en-us,fr\r\n\r\n")};

  const MockRead reads[] = {
      MockRead("HTTP/1.1 200 OK\r\n"
               "Accept-Ranges: bytes\r\n"
               "Secure-Session-Registration: (ES256);path=\"new\";"
               "challenge=\"test\"\r\n"
               "Content-Length: 12\r\n\r\n"),
      MockRead("Test Content")};

  net::SSLSocketDataProvider ssl_socket_data_provider(net::ASYNC, net::OK);
  ssl_socket_data_provider.ssl_info.cert =
      ImportCertFromFile(GetTestCertsDirectory(), "ok_cert.pem");
  socket_factory_.AddSSLSocketDataProvider(&ssl_socket_data_provider);
  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  EXPECT_CALL(GetMockService(), ShouldDefer).WillOnce(Return(std::nullopt));
  request_->Start();
  EXPECT_CALL(GetMockService(), HandleResponseHeaders).Times(1);
  delegate_.RunUntilComplete();
  EXPECT_THAT(delegate_.request_status(), IsOk());
}

TEST_F(URLRequestHttpJobWithMockSocketsDeviceBoundSessionServiceTest,
       DeferRequestIfNeeded) {
  base::HistogramTester histogram_tester;
  const MockWrite writes[] = {
      MockWrite("GET / HTTP/1.1\r\n"
                "Host: www.example.com\r\n"
                "Connection: keep-alive\r\n"
                "User-Agent: \r\n"
                "Accept-Encoding: gzip, deflate\r\n"
                "Accept-Language: en-us,fr\r\n\r\n")};

  const MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                                     "Accept-Ranges: bytes\r\n"
                                     "Content-Length: 12\r\n\r\n"),
                            MockRead("Test Content")};

  net::SSLSocketDataProvider ssl_socket_data_provider(net::ASYNC, net::OK);
  ssl_socket_data_provider.ssl_info.cert =
      ImportCertFromFile(GetTestCertsDirectory(), "ok_cert.pem");
  socket_factory_.AddSSLSocketDataProvider(&ssl_socket_data_provider);
  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  {
    device_bound_sessions::SessionKey expected_key{
        SchemefulSite(GURL("https://example.com")),
        device_bound_sessions::Session::Id("test")};

    InSequence s;
    EXPECT_CALL(GetMockService(), ShouldDefer).WillOnce([](Unused, Unused) {
      return device_bound_sessions::SessionService::DeferralParams(
          device_bound_sessions::Session::Id("test"));
    });
    EXPECT_CALL(GetMockService(), DeferRequestForRefresh)
        .WillOnce([expected_key](device_bound_sessions::DbscRequest request,
                                 Unused,
                                 device_bound_sessions::SessionServiceMock::
                                     RefreshCompleteCallback callback) {
          request.set_device_bound_session_usage(
              expected_key,
              net::device_bound_sessions::SessionUsage::kDeferred);
          std::move(callback).Run(
              device_bound_sessions::RefreshResult::kUnreachable);
        });
    EXPECT_CALL(GetMockService(), ShouldDefer)
        .WillOnce([expected_key](device_bound_sessions::DbscRequest request,
                                 Unused) {
          EXPECT_THAT(request.device_bound_session_deferrals(),
                      ElementsAre(Pair(
                          expected_key,
                          device_bound_sessions::RefreshResult::kUnreachable)));
          return std::nullopt;
        });
    EXPECT_CALL(GetMockService(), HandleResponseHeaders).Times(1);
  }

  request_->Start();
  delegate_.RunUntilComplete();
  EXPECT_THAT(delegate_.request_status(), IsOk());
  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.RequestDeferralCount",
      /*sample=*/1,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.RequestDeferralDecision3",
      /*sample=*/device_bound_sessions::SessionUsage::kDeferred,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.InScopeRequestWasDeferred",
      /*sample=*/true,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectTotalCount(
      "Net.DeviceBoundSessions.InScopeNavigationRequestWasDeferred", 0);
}

TEST_F(URLRequestHttpJobWithMockSocketsDeviceBoundSessionServiceTest,
       DontDeferRequestIfNotNeeded) {
  base::HistogramTester histogram_tester;
  const MockWrite writes[] = {
      MockWrite("GET / HTTP/1.1\r\n"
                "Host: www.example.com\r\n"
                "Connection: keep-alive\r\n"
                "User-Agent: \r\n"
                "Accept-Encoding: gzip, deflate\r\n"
                "Accept-Language: en-us,fr\r\n\r\n")};

  const MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                                     "Accept-Ranges: bytes\r\n"
                                     "Content-Length: 12\r\n\r\n"),
                            MockRead("Test Content")};

  net::SSLSocketDataProvider ssl_socket_data_provider(net::ASYNC, net::OK);
  ssl_socket_data_provider.ssl_info.cert =
      ImportCertFromFile(GetTestCertsDirectory(), "ok_cert.pem");
  socket_factory_.AddSSLSocketDataProvider(&ssl_socket_data_provider);
  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  EXPECT_CALL(GetMockService(), ShouldDefer).WillOnce([](Unused, Unused) {
    return std::nullopt;
  });
  EXPECT_CALL(GetMockService(), HandleResponseHeaders).Times(1);
  request_->Start();
  delegate_.RunUntilComplete();
  EXPECT_THAT(delegate_.request_status(), IsOk());

  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.RequestDeferralCount",
      /*sample=*/0,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.RequestDeferralDecision3",
      /*sample=*/device_bound_sessions::SessionUsage::kNoSiteMatchNotInScope,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectTotalCount(
      "Net.DeviceBoundSessions.InScopeRequestWasDeferred", 0);
  histogram_tester.ExpectTotalCount(
      "Net.DeviceBoundSessions.InScopeNavigationRequestWasDeferred", 0);
}

TEST_F(URLRequestHttpJobWithMockSocketsDeviceBoundSessionServiceTest,
       DeferMultipleTimesIfNeeded) {
  const MockWrite writes[] = {
      MockWrite("GET / HTTP/1.1\r\n"
                "Host: www.example.com\r\n"
                "Connection: keep-alive\r\n"
                "User-Agent: \r\n"
                "Accept-Encoding: gzip, deflate\r\n"
                "Accept-Language: en-us,fr\r\n\r\n")};

  const MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                                     "Accept-Ranges: bytes\r\n"
                                     "Content-Length: 12\r\n\r\n"),
                            MockRead("Test Content")};

  net::SSLSocketDataProvider ssl_socket_data_provider(net::ASYNC, net::OK);
  ssl_socket_data_provider.ssl_info.cert =
      ImportCertFromFile(GetTestCertsDirectory(), "ok_cert.pem");
  socket_factory_.AddSSLSocketDataProvider(&ssl_socket_data_provider);
  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  {
    SchemefulSite expected_site(GURL("https://example.com"));
    device_bound_sessions::SessionKey first_expected_key{
        expected_site, device_bound_sessions::Session::Id("test")};
    device_bound_sessions::SessionKey second_expected_key{
        expected_site, device_bound_sessions::Session::Id("test2")};

    InSequence s;
    EXPECT_CALL(GetMockService(), ShouldDefer)
        .WillOnce(Return(device_bound_sessions::SessionService::DeferralParams(
            device_bound_sessions::Session::Id("test"))));
    EXPECT_CALL(GetMockService(), DeferRequestForRefresh)
        .WillOnce(base::test::RunOnceCallback<2>(
            device_bound_sessions::RefreshResult::kUnreachable));
    EXPECT_CALL(GetMockService(), ShouldDefer)
        .WillOnce([first_expected_key](
                      device_bound_sessions::DbscRequest request, Unused) {
          EXPECT_THAT(request.device_bound_session_deferrals(),
                      ElementsAre(Pair(
                          first_expected_key,
                          device_bound_sessions::RefreshResult::kUnreachable)));
          return device_bound_sessions::SessionService::DeferralParams(
              device_bound_sessions::Session::Id("test2"));
        });
    EXPECT_CALL(GetMockService(), DeferRequestForRefresh)
        .WillOnce(base::test::RunOnceCallback<2>(
            device_bound_sessions::RefreshResult::kUnreachable));
    EXPECT_CALL(GetMockService(), ShouldDefer)
        .WillOnce([first_expected_key, second_expected_key](
                      device_bound_sessions::DbscRequest request, Unused) {
          EXPECT_THAT(
              request.device_bound_session_deferrals(),
              UnorderedElementsAre(
                  Pair(first_expected_key,
                       device_bound_sessions::RefreshResult::kUnreachable),
                  Pair(second_expected_key,
                       device_bound_sessions::RefreshResult::kUnreachable)));

          return std::nullopt;
        });
    EXPECT_CALL(GetMockService(), HandleResponseHeaders).Times(1);
  }

  request_->Start();
  delegate_.RunUntilComplete();
  EXPECT_THAT(delegate_.request_status(), IsOk());
}

TEST_F(URLRequestHttpJobWithMockSocketsDeviceBoundSessionServiceTest,
       MultipleSessionUsages) {
  base::HistogramTester histogram_tester;
  const MockWrite writes[] = {
      MockWrite("GET / HTTP/1.1\r\n"
                "Host: www.example.com\r\n"
                "Connection: keep-alive\r\n"
                "User-Agent: \r\n"
                "Accept-Encoding: gzip, deflate\r\n"
                "Accept-Language: en-us,fr\r\n\r\n")};

  const MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                                     "Accept-Ranges: bytes\r\n"
                                     "Content-Length: 12\r\n\r\n"),
                            MockRead("Test Content")};

  net::SSLSocketDataProvider ssl_socket_data_provider(net::ASYNC, net::OK);
  ssl_socket_data_provider.ssl_info.cert =
      ImportCertFromFile(GetTestCertsDirectory(), "ok_cert.pem");
  socket_factory_.AddSSLSocketDataProvider(&ssl_socket_data_provider);
  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  {
    SchemefulSite expected_site(GURL("https://example.com"));
    device_bound_sessions::SessionKey first_key{
        expected_site, device_bound_sessions::Session::Id("test")};
    device_bound_sessions::SessionKey second_key{
        expected_site, device_bound_sessions::Session::Id("test2")};

    InSequence s;
    EXPECT_CALL(GetMockService(), ShouldDefer)
        .WillOnce(
            [first_key, second_key](device_bound_sessions::DbscRequest request,
                                    Unused) {
              request.set_device_bound_session_usage(
                  first_key, net::device_bound_sessions::SessionUsage::
                                 kInScopeRefreshNotYetNeeded);
              request.set_device_bound_session_usage(
                  second_key, net::device_bound_sessions::SessionUsage::
                                  kInScopeProactiveRefreshNotPossible);
              return std::nullopt;
            });
    EXPECT_CALL(GetMockService(), HandleResponseHeaders).Times(1);
  }

  request_->Start();
  delegate_.RunUntilComplete();
  EXPECT_THAT(delegate_.request_status(), IsOk());
  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.RequestDeferralCount",
      /*sample=*/0,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.RequestDeferralDecision3",
      /*sample=*/
      device_bound_sessions::SessionUsage::kInScopeProactiveRefreshNotPossible,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.InScopeRequestWasDeferred",
      /*sample=*/false,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectTotalCount(
      "Net.DeviceBoundSessions.InScopeNavigationRequestWasDeferred", 0);
}

TEST_F(URLRequestHttpJobWithMockSocketsDeviceBoundSessionServiceTest,
       DeferSuccessfulRefresh) {
  const MockWrite writes[] = {
      MockWrite("GET / HTTP/1.1\r\n"
                "Host: www.example.com\r\n"
                "Connection: keep-alive\r\n"
                "User-Agent: \r\n"
                "Accept-Encoding: gzip, deflate\r\n"
                "Accept-Language: en-us,fr\r\n\r\n")};

  const MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                                     "Accept-Ranges: bytes\r\n"
                                     "Content-Length: 12\r\n\r\n"),
                            MockRead("Test Content")};

  net::SSLSocketDataProvider ssl_socket_data_provider(net::ASYNC, net::OK);
  ssl_socket_data_provider.ssl_info.cert =
      ImportCertFromFile(GetTestCertsDirectory(), "ok_cert.pem");
  socket_factory_.AddSSLSocketDataProvider(&ssl_socket_data_provider);
  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  {
    device_bound_sessions::SessionKey expected_key{
        SchemefulSite(GURL("https://example.com")),
        device_bound_sessions::Session::Id("test")};

    InSequence s;
    EXPECT_CALL(GetMockService(), ShouldDefer)
        .WillOnce(Return(device_bound_sessions::SessionService::DeferralParams(
            device_bound_sessions::Session::Id("test"))));
    EXPECT_CALL(GetMockService(), DeferRequestForRefresh)
        .WillOnce([expected_key](device_bound_sessions::DbscRequest request,
                                 Unused,
                                 device_bound_sessions::SessionServiceMock::
                                     RefreshCompleteCallback callback) {
          request.set_device_bound_session_usage(
              expected_key,
              net::device_bound_sessions::SessionUsage::kDeferred);
          std::move(callback).Run(
              device_bound_sessions::RefreshResult::kUnreachable);
        });
    EXPECT_CALL(GetMockService(), ShouldDefer)
        .WillOnce([expected_key](device_bound_sessions::DbscRequest request,
                                 Unused) {
          EXPECT_THAT(request.device_bound_session_deferrals(),
                      ElementsAre(Pair(
                          expected_key,
                          device_bound_sessions::RefreshResult::kUnreachable)));
          return std::nullopt;
        });
    EXPECT_CALL(GetMockService(), HandleResponseHeaders).Times(1);
  }

  request_->Start();
  delegate_.RunUntilComplete();
  EXPECT_THAT(delegate_.request_status(), IsOk());
}

TEST_F(URLRequestHttpJobWithMockSocketsDeviceBoundSessionServiceTest,
       DeferSuccessfulRefreshForWebSockets) {
  const MockWrite writes[] = {
      MockWrite("GET / HTTP/1.1\r\n"
                "Host: www.example.org\r\n"
                "Connection: Upgrade\r\n"
                "Pragma: no-cache\r\n"
                "Cache-Control: no-cache\r\n"
                "Upgrade: websocket\r\n"
                "Origin: http://origin.example.org\r\n"
                "Sec-WebSocket-Version: 13\r\n"
                "User-Agent: \r\n"
                "Accept-Encoding: gzip, deflate\r\n"
                "Accept-Language: en-us,fr\r\n"
                "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                "Sec-WebSocket-Extensions: permessage-deflate; "
                "client_max_window_bits\r\n\r\n")};

  const MockRead reads[] = {
      MockRead("HTTP/1.1 101 Switching Protocols\r\n"
               "Upgrade: websocket\r\n"
               "Connection: Upgrade\r\n"
               "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n\r\n"),
      MockRead(ASYNC, 0)};

  net::SSLSocketDataProvider ssl_socket_data_provider(net::ASYNC, net::OK);
  ssl_socket_data_provider.ssl_info.cert =
      ImportCertFromFile(GetTestCertsDirectory(), "ok_cert.pem");
  socket_factory_.AddSSLSocketDataProvider(&ssl_socket_data_provider);
  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  {
    device_bound_sessions::SessionKey expected_key{
        SchemefulSite(GURL("https://example.com")),
        device_bound_sessions::Session::Id("test")};

    InSequence s;
    EXPECT_CALL(GetMockService(), ShouldDefer)
        .WillOnce(Return(device_bound_sessions::SessionService::DeferralParams(
            device_bound_sessions::Session::Id("test"))));
    EXPECT_CALL(GetMockService(), DeferRequestForRefresh)
        .WillOnce([expected_key](device_bound_sessions::DbscRequest request,
                                 Unused,
                                 device_bound_sessions::SessionServiceMock::
                                     RefreshCompleteCallback callback) {
          request.set_device_bound_session_usage(
              expected_key,
              net::device_bound_sessions::SessionUsage::kDeferred);
          std::move(callback).Run(
              device_bound_sessions::RefreshResult::kUnreachable);
        });
    EXPECT_CALL(GetMockService(), ShouldDefer)
        .WillOnce([expected_key](device_bound_sessions::DbscRequest request,
                                 Unused) {
          EXPECT_THAT(request.device_bound_session_deferrals(),
                      ElementsAre(Pair(
                          expected_key,
                          device_bound_sessions::RefreshResult::kUnreachable)));
          return std::nullopt;
        });
    EXPECT_CALL(GetMockService(), HandleResponseHeaders).Times(1);
  }

  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("wss://www.example.com"), DEFAULT_PRIORITY, &delegate_,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle,
      /*is_for_websockets=*/true);
  request->set_device_bound_session_mode(net::DeviceBoundSessionMode::kAllowed);
  HttpRequestHeaders headers = WebSocketCommonTestHeaders();
  request->SetExtraRequestHeaders(headers);

  auto websocket_stream_create_helper =
      std::make_unique<TestWebSocketHandshakeStreamCreateHelper>();
  request->SetUserData(kWebSocketHandshakeUserDataKey,
                       std::move(websocket_stream_create_helper));

  request->Start();
  delegate_.RunUntilComplete();
  EXPECT_THAT(delegate_.request_status(), IsOk());
}

TEST_F(URLRequestHttpJobWithMockSocketsDeviceBoundSessionServiceTest,
       ShouldNotRespondWithoutDeviceBoundSessionHeader) {
  const MockWrite writes[] = {
      MockWrite("GET / HTTP/1.1\r\n"
                "Host: www.example.com\r\n"
                "Connection: keep-alive\r\n"
                "User-Agent: \r\n"
                "Accept-Encoding: gzip, deflate\r\n"
                "Accept-Language: en-us,fr\r\n\r\n")};

  const MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                                     "Accept-Ranges: bytes\r\n"
                                     "Content-Length: 12\r\n\r\n"),
                            MockRead("Test Content")};

  net::SSLSocketDataProvider ssl_socket_data_provider(net::ASYNC, net::OK);
  ssl_socket_data_provider.ssl_info.cert =
      ImportCertFromFile(GetTestCertsDirectory(), "ok_cert.pem");
  socket_factory_.AddSSLSocketDataProvider(&ssl_socket_data_provider);
  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  {
    InSequence s;
    EXPECT_CALL(GetMockService(), ShouldDefer).WillOnce(Return(std::nullopt));
    EXPECT_CALL(GetMockService(), RegisterBoundSession).Times(0);
    EXPECT_CALL(GetMockService(), HandleResponseHeaders)
        .WillOnce([](device_bound_sessions::DbscRequest& request,
                     HttpResponseHeaders* headers) {
          std::vector<device_bound_sessions::RegistrationFetcherParam> params =
              device_bound_sessions::RegistrationFetcherParam::CreateIfValid(
                  request.url(), headers,
                  /*restricted_sites=*/std::vector<SchemefulSite>());
          ASSERT_EQ(params.size(), 0u);
        });
  }
  request_->Start();
  delegate_.RunUntilComplete();
  EXPECT_THAT(delegate_.request_status(), IsOk());
}

TEST_F(URLRequestHttpJobWithMockSocketsDeviceBoundSessionServiceTest,
       ShouldProcessDeviceBoundSessionChallengeHeader) {
  const MockWrite writes[] = {
      MockWrite("GET / HTTP/1.1\r\n"
                "Host: www.example.com\r\n"
                "Connection: keep-alive\r\n"
                "User-Agent: \r\n"
                "Accept-Encoding: gzip, deflate\r\n"
                "Accept-Language: en-us,fr\r\n\r\n")};

  const MockRead reads[] = {
      MockRead("HTTP/1.1 200 OK\r\n"
               "Accept-Ranges: bytes\r\n"
               "Secure-Session-Challenge: "
               "\"session_identifier\";challenge=\"test\"\r\n"
               "Content-Length: 12\r\n\r\n"),
      MockRead("Test Content")};

  net::SSLSocketDataProvider ssl_socket_data_provider(net::ASYNC, net::OK);
  ssl_socket_data_provider.ssl_info.cert =
      ImportCertFromFile(GetTestCertsDirectory(), "ok_cert.pem");
  socket_factory_.AddSSLSocketDataProvider(&ssl_socket_data_provider);
  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  {
    InSequence s;
    EXPECT_CALL(GetMockService(), ShouldDefer).WillOnce(Return(std::nullopt));
    EXPECT_CALL(GetMockService(), HandleResponseHeaders)
        .WillOnce([](device_bound_sessions::DbscRequest& request,
                     HttpResponseHeaders* headers) {
          std::vector<device_bound_sessions::SessionChallengeParam>
              challenge_params =
                  device_bound_sessions::SessionChallengeParam::CreateIfValid(
                      request.url(), headers);
          ASSERT_EQ(challenge_params.size(), 1u);
        });
  }
  request_->Start();
  delegate_.RunUntilComplete();
  EXPECT_THAT(delegate_.request_status(), IsOk());
}

// Verifies that Secure-Session-Registration headers are ignored when the
// response is served over a connection with certificate errors.
TEST_F(URLRequestHttpJobWithMockSocketsDeviceBoundSessionServiceTest,
       RegistrationHeaderIgnoredOnCertError) {
  const MockWrite writes[] = {
      MockWrite("GET / HTTP/1.1\r\n"
                "Host: www.example.com\r\n"
                "Connection: keep-alive\r\n"
                "User-Agent: \r\n"
                "Accept-Encoding: gzip, deflate\r\n"
                "Accept-Language: en-us,fr\r\n\r\n")};

  const MockRead reads[] = {
      MockRead("HTTP/1.1 200 OK\r\n"
               "Accept-Ranges: bytes\r\n"
               "Secure-Session-Registration: (ES256);path=\"new\";"
               "challenge=\"test\"\r\n"
               "Content-Length: 12\r\n\r\n"),
      MockRead("Test Content")};

  net::SSLSocketDataProvider ssl_socket_data_provider(net::ASYNC, net::OK);
  ssl_socket_data_provider.ssl_info.cert =
      ImportCertFromFile(GetTestCertsDirectory(), "expired_cert.pem");
  // Set cert status error.
  ssl_socket_data_provider.ssl_info.cert_status = CERT_STATUS_DATE_INVALID;
  socket_factory_.AddSSLSocketDataProvider(&ssl_socket_data_provider);
  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  EXPECT_CALL(GetMockService(), ShouldDefer)
      .WillRepeatedly(Return(std::nullopt));

  // Verify that ProcessDeviceBoundSessionsHeader() did NOT invoke the
  // SessionService because of the certificate error.
  EXPECT_CALL(GetMockService(), HandleResponseHeaders).Times(0);

  request_->Start();
  delegate_.RunUntilComplete();
  EXPECT_THAT(delegate_.request_status(), IsOk());

  // Verify that the connection was flagged with a certificate error.
  EXPECT_TRUE(IsCertStatusError(request_->ssl_info().cert_status));
}

TEST_F(URLRequestHttpJobWithMockSocketsDeviceBoundSessionServiceTest,
       InScopeNavigationRequestDeferred) {
  base::HistogramTester histogram_tester;
  AddMockSuccessResponse();
  SetMainFrameNavigation();

  device_bound_sessions::SessionKey key{
      SchemefulSite(GURL("https://www.example.com")),
      device_bound_sessions::SessionKey::Id("session_id")};

  InSequence s;
  EXPECT_CALL(GetMockService(), ShouldDefer).WillOnce([](Unused, Unused) {
    return device_bound_sessions::SessionService::DeferralParams(
        device_bound_sessions::SessionKey::Id("session_id"));
  });
  EXPECT_CALL(GetMockService(), DeferRequestForRefresh)
      .WillOnce(
          [key](
              device_bound_sessions::DbscRequest request, Unused,
              device_bound_sessions::SessionServiceMock::RefreshCompleteCallback
                  callback) {
            request.set_device_bound_session_usage(
                key, device_bound_sessions::SessionUsage::kDeferred);
            std::move(callback).Run(
                device_bound_sessions::RefreshResult::kRefreshed);
          });
  EXPECT_CALL(GetMockService(), ShouldDefer).WillOnce([](Unused, Unused) {
    return std::nullopt;
  });
  EXPECT_CALL(GetMockService(), HandleResponseHeaders).Times(1);

  request_->Start();
  delegate_.RunUntilComplete();
  EXPECT_THAT(delegate_.request_status(), IsOk());

  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.InScopeRequestWasDeferred",
      /*sample=*/true,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.InScopeNavigationRequestWasDeferred",
      /*sample=*/true,
      /*expected_bucket_count=*/1);
}

TEST_F(URLRequestHttpJobWithMockSocketsDeviceBoundSessionServiceTest,
       InScopeNavigationRequestNotDeferred) {
  base::HistogramTester histogram_tester;
  AddMockSuccessResponse();
  SetMainFrameNavigation();

  device_bound_sessions::SessionKey key{
      SchemefulSite(GURL("https://www.example.com")),
      device_bound_sessions::SessionKey::Id("session_id")};

  EXPECT_CALL(GetMockService(), ShouldDefer)
      .WillOnce([key](device_bound_sessions::DbscRequest& request, Unused) {
        request.set_device_bound_session_usage(
            key,
            device_bound_sessions::SessionUsage::kInScopeRefreshNotYetNeeded);
        return std::nullopt;
      });
  EXPECT_CALL(GetMockService(), HandleResponseHeaders).Times(1);

  request_->Start();
  delegate_.RunUntilComplete();
  EXPECT_THAT(delegate_.request_status(), IsOk());

  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.InScopeRequestWasDeferred",
      /*sample=*/false,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.InScopeNavigationRequestWasDeferred",
      /*sample=*/false,
      /*expected_bucket_count=*/1);
}

constexpr char kGenerateKeyHeaderValue[] =
    R"((ES256); target_origin="https://example.com"; )"
    R"(provider_session_id="session1"; challenge="chal1")";

// Answers a request without Secure-Session-KeyBinding with a `status` response
// that asks for a key, carries `extra_headers` and has the body "Needs key". A
// 401 also carries a Basic auth challenge, which the key must take precedence
// over. Answers a request with the key binding with a 200 that echoes it as the
// body.
std::unique_ptr<test_server::HttpResponse> HandleGenerateKeyRequest(
    HttpStatusCode status,
    const base::StringPairs& extra_headers,
    const test_server::HttpRequest& request) {
  auto response = std::make_unique<test_server::BasicHttpResponse>();
  const std::string* key_binding =
      base::FindOrNull(request.headers, "Secure-Session-KeyBinding");
  if (!key_binding) {
    response->set_code(status);
    response->AddCustomHeader("Secure-Session-GenerateKey",
                              kGenerateKeyHeaderValue);
    if (status == HTTP_UNAUTHORIZED) {
      response->AddCustomHeader("WWW-Authenticate", "Basic realm=\"test\"");
    }
    for (const auto& [name, value] : extra_headers) {
      response->AddCustomHeader(name, value);
    }
    response->set_content("Needs key");
    return response;
  }
  response->set_code(HTTP_OK);
  response->set_content(*key_binding);
  return response;
}

using KeyBindingCallback =
    device_bound_sessions::SessionService::KeyBindingCallback;

// Expects one `HandleGenerateKeyHeader()` call on `service`, which accepts the
// header and posts `result` to the callback. Like the real service, it never
// replies before returning.
void ExpectGenerateKey(
    device_bound_sessions::SessionServiceMock& service,
    device_bound_sessions::SessionErrorOr<std::string> result) {
  EXPECT_CALL(service, HandleGenerateKeyHeader)
      .WillOnce([result = std::move(result)](
                    device_bound_sessions::DbscRequest& request,
                    const HttpResponseHeaders& headers,
                    KeyBindingCallback callback) mutable {
        EXPECT_TRUE(headers.HasHeader("Secure-Session-GenerateKey"));
        base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, base::BindOnce(std::move(callback), std::move(result)));
        return true;
      });
}

// Expects one `HandleGenerateKeyHeader()` call on `service`, which accepts the
// header and hands its callback to `held`, so the test decides when to reply.
void HoldGenerateKey(device_bound_sessions::SessionServiceMock& service,
                     base::test::TestFuture<KeyBindingCallback>& held) {
  EXPECT_CALL(service, HandleGenerateKeyHeader)
      .WillOnce([&held](device_bound_sessions::DbscRequest& request,
                        const HttpResponseHeaders& headers,
                        KeyBindingCallback callback) {
        EXPECT_TRUE(headers.HasHeader("Secure-Session-GenerateKey"));
        held.SetValue(std::move(callback));
        return true;
      });
}

class URLRequestHttpJobGenerateKeyTest : public TestWithTaskEnvironment {
 protected:
  URLRequestHttpJobGenerateKeyTest() {
    auto context_builder = CreateTestURLRequestContextBuilder();
    context_builder->set_device_bound_session_service(
        std::make_unique<
            NiceMock<device_bound_sessions::SessionServiceMock>>());
    context_ = context_builder->Build();
    https_test_.RegisterRequestMonitor(base::BindLambdaForTesting(
        [this](const test_server::HttpRequest& request) {
          base::AutoLock lock(requests_lock_);
          seen_requests_.push_back(request);
        }));
  }

  // Starts the server with `HandleGenerateKeyRequest()` as its handler.
  void StartServer(HttpStatusCode status,
                   base::StringPairs extra_headers = {}) {
    https_test_.RegisterRequestHandler(base::BindRepeating(
        &HandleGenerateKeyRequest, status, std::move(extra_headers)));
    ASSERT_TRUE(https_test_.Start());
  }

  // Expects that `request` logged a DBSC_GENERATE_KEY event whose END phase
  // reports `expected_restart`.
  void ExpectGenerateKeyNetLog(const URLRequest& request,
                               bool expected_restart) {
    std::vector<NetLogEntry> entries =
        net_log_observer_.GetEntriesForSource(request.net_log().source());
    size_t pos = ExpectLogContainsSomewhere(entries, 0,
                                            NetLogEventType::DBSC_GENERATE_KEY,
                                            NetLogEventPhase::BEGIN);
    pos = ExpectLogContainsSomewhereAfter(entries, pos + 1,
                                          NetLogEventType::DBSC_GENERATE_KEY,
                                          NetLogEventPhase::END);
    ASSERT_LT(pos, entries.size());
    EXPECT_EQ(GetBooleanValueFromParams(entries[pos], "restart"),
              expected_restart);
  }

  // Returns the requests the server has received so far, in order.
  std::vector<test_server::HttpRequest> GetSeenRequests() {
    base::AutoLock lock(requests_lock_);
    return seen_requests_;
  }

  // Creates a first-party request to the server that may use DBSC.
  std::unique_ptr<URLRequest> CreateRequest() {
    const GURL url = https_test_.GetURL("/test");
    std::unique_ptr<URLRequest> request = context_->CreateRequest(
        url, DEFAULT_PRIORITY, &delegate_, TRAFFIC_ANNOTATION_FOR_TESTS,
        net::handles::kInvalidNetworkHandle);
    request->set_site_for_cookies(SiteForCookies::FromUrl(url));
    request->set_device_bound_session_mode(
        net::DeviceBoundSessionMode::kAllowed);
    return request;
  }

  // Runs `request` to completion and expects it to succeed with
  // `expected_body`.
  void RunRequest(URLRequest& request, std::string_view expected_body) {
    request.Start();
    delegate_.RunUntilComplete();
    EXPECT_THAT(delegate_.request_status(), IsOk());
    EXPECT_EQ(delegate_.data_received(), expected_body);
  }

  // Same, for a new request from `CreateRequest()`.
  std::unique_ptr<URLRequest> RunRequest(std::string_view expected_body) {
    std::unique_ptr<URLRequest> request = CreateRequest();
    RunRequest(*request, expected_body);
    return request;
  }

  device_bound_sessions::SessionServiceMock& mock_service() {
    return *static_cast<device_bound_sessions::SessionServiceMock*>(
        context_->device_bound_session_service());
  }

  // The request monitor writes to these on the IO thread of `https_test_`.
  // They are declared before it, so that they outlive that thread.
  base::Lock requests_lock_;
  std::vector<test_server::HttpRequest> seen_requests_
      GUARDED_BY(requests_lock_);

  EmbeddedTestServer https_test_{EmbeddedTestServer::TYPE_HTTPS};
  std::unique_ptr<URLRequestContext> context_;
  RecordingNetLogObserver net_log_observer_;
  TestDelegate delegate_;
};

// The job holds a 401 that asks for a key. Once the service returns a key
// binding, it sends the request again with Secure-Session-KeyBinding, and only
// the second response reaches the `URLRequest`.
TEST_F(URLRequestHttpJobGenerateKeyTest, RestartsWithKeyBinding) {
  StartServer(HTTP_UNAUTHORIZED);
  ExpectGenerateKey(mock_service(), "mock_binding_statement");
  // DBSC response headers are processed for the final response only, not for
  // the dropped 401.
  EXPECT_CALL(mock_service(), HandleResponseHeaders).Times(1);

  // The server's 200 echoes the key binding.
  std::unique_ptr<URLRequest> request = RunRequest("mock_binding_statement");
  ASSERT_TRUE(request->response_headers());
  EXPECT_EQ(request->response_headers()->response_code(), HTTP_OK);

  std::vector<test_server::HttpRequest> requests = GetSeenRequests();
  ASSERT_THAT(requests, SizeIs(2));
  EXPECT_FALSE(requests[0].headers.contains("Secure-Session-KeyBinding"));
  EXPECT_THAT(requests[1].headers, Contains(Pair("Secure-Session-KeyBinding",
                                                 "mock_binding_statement")));
  // The key restart comes before the 401's Basic auth challenge, so the
  // delegate is never asked for credentials.
  EXPECT_FALSE(delegate_.auth_required_called());
  ExpectGenerateKeyNetLog(*request, /*expected_restart=*/true);
}

// A server that asks for a key again on the restarted request gets its second
// 401 delivered. The job restarts at most once, so it can't loop.
TEST_F(URLRequestHttpJobGenerateKeyTest, RestartsOnlyOnce) {
  // Unlike `HandleGenerateKeyRequest()`, this server never accepts the key: it
  // answers every request with a 401 asking for one. The body echoes the key
  // binding, if any.
  https_test_.RegisterRequestHandler(
      base::BindRepeating([](const test_server::HttpRequest& request)
                              -> std::unique_ptr<test_server::HttpResponse> {
        auto response = std::make_unique<test_server::BasicHttpResponse>();
        response->set_code(HTTP_UNAUTHORIZED);
        response->AddCustomHeader("Secure-Session-GenerateKey",
                                  kGenerateKeyHeaderValue);
        const std::string* key_binding =
            base::FindOrNull(request.headers, "Secure-Session-KeyBinding");
        response->set_content(key_binding ? *key_binding : "Needs key");
        return response;
      }));
  ASSERT_TRUE(https_test_.Start());

  // Expects one call, so the test fails if the job asks the service again.
  ExpectGenerateKey(mock_service(), "mock_binding_statement");

  std::unique_ptr<URLRequest> request = RunRequest("mock_binding_statement");
  ASSERT_TRUE(request->response_headers());
  EXPECT_EQ(request->response_headers()->response_code(), HTTP_UNAUTHORIZED);
  EXPECT_THAT(GetSeenRequests(), SizeIs(2));
}

// The restart sends the same method and body again. The new transaction reads
// the upload stream again from the start.
TEST_F(URLRequestHttpJobGenerateKeyTest, RestartResendsPostBody) {
  StartServer(HTTP_UNAUTHORIZED);
  ExpectGenerateKey(mock_service(), "mock_binding_statement");

  std::unique_ptr<URLRequest> request = CreateRequest();
  request->set_method("POST");
  request->set_upload(ElementsUploadDataStream::CreateWithReader(
      std::make_unique<UploadBytesElementReader>(
          base::byte_span_from_cstring("test_post_body"))));
  RunRequest(*request, "mock_binding_statement");

  std::vector<test_server::HttpRequest> requests = GetSeenRequests();
  ASSERT_THAT(requests, SizeIs(2));
  EXPECT_EQ(requests[0].method, test_server::METHOD_POST);
  EXPECT_EQ(requests[0].content, "test_post_body");
  EXPECT_EQ(requests[1].method, test_server::METHOD_POST);
  EXPECT_EQ(requests[1].content, "test_post_body");
}

// A chunked body that can be read again is sent again too. Only a body with a
// null source can't be, see `SkippedForUnrewindableUploadStream`.
TEST_F(URLRequestHttpJobGenerateKeyTest, RestartResendsRewindableChunkedBody) {
  StartServer(HTTP_UNAUTHORIZED);
  ExpectGenerateKey(mock_service(), "mock_binding_statement");

  std::unique_ptr<URLRequest> request = CreateRequest();
  request->set_method("POST");
  auto upload_stream = std::make_unique<ChunkedUploadDataStream>(
      /*identifier=*/0, /*has_null_source=*/false);
  upload_stream->AppendData(base::byte_span_from_cstring("chunked_body"),
                            /*is_done=*/true);
  request->set_upload(std::move(upload_stream));
  RunRequest(*request, "mock_binding_statement");

  std::vector<test_server::HttpRequest> requests = GetSeenRequests();
  ASSERT_THAT(requests, SizeIs(2));
  EXPECT_EQ(requests[0].content, "chunked_body");
  EXPECT_EQ(requests[1].content, "chunked_body");
}

// A body with a null source can't be sent twice, so the job doesn't ask for a
// key, and no signing quota is charged. The 401 is delivered as usual.
TEST_F(URLRequestHttpJobGenerateKeyTest, SkippedForUnrewindableUploadStream) {
  StartServer(HTTP_UNAUTHORIZED);
  EXPECT_CALL(mock_service(), HandleGenerateKeyHeader).Times(0);

  std::unique_ptr<URLRequest> request = CreateRequest();
  request->set_method("POST");
  // Stands in for a fetch() ReadableStream body. The job goes by the flag
  // alone, even though this data is in memory.
  auto upload_stream = std::make_unique<ChunkedUploadDataStream>(
      /*identifier=*/0, /*has_null_source=*/true);
  upload_stream->AppendData(base::byte_span_from_cstring("streaming_body"),
                            /*is_done=*/true);
  request->set_upload(std::move(upload_stream));
  RunRequest(*request, "Needs key");
  EXPECT_THAT(GetSeenRequests(), SizeIs(1));
}

// If the service refuses the header, the job delivers the 401 right away.
TEST_F(URLRequestHttpJobGenerateKeyTest, DeliversResponseWhenServiceRefuses) {
  StartServer(HTTP_UNAUTHORIZED);
  EXPECT_CALL(mock_service(), HandleGenerateKeyHeader).WillOnce(Return(false));
  EXPECT_CALL(mock_service(), HandleResponseHeaders).Times(1);

  std::unique_ptr<URLRequest> request = RunRequest("Needs key");
  ASSERT_TRUE(request->response_headers());
  EXPECT_EQ(request->response_headers()->response_code(), HTTP_UNAUTHORIZED);
  EXPECT_THAT(GetSeenRequests(), SizeIs(1));
}

// If key generation fails after the service took the header, the job delivers
// the 401 it was holding, with the usual DBSC header processing.
TEST_F(URLRequestHttpJobGenerateKeyTest, FailureDeliversOriginalResponse) {
  StartServer(HTTP_UNAUTHORIZED);
  ExpectGenerateKey(
      mock_service(),
      base::unexpected(
          device_bound_sessions::SessionError::kSigningKeyGenerationError));
  EXPECT_CALL(mock_service(), HandleResponseHeaders).Times(1);

  std::unique_ptr<URLRequest> request = RunRequest("Needs key");
  ASSERT_TRUE(request->response_headers());
  EXPECT_EQ(request->response_headers()->response_code(), HTTP_UNAUTHORIZED);
  EXPECT_THAT(GetSeenRequests(), SizeIs(1));
  ExpectGenerateKeyNetLog(*request, /*expected_restart=*/false);
}

// The dropped 401's cookies are stored before the job waits, so the restarted
// request sends them, as after an auth restart.
TEST_F(URLRequestHttpJobGenerateKeyTest,
       RestartSendsCookiesFromDroppedResponse) {
  // Only the 401 sets the cookie.
  StartServer(HTTP_UNAUTHORIZED,
              {{"Set-Cookie", "test_cookie=val; Secure; Path=/"}});
  ExpectGenerateKey(mock_service(), "mock_binding_statement");

  std::unique_ptr<URLRequest> request = RunRequest("mock_binding_statement");
  // The request reports only the 200's Set-Cookie results, and the 200 sets no
  // cookies.
  EXPECT_THAT(request->maybe_stored_cookies(), IsEmpty());

  std::vector<test_server::HttpRequest> requests = GetSeenRequests();
  ASSERT_THAT(requests, SizeIs(2));
  EXPECT_FALSE(requests[0].headers.contains("Cookie"));
  EXPECT_THAT(requests[1].headers, Contains(Pair("Cookie", "test_cookie=val")));
}

// Cancelling the request while the job waits for a key cancels the callback and
// ends the NetLog event. Running the callback after the request is gone does
// nothing.
TEST_F(URLRequestHttpJobGenerateKeyTest,
       CancelAndDestroyRequestWhileWaitingForKey) {
  StartServer(HTTP_UNAUTHORIZED);

  base::test::TestFuture<KeyBindingCallback> callback_future;
  HoldGenerateKey(mock_service(), callback_future);

  std::unique_ptr<URLRequest> request = CreateRequest();
  request->Start();
  // Runs until the job holds the 401 and waits for a key.
  KeyBindingCallback callback = callback_future.Take();

  request->Cancel();
  EXPECT_TRUE(callback.IsCancelled());
  ExpectGenerateKeyNetLog(*request, /*expected_restart=*/false);
  request.reset();
  std::move(callback).Run("mock_binding_statement");
}

// Only a 401 can ask for a key. The job delivers other responses that carry
// Secure-Session-GenerateKey without asking the service.
TEST_F(URLRequestHttpJobGenerateKeyTest, SkippedUnlessUnauthorized) {
  // A 200 with Secure-Session-GenerateKey and the body "Needs key".
  StartServer(HTTP_OK);
  EXPECT_CALL(mock_service(), HandleGenerateKeyHeader).Times(0);

  RunRequest("Needs key");
  EXPECT_THAT(GetSeenRequests(), SizeIs(1));
}

// DBSC headers are ignored on connections with certificate errors, even if the
// request proceeds despite the error.
TEST_F(URLRequestHttpJobGenerateKeyTest, SkippedOnCertError) {
  https_test_.SetSSLConfig(EmbeddedTestServer::CERT_EXPIRED);
  StartServer(HTTP_UNAUTHORIZED);
  // Proceed despite the expired certificate, as if the user clicked through
  // the warning.
  delegate_.set_allow_certificate_errors(true);
  EXPECT_CALL(mock_service(), HandleGenerateKeyHeader).Times(0);

  std::unique_ptr<URLRequest> request = RunRequest("Needs key");
  EXPECT_TRUE(IsCertStatusError(request->ssl_info().cert_status));
}

// The restarted request bypasses the HTTP cache. On the wire, LOAD_BYPASS_CACHE
// shows as the no-cache headers that `HttpNetworkTransaction` adds for it.
TEST_F(URLRequestHttpJobGenerateKeyTest, RestartBypassesCache) {
  StartServer(HTTP_UNAUTHORIZED);
  ExpectGenerateKey(mock_service(), "mock_binding_statement");

  RunRequest("mock_binding_statement");

  std::vector<test_server::HttpRequest> requests = GetSeenRequests();
  ASSERT_THAT(requests, SizeIs(2));
  EXPECT_FALSE(requests[0].headers.contains("Cache-Control"));
  EXPECT_FALSE(requests[0].headers.contains("Pragma"));
  EXPECT_THAT(requests[1].headers, Contains(Pair("Cache-Control", "no-cache")));
  EXPECT_THAT(requests[1].headers, Contains(Pair("Pragma", "no-cache")));
}

// The key binding, the cache bypass and the restart-once guard all belong to
// the job, so they end with the first hop. The redirect target gets neither
// header, and its own 401 asking for a key goes to the service again.
TEST_F(URLRequestHttpJobGenerateKeyTest, KeyBindingNotSentAfterRedirect) {
  https_test_.RegisterRequestHandler(
      base::BindRepeating([](const test_server::HttpRequest& request)
                              -> std::unique_ptr<test_server::HttpResponse> {
        auto response = std::make_unique<test_server::BasicHttpResponse>();
        if (request.relative_url != "/redirected") {
          if (!request.headers.contains("Secure-Session-KeyBinding")) {
            // 1. The first request gets a 401 asking for a key.
            response->set_code(HTTP_UNAUTHORIZED);
            response->AddCustomHeader("Secure-Session-GenerateKey",
                                      kGenerateKeyHeaderValue);
            return response;
          }
          // 2. The restarted request, with the key binding, is redirected.
          response->set_code(HTTP_FOUND);
          response->AddCustomHeader("Location", "/redirected");
          return response;
        }
        // 3. The redirect target asks for a key too.
        response->set_code(HTTP_UNAUTHORIZED);
        response->AddCustomHeader("Secure-Session-GenerateKey",
                                  kGenerateKeyHeaderValue);
        response->set_content("redirected_body");
        return response;
      }));
  ASSERT_TRUE(https_test_.Start());

  {
    InSequence s;
    // The service returns a key for the first request.
    ExpectGenerateKey(mock_service(), "mock_binding_statement");
    // The redirect target's job asks again. Refusing delivers its 401.
    EXPECT_CALL(mock_service(), HandleGenerateKeyHeader)
        .WillOnce(Return(false));
  }
  // For the 302 and the redirect target's 401, but not the dropped 401.
  EXPECT_CALL(mock_service(), HandleResponseHeaders).Times(2);

  RunRequest("redirected_body");
  EXPECT_EQ(delegate_.received_redirect_count(), 1);

  std::vector<test_server::HttpRequest> requests = GetSeenRequests();
  ASSERT_THAT(requests, SizeIs(3));
  EXPECT_EQ(requests[2].relative_url, "/redirected");
  EXPECT_FALSE(requests[2].headers.contains("Secure-Session-KeyBinding"));
  EXPECT_FALSE(requests[2].headers.contains("Cache-Control"));
  EXPECT_FALSE(requests[2].headers.contains("Pragma"));
}

// The restarted request counts its own deferrals for session refreshes. Each
// transaction start records how often it was deferred, and only a deferred
// start records the time it waited.
TEST_F(URLRequestHttpJobGenerateKeyTest, RestartCountsDeferralsSeparately) {
  StartServer(HTTP_UNAUTHORIZED);
  base::HistogramTester histograms;

  // The first transaction is deferred once, for a refresh that ends right away.
  EXPECT_CALL(mock_service(), ShouldDefer)
      .WillOnce(Return(device_bound_sessions::SessionService::DeferralParams()))
      .WillRepeatedly(Return(std::nullopt));
  EXPECT_CALL(mock_service(), DeferRequestForRefresh)
      .WillOnce(base::test::RunOnceCallback<2>(
          device_bound_sessions::RefreshResult::kRefreshed));
  ExpectGenerateKey(mock_service(), "mock_binding_statement");

  RunRequest("mock_binding_statement");

  // One deferral before the first transaction, none before the restart.
  EXPECT_THAT(
      histograms.GetAllSamples("Net.DeviceBoundSessions.RequestDeferralCount"),
      base::BucketsAre(base::Bucket(1, 1), base::Bucket(0, 1)));
  histograms.ExpectTotalCount(
      "Net.DeviceBoundSessions.TotalRequestDeferredDuration", 1);
}

// When the job restarts, the request stops reporting the dropped response's
// proxy chain until the new transaction has a response, as after
// `URLRequest::PrepareToRestart()`.
TEST_F(URLRequestHttpJobGenerateKeyTest, RestartClearsProxyChain) {
  StartServer(HTTP_UNAUTHORIZED);

  base::test::TestFuture<KeyBindingCallback> callback_future;
  HoldGenerateKey(mock_service(), callback_future);

  std::unique_ptr<URLRequest> request = CreateRequest();
  request->Start();
  // Runs until the job holds the 401 and waits for a key.
  KeyBindingCallback callback = callback_future.Take();
  ASSERT_EQ(request->proxy_chain(), ProxyChain::Direct());

  // Restarts the job right away.
  std::move(callback).Run("mock_binding_statement");
  EXPECT_FALSE(request->proxy_chain().IsValid());

  delegate_.RunUntilComplete();
  EXPECT_THAT(delegate_.request_status(), IsOk());
  EXPECT_EQ(request->proxy_chain(), ProxyChain::Direct());
}

// A 401 that asks for a key. It has no body, so the restarted request can reuse
// its connection. The mock service doesn't parse the header value.
constexpr std::string_view kGenerateKeyMockRead =
    "HTTP/1.1 401 Unauthorized\r\n"
    "Secure-Session-GenerateKey: (ES256)\r\n"
    "Content-Length: 0\r\n\r\n";

// `kSimpleGetMockWrite` sent again with the cache bypass and the key binding.
constexpr std::string_view kKeyBindingRestartMockWrite =
    "GET / HTTP/1.1\r\n"
    "Host: www.example.com\r\n"
    "Connection: keep-alive\r\n"
    "Pragma: no-cache\r\n"
    "Cache-Control: no-cache\r\n"
    "User-Agent: \r\n"
    "Accept-Encoding: gzip, deflate\r\n"
    "Accept-Language: en-us,fr\r\n"
    "Secure-Session-KeyBinding: mock_binding_statement\r\n\r\n";

// Mock sockets give exact byte counts, and mock time exact durations.
class URLRequestHttpJobGenerateKeyMockSocketsTest
    : public URLRequestHttpJobWithMockSocketsDeviceBoundSessionServiceTest {
 protected:
  URLRequestHttpJobGenerateKeyMockSocketsTest()
      : URLRequestHttpJobWithMockSocketsDeviceBoundSessionServiceTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  // Adds one connection. It answers the first request with
  // `kGenerateKeyMockRead`, and the restarted request with a 200 and the body
  // "Test Content".
  const MockSocketData& AddKeyBindingRestartResponses() {
    auto data = std::make_unique<MockSocketData>();
    data->ssl_data = std::make_unique<SSLSocketDataProvider>(ASYNC, OK);
    data->ssl_data->ssl_info.cert =
        ImportCertFromFile(GetTestCertsDirectory(), "ok_cert.pem");
    socket_factory_.AddSSLSocketDataProvider(data->ssl_data.get());
    data->writes = {MockWrite(kSimpleGetMockWrite),
                    MockWrite(kKeyBindingRestartMockWrite)};
    data->reads = {MockRead(kGenerateKeyMockRead),
                   MockRead("HTTP/1.1 200 OK\r\n"
                            "Content-Length: 12\r\n\r\n"),
                   MockRead("Test Content")};
    data->socket_data =
        std::make_unique<StaticSocketDataProvider>(data->reads, data->writes);
    socket_factory_.AddSocketDataProvider(data->socket_data.get());
    return *mock_socket_data_.emplace_back(std::move(data));
  }
};

// The restart stays inside the job, so unlike after a redirect, the job's byte
// counts include the dropped 401 and both requests.
TEST_F(URLRequestHttpJobGenerateKeyMockSocketsTest,
       ByteCountsIncludeDroppedResponse) {
  const MockSocketData& socket_data = AddKeyBindingRestartResponses();
  EXPECT_CALL(GetMockService(), ShouldDefer)
      .Times(2)
      .WillRepeatedly(Return(std::nullopt));
  ExpectGenerateKey(GetMockService(), "mock_binding_statement");
  EXPECT_CALL(GetMockService(), HandleResponseHeaders).Times(1);

  request_->Start();
  delegate_.RunUntilComplete();
  EXPECT_THAT(delegate_.request_status(), IsOk());

  EXPECT_EQ(request_->GetTotalSentBytes(),
            CountWriteByteSize(socket_data.writes));
  EXPECT_EQ(request_->GetTotalReceivedBytes(),
            CountReadByteSize(socket_data.reads));
}

// Net.HttpJob.TotalTime starts with the first transaction, so it includes the
// wait for the key.
TEST_F(URLRequestHttpJobGenerateKeyMockSocketsTest,
       TotalTimeIncludesKeyGeneration) {
  AddKeyBindingRestartResponses();

  base::test::TestFuture<KeyBindingCallback> callback_future;
  EXPECT_CALL(GetMockService(), ShouldDefer)
      .Times(2)
      .WillRepeatedly(Return(std::nullopt));
  HoldGenerateKey(GetMockService(), callback_future);
  EXPECT_CALL(GetMockService(), HandleResponseHeaders).Times(1);

  base::HistogramTester histograms;
  request_->Start();
  KeyBindingCallback callback = callback_future.Take();
  // Generating the key takes one second. The mock sockets take no time.
  AdvanceClock(base::Seconds(1));
  std::move(callback).Run("mock_binding_statement");
  delegate_.RunUntilComplete();
  EXPECT_THAT(delegate_.request_status(), IsOk());
  EXPECT_EQ(delegate_.data_received(), "Test Content");

  histograms.ExpectUniqueTimeSample("Net.HttpJob.TotalTime", base::Seconds(1),
                                    1);
}

// A WebSocket handshake is not sent again with a key, so the job delivers its
// 401 without asking the service.
TEST_F(URLRequestHttpJobGenerateKeyMockSocketsTest,
       SkippedForWebSocketHandshake) {
  const MockWrite writes[] = {
      MockWrite("GET / HTTP/1.1\r\n"
                "Host: www.example.org\r\n"
                "Connection: Upgrade\r\n"
                "Pragma: no-cache\r\n"
                "Cache-Control: no-cache\r\n"
                "Upgrade: websocket\r\n"
                "Origin: http://origin.example.org\r\n"
                "Sec-WebSocket-Version: 13\r\n"
                "User-Agent: \r\n"
                "Accept-Encoding: gzip, deflate\r\n"
                "Accept-Language: en-us,fr\r\n"
                "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                "Sec-WebSocket-Extensions: permessage-deflate; "
                "client_max_window_bits\r\n\r\n")};
  const MockRead reads[] = {MockRead(kGenerateKeyMockRead)};

  SSLSocketDataProvider ssl_socket_data_provider(ASYNC, OK);
  ssl_socket_data_provider.ssl_info.cert =
      ImportCertFromFile(GetTestCertsDirectory(), "ok_cert.pem");
  socket_factory_.AddSSLSocketDataProvider(&ssl_socket_data_provider);
  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  EXPECT_CALL(GetMockService(), ShouldDefer).WillOnce(Return(std::nullopt));
  EXPECT_CALL(GetMockService(), HandleGenerateKeyHeader).Times(0);
  EXPECT_CALL(GetMockService(), HandleResponseHeaders).Times(1);

  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("wss://www.example.com"), DEFAULT_PRIORITY, &delegate_,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle,
      /*is_for_websockets=*/true);
  request->set_device_bound_session_mode(net::DeviceBoundSessionMode::kAllowed);
  request->SetExtraRequestHeaders(WebSocketCommonTestHeaders());
  request->SetUserData(
      kWebSocketHandshakeUserDataKey,
      std::make_unique<TestWebSocketHandshakeStreamCreateHelper>());

  request->Start();
  delegate_.RunUntilComplete();
  EXPECT_THAT(delegate_.request_status(), IsOk());
  ASSERT_TRUE(request->response_headers());
  EXPECT_EQ(request->response_headers()->response_code(), HTTP_UNAUTHORIZED);
}

#endif  // BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)

namespace {
std::unique_ptr<test_server::HttpResponse> HandleRequest(
    const std::string_view& content,
    const test_server::HttpRequest& request) {
  auto response = std::make_unique<test_server::BasicHttpResponse>();
  response->set_content(content);
  return std::move(response);
}
}  // namespace

// This test checks that if an HTTP connection was made for a request that has
// the should_bypass_hsts flag set to true, subsequent calls to the exact same
// URL WITHOUT should_bypass_hsts=true will be upgraded to HTTPS early
// enough in the process such that the HTTP socket connection is not re-used,
// and the request does not have a hit in the cache.
TEST_F(URLRequestHttpJobTest, ShouldBypassHSTSResponseAndConnectionNotReused) {
  constexpr std::string_view kSecureContent = "Secure: Okay Content";
  constexpr std::string_view kInsecureContent = "Insecure: Bad Content";

  auto context_builder = CreateTestURLRequestContextBuilder();
  auto context = context_builder->Build();

  // The host of all EmbeddedTestServer URLs is 127.0.0.1.
  context->transport_security_state()->AddHSTS(
      "127.0.0.1", base::Time::Now() + base::Seconds(30), true);
  // Setting `is_top_level_nav` true prevents the upgrade from being blocked by
  // kHstsTopLevelNavigationsOnly.
  ASSERT_TRUE(context->transport_security_state()->ShouldUpgradeToSSL(
      "127.0.0.1", /*is_top_level_nav=*/true));

  GURL::Replacements replace_scheme;
  replace_scheme.SetSchemeStr("https");
  GURL insecure_url;
  GURL secure_url;

  int common_port = 0;

  // Create an HTTP request that is not upgraded to the should_bypass_hsts flag,
  // and ensure that the response is stored in the cache.
  {
    EmbeddedTestServer http_server(EmbeddedTestServer::TYPE_HTTP);
    http_server.AddDefaultHandlers(base::FilePath());
    http_server.RegisterRequestHandler(
        base::BindRepeating(&HandleRequest, kInsecureContent));
    ASSERT_TRUE(http_server.Start());
    common_port = http_server.port();

    insecure_url = http_server.base_url();
    ASSERT_TRUE(insecure_url.SchemeIs("http"));
    secure_url = insecure_url.ReplaceComponents(replace_scheme);
    ASSERT_TRUE(secure_url.SchemeIs("https"));

    net_log_observer_.Clear();
    TestDelegate delegate;
    std::unique_ptr<URLRequest> req(context->CreateRequest(
        insecure_url, DEFAULT_PRIORITY, &delegate, TRAFFIC_ANNOTATION_FOR_TESTS,
        net::handles::kInvalidNetworkHandle));
    req->SetLoadFlags(net::LOAD_SHOULD_BYPASS_HSTS);
    req->set_disallow_credentials();
    req->Start();
    delegate.RunUntilComplete();
    EXPECT_EQ(kInsecureContent, delegate.data_received());
    // There should be 2 cache event entries, one for beginning the read and one
    // for finishing the read.
    EXPECT_EQ(2u, net_log_observer_
                      .GetEntriesWithType(
                          net::NetLogEventType::HTTP_CACHE_ADD_TO_ENTRY)
                      .size());
    ASSERT_TRUE(http_server.ShutdownAndWaitUntilComplete());
  }
  // Test that a request with the same URL will be upgraded as long as
  // should_bypass_hsts flag is not set, and doesn't have an cache hit or
  // re-use an existing socket connection.
  {
    EmbeddedTestServer https_server(EmbeddedTestServer::TYPE_HTTPS);
    https_server.AddDefaultHandlers(base::FilePath());
    https_server.RegisterRequestHandler(
        base::BindRepeating(&HandleRequest, kSecureContent));
    ASSERT_TRUE(https_server.Start(common_port));

    TestDelegate delegate;
    std::unique_ptr<URLRequest> req(context->CreateRequest(
        insecure_url, DEFAULT_PRIORITY, &delegate, TRAFFIC_ANNOTATION_FOR_TESTS,
        net::handles::kInvalidNetworkHandle));
    req->set_disallow_credentials();
    url::Origin insecure_origin = url::Origin::Create(insecure_url);
    req->set_isolation_info(IsolationInfo::Create(
        IsolationInfo::RequestType::kMainFrame, insecure_origin,
        insecure_origin, SiteForCookies::FromOrigin(insecure_origin)));
    req->Start();
    delegate.RunUntilRedirect();
    // Ensure that the new URL has an upgraded protocol. This ensures that when
    // the redirect request continues, the HTTP socket connection from before
    // will not be re-used, given that "protocol" is one of the fields used to
    // create a socket connection. Documentation here:
    // https://chromium.googlesource.com/chromium/src/+/HEAD/net/docs/life-of-a-url-request.md
    // under "Socket Pools" section.
    EXPECT_EQ(delegate.redirect_info().new_url, secure_url);
    EXPECT_TRUE(delegate.redirect_info().new_url.SchemeIs("https"));
    EXPECT_THAT(delegate.request_status(), net::ERR_IO_PENDING);

    req->FollowDeferredRedirect(std::nullopt /* removed_headers */,
                                std::nullopt /* modified_headers */);
    delegate.RunUntilComplete();
    EXPECT_EQ(kSecureContent, delegate.data_received());
    EXPECT_FALSE(req->was_cached());
    ASSERT_TRUE(https_server.ShutdownAndWaitUntilComplete());
  }
}

TEST_F(URLRequestHttpJobTest, HSTSInternalRedirectCallback) {
  EmbeddedTestServer https_test(EmbeddedTestServer::TYPE_HTTPS);
  https_test.AddDefaultHandlers(base::FilePath());
  ASSERT_TRUE(https_test.Start());

  auto context = CreateTestURLRequestContextBuilder()->Build();
  context->transport_security_state()->AddHSTS(
      "127.0.0.1", base::Time::Now() + base::Seconds(10), true);
  // Setting `is_top_level_nav` true prevents the upgrade from being blocked by
  // kHstsTopLevelNavigationsOnly.
  ASSERT_TRUE(context->transport_security_state()->ShouldUpgradeToSSL(
      "127.0.0.1", /*is_top_level_nav=*/true));

  GURL::Replacements replace_scheme;
  replace_scheme.SetSchemeStr("http");

  {
    GURL url(
        https_test.GetURL("/echoheader").ReplaceComponents(replace_scheme));
    url::Origin origin = url::Origin::Create(url);
    TestDelegate delegate;
    HttpRequestHeaders extra_headers;
    extra_headers.SetHeader("X-HSTS-Test", "1");

    std::unique_ptr<URLRequest> r(context->CreateRequest(
        url, DEFAULT_PRIORITY, &delegate, TRAFFIC_ANNOTATION_FOR_TESTS,
        net::handles::kInvalidNetworkHandle));
    r->SetExtraRequestHeaders(extra_headers);
    bool seen_raw_request_headers = false;
    bool seen_raw_response_headers = false;
    r->SetRequestHeadersCallback(base::BindLambdaForTesting(
        [&seen_raw_request_headers](HttpRawRequestHeaders) {
          seen_raw_request_headers = true;
        }));
    r->SetResponseHeadersCallback(base::BindLambdaForTesting(
        [&seen_raw_response_headers](scoped_refptr<const HttpResponseHeaders>) {
          seen_raw_response_headers = true;
        }));
    r->set_isolation_info(
        IsolationInfo::Create(IsolationInfo::RequestType::kMainFrame, origin,
                              origin, SiteForCookies::FromOrigin(origin)));
    r->Start();
    delegate.RunUntilRedirect();

    EXPECT_FALSE(seen_raw_request_headers);
    EXPECT_FALSE(seen_raw_response_headers);

    r->FollowDeferredRedirect(std::nullopt /* removed_headers */,
                              std::nullopt /* modified_headers */);
    delegate.RunUntilComplete();
    EXPECT_TRUE(seen_raw_request_headers);
    EXPECT_TRUE(seen_raw_response_headers);
  }

  {
    GURL url(https_test.GetURL("/echoheader?foo=bar")
                 .ReplaceComponents(replace_scheme));
    url::Origin origin = url::Origin::Create(url);
    TestDelegate delegate;

    std::unique_ptr<URLRequest> r(context->CreateRequest(
        url, DEFAULT_PRIORITY, &delegate, TRAFFIC_ANNOTATION_FOR_TESTS,
        net::handles::kInvalidNetworkHandle));
    r->SetRequestHeadersCallback(base::BindRepeating([](HttpRawRequestHeaders) {
      ADD_FAILURE() << "RequestHeadersCallback unexpectedly called.";
    }));
    r->SetResponseHeadersCallback(
        base::BindRepeating([](scoped_refptr<const HttpResponseHeaders>) {
          ADD_FAILURE() << "ResponseHeadersCallback unexpectedly called.";
        }));
    r->set_isolation_info(
        IsolationInfo::Create(IsolationInfo::RequestType::kMainFrame, origin,
                              origin, SiteForCookies::FromOrigin(origin)));
    r->Start();
    delegate.RunUntilRedirect();
  }

  {
    GURL url(
        https_test.GetURL("/echoheader#foo").ReplaceComponents(replace_scheme));
    url::Origin origin = url::Origin::Create(url);
    TestDelegate delegate;

    std::unique_ptr<URLRequest> r(context->CreateRequest(
        url, DEFAULT_PRIORITY, &delegate, TRAFFIC_ANNOTATION_FOR_TESTS,
        net::handles::kInvalidNetworkHandle));
    r->SetRequestHeadersCallback(base::BindRepeating([](HttpRawRequestHeaders) {
      ADD_FAILURE() << "RequestHeadersCallback unexpectedly called.";
    }));
    r->SetResponseHeadersCallback(
        base::BindRepeating([](scoped_refptr<const HttpResponseHeaders>) {
          ADD_FAILURE() << "ResponseHeadersCallback unexpectedly called.";
        }));
    r->set_isolation_info(
        IsolationInfo::Create(IsolationInfo::RequestType::kMainFrame, origin,
                              origin, SiteForCookies::FromOrigin(origin)));
    r->Start();
    delegate.RunUntilRedirect();
  }
}

class URLRequestHttpJobWithBrotliSupportTest : public TestWithTaskEnvironment {
 protected:
  URLRequestHttpJobWithBrotliSupportTest() {
    HttpNetworkSessionParams params;
    auto context_builder = CreateTestURLRequestContextBuilder();
    context_builder->set_enable_brotli(true);
    context_builder->set_http_network_session_params(params);
    context_builder->set_client_socket_factory_for_testing(&socket_factory_);
    context_ = context_builder->Build();
  }

  MockClientSocketFactory socket_factory_;
  std::unique_ptr<URLRequestContext> context_;
};

TEST_F(URLRequestHttpJobWithBrotliSupportTest, NoBrotliAdvertisementOverHttp) {
  MockWrite writes[] = {MockWrite(kSimpleGetMockWrite)};
  MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                               "Content-Length: 12\r\n\r\n"),
                      MockRead("Test Content")};
  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  TestDelegate delegate;
  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
  request->Start();
  delegate.RunUntilComplete();

  EXPECT_THAT(delegate.request_status(), IsOk());
  EXPECT_EQ(12, request->received_response_content_length());
  EXPECT_EQ(CountWriteByteSize(writes), request->GetTotalSentBytes());
  EXPECT_EQ(CountReadByteSize(reads), request->GetTotalReceivedBytes());
}

TEST_F(URLRequestHttpJobWithBrotliSupportTest, BrotliAdvertisement) {
  net::SSLSocketDataProvider ssl_socket_data_provider(net::ASYNC, net::OK);
  ssl_socket_data_provider.next_proto = NextProto::kProtoHTTP11;
  ssl_socket_data_provider.ssl_info.cert =
      ImportCertFromFile(GetTestCertsDirectory(), "unittest.selfsigned.der");
  ASSERT_TRUE(ssl_socket_data_provider.ssl_info.cert);
  socket_factory_.AddSSLSocketDataProvider(&ssl_socket_data_provider);

  MockWrite writes[] = {
      MockWrite("GET / HTTP/1.1\r\n"
                "Host: www.example.com\r\n"
                "Connection: keep-alive\r\n"
                "User-Agent: \r\n"
                "Accept-Encoding: gzip, deflate, br\r\n"
                "Accept-Language: en-us,fr\r\n\r\n")};
  MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                               "Content-Length: 12\r\n\r\n"),
                      MockRead("Test Content")};
  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);

  TestDelegate delegate;
  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("https://www.example.com"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
  request->Start();
  delegate.RunUntilComplete();

  EXPECT_THAT(delegate.request_status(), IsOk());
  EXPECT_EQ(12, request->received_response_content_length());
  EXPECT_EQ(CountWriteByteSize(writes), request->GetTotalSentBytes());
  EXPECT_EQ(CountReadByteSize(reads), request->GetTotalReceivedBytes());
}

TEST_F(URLRequestHttpJobWithBrotliSupportTest, DefaultAcceptEncodingOverriden) {
  struct {
    net::SourceStreamTypeSet accepted_types;
    const std::string_view expected_request_headers;
  } kTestCases[] = {
      {{net::SourceStreamType::kDeflate},
       "GET / HTTP/1.1\r\n"
       "Host: www.example.com\r\n"
       "Connection: keep-alive\r\n"
       "User-Agent: \r\n"
       "Accept-Encoding: deflate\r\n"
       "Accept-Language: en-us,fr\r\n\r\n"},
      {{},
       "GET / HTTP/1.1\r\n"
       "Host: www.example.com\r\n"
       "Connection: keep-alive\r\n"
       "User-Agent: \r\n"
       "Accept-Language: en-us,fr\r\n\r\n"},
      {{net::SourceStreamType::kGzip},
       "GET / HTTP/1.1\r\n"
       "Host: www.example.com\r\n"
       "Connection: keep-alive\r\n"
       "User-Agent: \r\n"
       "Accept-Encoding: gzip\r\n"
       "Accept-Language: en-us,fr\r\n\r\n"},
      {{net::SourceStreamType::kGzip, net::SourceStreamType::kDeflate},
       "GET / HTTP/1.1\r\n"
       "Host: www.example.com\r\n"
       "Connection: keep-alive\r\n"
       "User-Agent: \r\n"
       "Accept-Encoding: gzip, deflate\r\n"
       "Accept-Language: en-us,fr\r\n\r\n"},
      {{net::SourceStreamType::kBrotli},
       "GET / HTTP/1.1\r\n"
       "Host: www.example.com\r\n"
       "Connection: keep-alive\r\n"
       "User-Agent: \r\n"
       "Accept-Encoding: br\r\n"
       "Accept-Language: en-us,fr\r\n\r\n"},
      {{net::SourceStreamType::kBrotli, net::SourceStreamType::kGzip,
        net::SourceStreamType::kDeflate},
       "GET / HTTP/1.1\r\n"
       "Host: www.example.com\r\n"
       "Connection: keep-alive\r\n"
       "User-Agent: \r\n"
       "Accept-Encoding: gzip, deflate, br\r\n"
       "Accept-Language: en-us,fr\r\n\r\n"}};

  for (auto test : kTestCases) {
    net::SSLSocketDataProvider ssl_socket_data_provider(net::ASYNC, net::OK);
    ssl_socket_data_provider.next_proto = NextProto::kProtoHTTP11;
    ssl_socket_data_provider.ssl_info.cert =
        ImportCertFromFile(GetTestCertsDirectory(), "unittest.selfsigned.der");
    ASSERT_TRUE(ssl_socket_data_provider.ssl_info.cert);
    socket_factory_.AddSSLSocketDataProvider(&ssl_socket_data_provider);

    MockWrite writes[] = {MockWrite(test.expected_request_headers)};
    MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                                 "Content-Length: 12\r\n\r\n"),
                        MockRead("Test Content")};
    StaticSocketDataProvider socket_data(reads, writes);
    socket_factory_.AddSocketDataProvider(&socket_data);

    TestDelegate delegate;
    std::unique_ptr<URLRequest> request = context_->CreateRequest(
        GURL("https://www.example.com"), DEFAULT_PRIORITY, &delegate,
        TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
    request->set_accepted_stream_types(test.accepted_types);
    request->Start();
    delegate.RunUntilComplete();
    EXPECT_THAT(delegate.request_status(), IsOk());
    socket_factory_.ResetNextMockIndexes();
  }
}

#if BUILDFLAG(IS_ANDROID)
class URLRequestHttpJobWithCheckClearTextPermittedTest
    : public TestWithTaskEnvironment {
 protected:
  URLRequestHttpJobWithCheckClearTextPermittedTest() {
    auto context_builder = CreateTestURLRequestContextBuilder();
    context_builder->SetHttpTransactionFactoryForTesting(
        std::make_unique<MockNetworkLayer>());
    context_builder->set_check_cleartext_permitted(true);
    context_builder->set_client_socket_factory_for_testing(&socket_factory_);
    context_ = context_builder->Build();
  }

  MockClientSocketFactory socket_factory_;
  std::unique_ptr<URLRequestContext> context_;
};

TEST_F(URLRequestHttpJobWithCheckClearTextPermittedTest,
       AndroidCleartextPermittedTest) {
  static constexpr struct TestCase {
    const char* url;
    bool cleartext_permitted;
    bool should_block;
    int expected_per_host_call_count;
    int expected_default_call_count;
    // Whether kRejectNonCompliantHttpHosts rejects the URL before the cleartext
    // policy is checked.
    bool is_non_compliant_host = false;
  } kTestCases[] = {
      {"http://unblocked.test/", true, false, 1, 0},
      {"https://unblocked.test/", true, false, 0, 0},
      {"http://blocked.test/", false, true, 1, 0},
      {"https://blocked.test/", false, false, 0, 0},
      // If determining the per-host cleartext policy causes an
      // IllegalArgumentException (because the hostname is invalid),
      // the default configuration should be applied, and the
      // exception should not cause a JNI error.
      {"http://./", false, true, 1, 1, /*is_non_compliant_host=*/true},
      {"http://./", true, false, 1, 1, /*is_non_compliant_host=*/true},
      // Even if the host name would be considered invalid, https
      // schemes should not trigger cleartext policy checks.
      {"https://./", false, false, 0, 0, /*is_non_compliant_host=*/true},
  };

  JNIEnv* env = base::android::AttachCurrentThread();
  for (bool reject_non_compliant_hosts : {false, true}) {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatureState(features::kRejectNonCompliantHttpHosts,
                                      reject_non_compliant_hosts);
    for (const TestCase& test : kTestCases) {
      SCOPED_TRACE(
          testing::Message()
          << test.url << ", cleartext_permitted=" << test.cleartext_permitted
          << ", reject_non_compliant_hosts=" << reject_non_compliant_hosts);
      Java_AndroidNetworkLibraryTestUtil_setUpSecurityPolicyForTesting(
          env, test.cleartext_permitted);

      TestDelegate delegate;
      std::unique_ptr<URLRequest> request = context_->CreateRequest(
          GURL(test.url), DEFAULT_PRIORITY, &delegate,
          TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
      request->Start();
      delegate.RunUntilComplete();

      if (reject_non_compliant_hosts && test.is_non_compliant_host) {
        // The request should be rejected before the cleartext policy is
        // consulted.
        EXPECT_THAT(delegate.request_status(), IsError(ERR_INVALID_URL));
        EXPECT_EQ(
            Java_AndroidNetworkLibraryTestUtil_getPerHostCleartextCheckCount(
                env),
            0);
        EXPECT_EQ(
            Java_AndroidNetworkLibraryTestUtil_getDefaultCleartextCheckCount(
                env),
            0);
        continue;
      }

      if (test.should_block) {
        EXPECT_THAT(delegate.request_status(),
                    IsError(ERR_CLEARTEXT_NOT_PERMITTED));
      } else {
        // Should fail since there's no test server running
        EXPECT_THAT(delegate.request_status(), IsError(ERR_FAILED));
      }
      EXPECT_EQ(
          Java_AndroidNetworkLibraryTestUtil_getPerHostCleartextCheckCount(env),
          test.expected_per_host_call_count);
      EXPECT_EQ(
          Java_AndroidNetworkLibraryTestUtil_getDefaultCleartextCheckCount(env),
          test.expected_default_call_count);
    }
  }
}
#endif

#if BUILDFLAG(ENABLE_WEBSOCKETS)

class URLRequestHttpJobWebSocketTest : public TestWithTaskEnvironment {
 protected:
  URLRequestHttpJobWebSocketTest() {
    auto context_builder = CreateTestURLRequestContextBuilder();
    context_builder->set_client_socket_factory_for_testing(&socket_factory_);
    context_ = context_builder->Build();
    req_ = context_->CreateRequest(
        GURL("ws://www.example.org"), DEFAULT_PRIORITY, &delegate_,
        TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle,
        /*is_for_websockets=*/true);
  }

  std::unique_ptr<URLRequestContext> context_;
  MockClientSocketFactory socket_factory_;
  TestDelegate delegate_;
  std::unique_ptr<URLRequest> req_;
};

TEST_F(URLRequestHttpJobWebSocketTest, RejectedWithoutCreateHelper) {
  req_->Start();
  delegate_.RunUntilComplete();
  EXPECT_THAT(delegate_.request_status(), IsError(ERR_DISALLOWED_URL_SCHEME));
}

TEST_F(URLRequestHttpJobWebSocketTest, CreateHelperPassedThrough) {
  HttpRequestHeaders headers;
  headers.SetHeader("Connection", "Upgrade");
  headers.SetHeader("Upgrade", "websocket");
  headers.SetHeader("Origin", "http://www.example.org");
  headers.SetHeader("Sec-WebSocket-Version", "13");
  req_->SetExtraRequestHeaders(headers);

  MockWrite writes[] = {
      MockWrite("GET / HTTP/1.1\r\n"
                "Host: www.example.org\r\n"
                "Connection: Upgrade\r\n"
                "Upgrade: websocket\r\n"
                "Origin: http://www.example.org\r\n"
                "Sec-WebSocket-Version: 13\r\n"
                "User-Agent: \r\n"
                "Accept-Encoding: gzip, deflate\r\n"
                "Accept-Language: en-us,fr\r\n"
                "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                "Sec-WebSocket-Extensions: permessage-deflate; "
                "client_max_window_bits\r\n\r\n")};

  MockRead reads[] = {
      MockRead("HTTP/1.1 101 Switching Protocols\r\n"
               "Upgrade: websocket\r\n"
               "Connection: Upgrade\r\n"
               "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n\r\n"),
      MockRead(ASYNC, 0)};

  StaticSocketDataProvider data(reads, writes);
  socket_factory_.AddSocketDataProvider(&data);

  auto websocket_stream_create_helper =
      std::make_unique<TestWebSocketHandshakeStreamCreateHelper>();

  req_->SetUserData(kWebSocketHandshakeUserDataKey,
                    std::move(websocket_stream_create_helper));
  req_->SetLoadFlags(LOAD_DISABLE_CACHE);
  req_->Start();
  delegate_.RunUntilComplete();
  EXPECT_THAT(delegate_.request_status(), IsOk());
  EXPECT_TRUE(delegate_.response_completed());

  EXPECT_TRUE(data.AllWriteDataConsumed());
  EXPECT_TRUE(data.AllReadDataConsumed());
}

#endif  // BUILDFLAG(ENABLE_WEBSOCKETS)

bool SetAllCookies(CookieMonster* cm, const CookieList& list) {
  DCHECK(cm);
  ResultSavingCookieCallback<CookieAccessResult> callback;
  cm->SetAllCookiesAsync(list, callback.MakeCallback());
  callback.WaitUntilDone();
  return callback.result().status.IsInclude();
}

bool CreateAndSetCookie(CookieStore* cs,
                        const GURL& url,
                        const std::string& cookie_line) {
  auto cookie = CanonicalCookie::CreateForTesting(
      url, cookie_line, base::Time::Now(), CookieSourceType::kOther);
  if (!cookie) {
    return false;
  }
  DCHECK(cs);
  ResultSavingCookieCallback<CookieAccessResult> callback;
  cs->SetCanonicalCookieAsync(
      std::move(cookie), url, CookieOptions::MakeAllInclusive(),
      callback.MakeCallback(), /*cookie_access_result=*/std::nullopt);
  callback.WaitUntilDone();
  return callback.result().status.IsInclude();
}

class SameSiteBypassNetworkDelegate : public TestNetworkDelegate {
 public:
  bool OnShouldForceIgnoreSiteForCookies(const URLRequest&) override {
    return true;
  }
};

void RunRequest(URLRequestContext* context, const GURL& url) {
  TestDelegate delegate;
  std::unique_ptr<URLRequest> request = context->CreateRequest(
      url, DEFAULT_PRIORITY, &delegate, TRAFFIC_ANNOTATION_FOR_TESTS,
      net::handles::kInvalidNetworkHandle);

  // Make this a laxly same-site context to allow setting
  // SameSite=Lax-by-default cookies.
  request->set_site_for_cookies(SiteForCookies::FromUrl(url));
  request->Start();
  delegate.RunUntilComplete();
}

}  // namespace

TEST_F(URLRequestHttpJobTest, CookieSchemeRequestSchemeHistogram) {
  base::HistogramTester histograms;
  const std::string test_histogram = "Cookie.CookieSchemeRequestScheme";

  auto context_builder = CreateTestURLRequestContextBuilder();
  context_builder->SetCookieStore(std::make_unique<CookieMonster>(
      /*store=*/nullptr, /*net_log=*/nullptr));
  auto context = context_builder->Build();

  auto* cookie_store = static_cast<CookieMonster*>(context->cookie_store());

  // Secure set cookie marked as Unset source scheme.
  // Using port 7 because it fails the transaction without sending a request and
  // prevents a timeout due to the fake addresses. Because we only need the
  // headers to be generated (and thus the histogram filled) and not actually
  // sent this is acceptable.
  GURL nonsecure_url_for_unset1("http://unset1.example:7");
  GURL secure_url_for_unset1("https://unset1.example:7");

  // Normally the source scheme would be set by
  // CookieMonster::SetCanonicalCookie(), however we're using SetAllCookies() to
  // bypass the source scheme check in order to test the kUnset state which
  // would normally only happen during an existing cookie DB version upgrade.
  std::unique_ptr<CanonicalCookie> unset_cookie1 =
      CanonicalCookie::CreateForTesting(
          secure_url_for_unset1, "NoSourceSchemeHttps=val", base::Time::Now(),
          CookieSourceType::kOther);
  unset_cookie1->SetSourceScheme(net::CookieSourceScheme::kUnset);

  CookieList list1 = {*unset_cookie1};
  EXPECT_TRUE(SetAllCookies(cookie_store, list1));
  RunRequest(context.get(), nonsecure_url_for_unset1);
  histograms.ExpectBucketCount(
      test_histogram,
      URLRequestHttpJob::CookieRequestScheme::kUnsetCookieScheme, 1);
  RunRequest(context.get(), secure_url_for_unset1);
  histograms.ExpectBucketCount(
      test_histogram,
      URLRequestHttpJob::CookieRequestScheme::kUnsetCookieScheme, 2);

  // Nonsecure set cookie marked as unset source scheme.
  GURL nonsecure_url_for_unset2("http://unset2.example:7");
  GURL secure_url_for_unset2("https://unset2.example:7");

  std::unique_ptr<CanonicalCookie> unset_cookie2 =
      CanonicalCookie::CreateForTesting(
          nonsecure_url_for_unset2, "NoSourceSchemeHttp=val", base::Time::Now(),
          CookieSourceType::kOther);
  unset_cookie2->SetSourceScheme(net::CookieSourceScheme::kUnset);

  CookieList list2 = {*unset_cookie2};
  EXPECT_TRUE(SetAllCookies(cookie_store, list2));
  RunRequest(context.get(), nonsecure_url_for_unset2);
  histograms.ExpectBucketCount(
      test_histogram,
      URLRequestHttpJob::CookieRequestScheme::kUnsetCookieScheme, 3);
  RunRequest(context.get(), secure_url_for_unset2);
  histograms.ExpectBucketCount(
      test_histogram,
      URLRequestHttpJob::CookieRequestScheme::kUnsetCookieScheme, 4);

  // Secure set cookie with source scheme marked appropriately.
  GURL nonsecure_url_for_secure_set("http://secureset.example:7");
  GURL secure_url_for_secure_set("https://secureset.example:7");

  EXPECT_TRUE(CreateAndSetCookie(cookie_store, secure_url_for_secure_set,
                                 "SecureScheme=val"));
  RunRequest(context.get(), nonsecure_url_for_secure_set);
  histograms.ExpectBucketCount(
      test_histogram,
      URLRequestHttpJob::CookieRequestScheme::kSecureSetNonsecureRequest, 1);
  RunRequest(context.get(), secure_url_for_secure_set);
  histograms.ExpectBucketCount(
      test_histogram,
      URLRequestHttpJob::CookieRequestScheme::kSecureSetSecureRequest, 1);

  // Nonsecure set cookie with source scheme marked appropriately.
  GURL nonsecure_url_for_nonsecure_set("http://nonsecureset.example:7");
  GURL secure_url_for_nonsecure_set("https://nonsecureset.example:7");

  EXPECT_TRUE(CreateAndSetCookie(cookie_store, nonsecure_url_for_nonsecure_set,
                                 "NonSecureScheme=val"));
  RunRequest(context.get(), nonsecure_url_for_nonsecure_set);
  histograms.ExpectBucketCount(
      test_histogram,
      URLRequestHttpJob::CookieRequestScheme::kNonsecureSetNonsecureRequest, 1);
  RunRequest(context.get(), secure_url_for_nonsecure_set);
  histograms.ExpectBucketCount(
      test_histogram,
      URLRequestHttpJob::CookieRequestScheme::kNonsecureSetSecureRequest, 1);
}

// Test that cookies are annotated with the appropriate exclusion reason when
// privacy mode is enabled.
TEST_F(URLRequestHttpJobTest, PrivacyMode_ExclusionReason) {
  HttpTestServer test_server;
  ASSERT_TRUE(test_server.Start());

  auto context_builder = CreateTestURLRequestContextBuilder();
  context_builder->SetCookieStore(std::make_unique<CookieMonster>(
      /*store=*/nullptr, /*net_log=*/nullptr));
  auto& network_delegate = *context_builder->set_network_delegate(
      std::make_unique<FilteringTestNetworkDelegate>());
  auto context = context_builder->Build();

  // Set cookies.
  {
    TestDelegate d;
    GURL test_url = test_server.GetURL(
        "/set-cookie?one=1&"
        "two=2&"
        "three=3");
    std::unique_ptr<URLRequest> req =
        CreateFirstPartyRequest(*context, test_url, &d);
    req->Start();
    d.RunUntilComplete();
  }

  // Get cookies.
  network_delegate.ResetAnnotateCookiesCalledCount();
  ASSERT_EQ(0, network_delegate.annotate_cookies_called_count());
  // We want to fetch cookies from the cookie store, so we use the
  // NetworkDelegate to override the privacy mode (rather than setting it via
  // `allow_credentials`, since that skips querying the cookie store).
  network_delegate.set_force_privacy_mode(true);
  TestDelegate d;
  std::unique_ptr<URLRequest> req = CreateFirstPartyRequest(
      *context, test_server.GetURL("/echoheader?Cookie"), &d);
  req->Start();
  d.RunUntilComplete();

  EXPECT_EQ("None", d.data_received());
  EXPECT_THAT(
      req->maybe_sent_cookies(),
      UnorderedElementsAre(
          MatchesCookieWithAccessResult(
              MatchesCookieWithNameSourceType("one", CookieSourceType::kHTTP),
              MatchesCookieAccessResult(
                  HasExactlyExclusionReasonsForTesting(
                      {CookieInclusionStatus::ExclusionReason::
                           EXCLUDE_USER_PREFERENCES}),
                  _, _, _)),
          MatchesCookieWithAccessResult(
              MatchesCookieWithNameSourceType("two", CookieSourceType::kHTTP),
              MatchesCookieAccessResult(
                  HasExactlyExclusionReasonsForTesting(
                      {CookieInclusionStatus::ExclusionReason::
                           EXCLUDE_USER_PREFERENCES}),
                  _, _, _)),
          MatchesCookieWithAccessResult(
              MatchesCookieWithNameSourceType("three", CookieSourceType::kHTTP),
              MatchesCookieAccessResult(
                  HasExactlyExclusionReasonsForTesting(
                      {CookieInclusionStatus::ExclusionReason::
                           EXCLUDE_USER_PREFERENCES}),
                  _, _, _))));

  EXPECT_EQ(0, network_delegate.annotate_cookies_called_count());
}

// Test that cookies are allowed to be selectively blocked by the network
// delegate.
TEST_F(URLRequestHttpJobTest, IndividuallyBlockedCookies) {
  HttpTestServer test_server;
  ASSERT_TRUE(test_server.Start());

  auto network_delegate = std::make_unique<FilteringTestNetworkDelegate>();
  network_delegate->set_block_get_cookies_by_name(true);
  network_delegate->SetCookieFilter("blocked_");
  auto context_builder = CreateTestURLRequestContextBuilder();
  context_builder->SetCookieStore(std::make_unique<CookieMonster>(
      /*store=*/nullptr, /*net_log=*/nullptr));
  context_builder->set_network_delegate(std::move(network_delegate));
  auto context = context_builder->Build();

  // Set cookies.
  {
    TestDelegate d;
    GURL test_url = test_server.GetURL(
        "/set-cookie?blocked_one=1;SameSite=Lax;Secure&"
        "blocked_two=1;SameSite=Lax;Secure&"
        "allowed=1;SameSite=Lax;Secure");
    std::unique_ptr<URLRequest> req =
        CreateFirstPartyRequest(*context, test_url, &d);
    req->Start();
    d.RunUntilComplete();
  }

  // Get cookies.
  TestDelegate d;
  std::unique_ptr<URLRequest> req = CreateFirstPartyRequest(
      *context, test_server.GetURL("/echoheader?Cookie"), &d);
  req->Start();
  d.RunUntilComplete();

  EXPECT_EQ("allowed=1", d.data_received());
  EXPECT_THAT(req->maybe_sent_cookies(),
              UnorderedElementsAre(
                  MatchesCookieWithAccessResult(
                      MatchesCookieWithNameSourceType("blocked_one",
                                                      CookieSourceType::kHTTP),
                      MatchesCookieAccessResult(
                          HasExactlyExclusionReasonsForTesting(
                              {CookieInclusionStatus::ExclusionReason::
                                   EXCLUDE_USER_PREFERENCES}),
                          _, _, _)),
                  MatchesCookieWithAccessResult(
                      MatchesCookieWithNameSourceType("blocked_two",
                                                      CookieSourceType::kHTTP),
                      MatchesCookieAccessResult(
                          HasExactlyExclusionReasonsForTesting(
                              {CookieInclusionStatus::ExclusionReason::
                                   EXCLUDE_USER_PREFERENCES}),
                          _, _, _)),
                  MatchesCookieWithAccessResult(
                      MatchesCookieWithNameSourceType("allowed",
                                                      CookieSourceType::kHTTP),
                      MatchesCookieAccessResult(IsInclude(), _, _, _))));
}

TEST_F(URLRequestHttpJobTest, SetPartitionedCookie) {
  EmbeddedTestServer https_test(EmbeddedTestServer::TYPE_HTTPS);
  https_test.AddDefaultHandlers(base::FilePath());
  ASSERT_TRUE(https_test.Start());

  auto context_builder = CreateTestURLRequestContextBuilder();
  context_builder->SetCookieStore(std::make_unique<CookieMonster>(
      /*store=*/nullptr, /*net_log=*/nullptr));
  auto context = context_builder->Build();

  const url::Origin kTopFrameOrigin =
      url::Origin::Create(GURL("https://www.toplevelsite.com"));
  const IsolationInfo kTestIsolationInfo =
      IsolationInfo::CreateForInternalRequest(kTopFrameOrigin);

  {
    TestDelegate delegate;
    std::unique_ptr<URLRequest> req(context->CreateRequest(
        https_test.GetURL(
            "/set-cookie?__Host-foo=bar;SameSite=None;Secure;Path=/"
            ";Partitioned;"),
        DEFAULT_PRIORITY, &delegate, TRAFFIC_ANNOTATION_FOR_TESTS,
        net::handles::kInvalidNetworkHandle));

    req->set_isolation_info(kTestIsolationInfo);
    req->Start();
    ASSERT_TRUE(req->is_pending());
    delegate.RunUntilComplete();
  }

  {  // Test request from the same top-level site.
    TestDelegate delegate;
    std::unique_ptr<URLRequest> req(context->CreateRequest(
        https_test.GetURL("/echoheader?Cookie"), DEFAULT_PRIORITY, &delegate,
        TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle));
    req->set_isolation_info(kTestIsolationInfo);
    req->Start();
    delegate.RunUntilComplete();
    EXPECT_EQ("__Host-foo=bar", delegate.data_received());
  }

  {  // Test request from a different top-level site.
    const url::Origin kOtherTopFrameOrigin =
        url::Origin::Create(GURL("https://www.anothertoplevelsite.com"));
    const IsolationInfo kOtherTestIsolationInfo =
        IsolationInfo::CreateForInternalRequest(kOtherTopFrameOrigin);

    TestDelegate delegate;
    std::unique_ptr<URLRequest> req(context->CreateRequest(
        https_test.GetURL("/echoheader?Cookie"), DEFAULT_PRIORITY, &delegate,
        TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle));
    req->set_isolation_info(kOtherTestIsolationInfo);
    req->Start();
    delegate.RunUntilComplete();
    EXPECT_EQ("None", delegate.data_received());
  }

  {  // Test request from same top-level eTLD+1 but different scheme. Note that
     // although the top-level site is insecure, the endpoint setting/receiving
     // the cookie is always secure.
    const url::Origin kHttpTopFrameOrigin =
        url::Origin::Create(GURL("http://www.toplevelsite.com"));
    const IsolationInfo kHttpTestIsolationInfo =
        IsolationInfo::CreateForInternalRequest(kHttpTopFrameOrigin);

    TestDelegate delegate;
    std::unique_ptr<URLRequest> req(context->CreateRequest(
        https_test.GetURL("/echoheader?Cookie"), DEFAULT_PRIORITY, &delegate,
        TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle));
    req->set_isolation_info(kHttpTestIsolationInfo);
    req->Start();
    delegate.RunUntilComplete();
    EXPECT_EQ("None", delegate.data_received());
  }
}

TEST_F(URLRequestHttpJobTest, PartitionedCookiePrivacyMode) {
  EmbeddedTestServer https_test(EmbeddedTestServer::TYPE_HTTPS);
  https_test.AddDefaultHandlers(base::FilePath());
  ASSERT_TRUE(https_test.Start());

  auto context_builder = CreateTestURLRequestContextBuilder();
  context_builder->SetCookieStore(
      std::make_unique<CookieMonster>(/*store=*/nullptr, /*net_log=*/nullptr));
  auto& network_delegate = *context_builder->set_network_delegate(
      std::make_unique<FilteringTestNetworkDelegate>());
  auto context = context_builder->Build();

  const url::Origin kTopFrameOrigin =
      url::Origin::Create(GURL("https://www.toplevelsite.com"));
  const IsolationInfo kTestIsolationInfo =
      IsolationInfo::CreateForInternalRequest(kTopFrameOrigin);

  {
    // Set an unpartitioned and partitioned cookie.
    TestDelegate delegate;
    std::unique_ptr<URLRequest> req(context->CreateRequest(
        https_test.GetURL(
            "/set-cookie?__Host-partitioned=0;SameSite=None;Secure;Path=/"
            ";Partitioned;&__Host-unpartitioned=1;SameSite=None;Secure;Path=/"),
        DEFAULT_PRIORITY, &delegate, TRAFFIC_ANNOTATION_FOR_TESTS,
        net::handles::kInvalidNetworkHandle));
    req->set_isolation_info(kTestIsolationInfo);
    req->Start();
    ASSERT_TRUE(req->is_pending());
    delegate.RunUntilComplete();
  }

  {  // Get both cookies when privacy mode is disabled.
    TestDelegate delegate;
    std::unique_ptr<URLRequest> req(context->CreateRequest(
        https_test.GetURL("/echoheader?Cookie"), DEFAULT_PRIORITY, &delegate,
        TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle));
    req->set_isolation_info(kTestIsolationInfo);
    req->Start();
    delegate.RunUntilComplete();
    EXPECT_EQ("__Host-partitioned=0; __Host-unpartitioned=1",
              delegate.data_received());
  }

  {  // Get cookies with privacy mode enabled and partitioned state allowed.
    network_delegate.set_force_privacy_mode(true);
    network_delegate.set_partitioned_state_allowed(true);
    network_delegate.SetCookieFilter("unpartitioned");
    network_delegate.set_block_get_cookies_by_name(true);
    TestDelegate delegate;
    std::unique_ptr<URLRequest> req(context->CreateRequest(
        https_test.GetURL("/echoheader?Cookie"), DEFAULT_PRIORITY, &delegate,
        TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle));
    req->set_isolation_info(kTestIsolationInfo);
    req->Start();
    delegate.RunUntilComplete();
    EXPECT_EQ("__Host-partitioned=0", delegate.data_received());
    CookieInclusionStatus::ExclusionReasonBitset want_exclusion_reasons;

    EXPECT_THAT(
        req->maybe_sent_cookies(),
        UnorderedElementsAre(
            MatchesCookieWithAccessResult(
                MatchesCookieWithNameSourceType("__Host-partitioned",
                                                CookieSourceType::kHTTP),
                MatchesCookieAccessResult(HasExactlyExclusionReasonsForTesting(
                                              want_exclusion_reasons),
                                          _, _, _)),
            MatchesCookieWithAccessResult(
                MatchesCookieWithNameSourceType("__Host-unpartitioned",
                                                CookieSourceType::kHTTP),
                MatchesCookieAccessResult(
                    HasExactlyExclusionReasonsForTesting(
                        {CookieInclusionStatus::ExclusionReason::
                             EXCLUDE_USER_PREFERENCES}),
                    _, _, _))));
  }

  {  // Get cookies with privacy mode enabled and partitioned state is not
     // allowed.
    network_delegate.set_force_privacy_mode(true);
    network_delegate.set_partitioned_state_allowed(false);
    TestDelegate delegate;
    std::unique_ptr<URLRequest> req(context->CreateRequest(
        https_test.GetURL("/echoheader?Cookie"), DEFAULT_PRIORITY, &delegate,
        TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle));
    req->set_isolation_info(kTestIsolationInfo);
    req->Start();
    delegate.RunUntilComplete();
    EXPECT_EQ("None", delegate.data_received());
    EXPECT_THAT(req->maybe_sent_cookies(),
                UnorderedElementsAre(
                    MatchesCookieWithAccessResult(
                        MatchesCookieWithNameSourceType(
                            "__Host-partitioned", CookieSourceType::kHTTP),
                        MatchesCookieAccessResult(
                            HasExactlyExclusionReasonsForTesting(
                                {CookieInclusionStatus::ExclusionReason::
                                     EXCLUDE_USER_PREFERENCES}),
                            _, _, _)),
                    MatchesCookieWithAccessResult(
                        MatchesCookieWithNameSourceType(
                            "__Host-unpartitioned", CookieSourceType::kHTTP),
                        MatchesCookieAccessResult(
                            HasExactlyExclusionReasonsForTesting(
                                {CookieInclusionStatus::ExclusionReason::
                                     EXCLUDE_USER_PREFERENCES}),
                            _, _, _))));
  }
}

class URLRequestHttpJobForceDisablePartitionedCookiesTest
    : public URLRequestHttpJobTest {
 protected:
  void SetUp() override {
    URLRequestHttpJobTest::SetUp();
    https_test_.AddDefaultHandlers(base::FilePath());
    ASSERT_TRUE(https_test_.Start());

    auto context_builder = CreateTestURLRequestContextBuilder();
    context_builder->SetCookieStore(std::make_unique<CookieMonster>(
        /*store=*/nullptr, /*net_log=*/nullptr));
    context_ = context_builder->Build();

    origin_ = url::Origin::Create(https_test_.base_url());
    isolation_info_ =
        IsolationInfo::Create(IsolationInfo::RequestType::kMainFrame, origin_,
                              origin_, SiteForCookies());

    // Seed a partitioned cookie and an unpartitioned cookie.
    TestDelegate delegate;
    std::unique_ptr<URLRequest> req(context_->CreateRequest(
        https_test_.GetURL(
            "/set-cookie?__Host-part=0;SameSite=None;Secure;Path=/;"
            "Partitioned&__Host-unpart=1;SameSite=None;Secure;Path=/"),
        DEFAULT_PRIORITY, &delegate, TRAFFIC_ANNOTATION_FOR_TESTS,
        net::handles::kInvalidNetworkHandle));
    req->set_isolation_info(isolation_info_);
    req->Start();
    delegate.RunUntilComplete();
  }

  EmbeddedTestServer https_test_{EmbeddedTestServer::TYPE_HTTPS};
  std::unique_ptr<URLRequestContext> context_;
  url::Origin origin_;
  IsolationInfo isolation_info_;
};

TEST_F(URLRequestHttpJobForceDisablePartitionedCookiesTest,
       NonNoncedReadOmitsPartitionedCookies) {
  TestDelegate delegate;
  std::unique_ptr<URLRequest> req(context_->CreateRequest(
      https_test_.GetURL("/echoheader?Cookie"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle));
  req->set_isolation_info(isolation_info_);
  req->cookie_setting_overrides().Put(
      CookieSettingOverride::kForceDisablePartitionedCookies);
  req->Start();
  delegate.RunUntilComplete();
  EXPECT_EQ("__Host-unpart=1", delegate.data_received());
  EXPECT_EQ(1u, req->maybe_sent_cookies().size());
}

TEST_F(URLRequestHttpJobForceDisablePartitionedCookiesTest,
       NoncedReadWithholdsUnpartitionedCookies) {
  const IsolationInfo nonced_isolation_info = IsolationInfo::Create(
      IsolationInfo::RequestType::kMainFrame, origin_, origin_,
      SiteForCookies(), base::UnguessableToken::Create());
  TestDelegate delegate;
  std::unique_ptr<URLRequest> req(context_->CreateRequest(
      https_test_.GetURL("/echoheader?Cookie"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle));
  req->set_isolation_info(nonced_isolation_info);
  req->cookie_setting_overrides().Put(
      CookieSettingOverride::kForceDisablePartitionedCookies);
  req->Start();
  delegate.RunUntilComplete();
  EXPECT_EQ("None", delegate.data_received());
  EXPECT_THAT(
      req->maybe_sent_cookies(),
      ElementsAre(MatchesCookieWithAccessResult(
          MatchesCookieWithName("__Host-unpart"),
          MatchesCookieAccessResult(
              HasExclusionReason(CookieInclusionStatus::ExclusionReason::
                                     EXCLUDE_ANONYMOUS_CONTEXT),
              _, _, _))));
}

TEST_F(URLRequestHttpJobTest, IgnoreUnsafeMethodForSameSiteLax) {
  EmbeddedTestServer https_test(EmbeddedTestServer::TYPE_HTTPS);
  https_test.AddDefaultHandlers(base::FilePath());
  ASSERT_TRUE(https_test.Start());

  auto context_builder = CreateTestURLRequestContextBuilder();
  context_builder->SetCookieStore(
      std::make_unique<CookieMonster>(/*store=*/nullptr, /*net_log=*/nullptr));
  auto context = context_builder->Build();

  const url::Origin kTestOrigin = url::Origin::Create(https_test.GetURL("/"));
  // kMainFrame so we get lax cookies.
  const IsolationInfo kTestIsolationInfo = IsolationInfo::Create(
      IsolationInfo::RequestType::kMainFrame, kTestOrigin, kTestOrigin,
      SiteForCookies::FromOrigin(kTestOrigin));

  // We will use this as the initiator so that the request is cross-site.
  const url::Origin kCrossSiteOrigin =
      url::Origin::Create(GURL("https://www.toplevelsite.com"));

  {
    // Set a SameSite=Lax cookie.
    TestDelegate delegate;
    std::unique_ptr<URLRequest> req(context->CreateRequest(
        https_test.GetURL("/set-cookie?name=value;SameSite=Lax;Secure;Path=/"),
        DEFAULT_PRIORITY, &delegate, TRAFFIC_ANNOTATION_FOR_TESTS,
        net::handles::kInvalidNetworkHandle));
    req->set_isolation_info(kTestIsolationInfo);
    req->set_site_for_cookies(kTestIsolationInfo.site_for_cookies());
    req->set_initiator(kCrossSiteOrigin);
    req->Start();
    ASSERT_TRUE(req->is_pending());
    delegate.RunUntilComplete();
  }

  {
    // Make sure that the cookie gets sent even for a post request when
    // ignore_unsafe_method_for_same_site_lax is true.
    TestDelegate delegate;
    std::unique_ptr<URLRequest> req(context->CreateRequest(
        https_test.GetURL("/echoheader?Cookie"), DEFAULT_PRIORITY, &delegate,
        TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle));
    req->set_isolation_info(kTestIsolationInfo);
    req->set_site_for_cookies(kTestIsolationInfo.site_for_cookies());
    req->set_initiator(kCrossSiteOrigin);
    req->set_ignore_unsafe_method_for_same_site_lax(true);
    req->set_method("POST");
    req->Start();
    delegate.RunUntilComplete();
    EXPECT_EQ("name=value", delegate.data_received());
  }
}

TEST_F(URLRequestHttpJobTest, ForceIgnoreSiteForCookiesFromNetworkDelegate) {
  EmbeddedTestServer https_test(EmbeddedTestServer::TYPE_HTTPS);
  https_test.AddDefaultHandlers(base::FilePath());
  ASSERT_TRUE(https_test.Start());

  auto context_builder = CreateTestURLRequestContextBuilder();
  context_builder->SetCookieStore(
      std::make_unique<CookieMonster>(/*store=*/nullptr, /*net_log=*/nullptr));
  context_builder->set_network_delegate(
      std::make_unique<SameSiteBypassNetworkDelegate>());
  auto context = context_builder->Build();

  const url::Origin kCrossSiteOrigin =
      url::Origin::Create(GURL("https://www.toplevelsite.com"));
  auto create_cross_site_request = [&](const GURL& url,
                                       TestDelegate& delegate) {
    std::unique_ptr<URLRequest> req = context->CreateRequest(
        url, DEFAULT_PRIORITY, &delegate, TRAFFIC_ANNOTATION_FOR_TESTS,
        net::handles::kInvalidNetworkHandle);
    req->set_site_for_cookies(SiteForCookies::FromOrigin(kCrossSiteOrigin));
    req->set_initiator(kCrossSiteOrigin);
    return req;
  };

  {
    TestDelegate delegate;
    std::unique_ptr<URLRequest> req = create_cross_site_request(
        https_test.GetURL(
            "/set-cookie?strict=value;SameSite=Strict;Secure;Path=/"),
        delegate);
    req->Start();
    delegate.RunUntilComplete();
    EXPECT_THAT(delegate.request_status(), IsOk());
  }

  {
    TestDelegate delegate;
    std::unique_ptr<URLRequest> req = create_cross_site_request(
        https_test.GetURL("/echoheader?Cookie"), delegate);
    req->Start();
    delegate.RunUntilComplete();

    EXPECT_THAT(delegate.request_status(), IsOk());
    EXPECT_EQ("strict=value", delegate.data_received());
  }
}

TEST_F(URLRequestHttpJobTest,
       PlatformLocalNetworkAccessPermissionGranted_Sync) {
  MockConnect mock_connect(SYNCHRONOUS, ERR_LOCAL_NETWORK_PERMISSION_MISSING);
  StaticSocketDataProvider socket_data;
  socket_data.set_connect_data(mock_connect);

  MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                               "Content-Length: 7\r\n\r\n"),
                      MockRead("Success")};
  StaticSocketDataProvider success_data(reads, base::span<MockWrite>());

  MockClientSocketFactory socket_factory;
  socket_factory.AddSocketDataProvider(&socket_data);
  socket_factory.AddSocketDataProvider(&success_data);

  auto context_builder = CreateTestURLRequestContextBuilder();
  context_builder->set_client_socket_factory_for_testing(&socket_factory);
  context_builder->DisableHttpCache();
  auto context = context_builder->Build();

  TestDelegate delegate;
  delegate.set_platform_network_access_behavior(
      TestDelegate::PlatformNetworkAccessBehavior::kGrant);

  std::unique_ptr<URLRequest> req(context->CreateRequest(
      GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle));
  req->Start();

  // The request should not have completed yet because
  // SetPlatformLocalNetworkAccessGranted() posts a task to call
  // OnStartCompleted() when the restart completes synchronously.
  EXPECT_FALSE(delegate.response_completed());

  delegate.RunUntilComplete();

  EXPECT_EQ("Success", delegate.data_received());
  EXPECT_EQ(OK, delegate.request_status());
}

TEST_F(URLRequestHttpJobTest, PlatformLocalNetworkAccessPermissionDenied_Sync) {
  MockConnect mock_connect(SYNCHRONOUS, ERR_LOCAL_NETWORK_PERMISSION_MISSING);
  StaticSocketDataProvider socket_data;
  socket_data.set_connect_data(mock_connect);

  MockClientSocketFactory socket_factory;
  socket_factory.AddSocketDataProvider(&socket_data);

  auto context_builder = CreateTestURLRequestContextBuilder();
  context_builder->set_client_socket_factory_for_testing(&socket_factory);
  context_builder->DisableHttpCache();
  auto context = context_builder->Build();

  TestDelegate delegate;
  delegate.set_platform_network_access_behavior(
      TestDelegate::PlatformNetworkAccessBehavior::kDeny);

  std::unique_ptr<URLRequest> req(context->CreateRequest(
      GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle));
  req->Start();
  delegate.RunUntilComplete();

  EXPECT_THAT(delegate.request_status(),
              IsError(ERR_LOCAL_NETWORK_PERMISSION_MISSING));
}

TEST_F(URLRequestHttpJobTest,
       PlatformLocalNetworkAccessPermissionGranted_Async) {
  MockConnect mock_connect(ASYNC, ERR_LOCAL_NETWORK_PERMISSION_MISSING);
  StaticSocketDataProvider socket_data;
  socket_data.set_connect_data(mock_connect);

  MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                               "Content-Length: 7\r\n\r\n"),
                      MockRead("Success")};
  StaticSocketDataProvider success_data(reads, base::span<MockWrite>());

  MockClientSocketFactory socket_factory;
  socket_factory.AddSocketDataProvider(&socket_data);
  socket_factory.AddSocketDataProvider(&success_data);

  auto context_builder = CreateTestURLRequestContextBuilder();
  context_builder->set_client_socket_factory_for_testing(&socket_factory);
  context_builder->DisableHttpCache();
  auto context = context_builder->Build();

  TestDelegate delegate;
  delegate.set_platform_network_access_behavior(
      TestDelegate::PlatformNetworkAccessBehavior::kGrant);
  delegate.set_async_platform_local_network_access_decision(true);

  std::unique_ptr<URLRequest> req(context->CreateRequest(
      GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle));
  req->Start();
  delegate.RunUntilComplete();

  EXPECT_EQ("Success", delegate.data_received());
  EXPECT_EQ(OK, delegate.request_status());
}

TEST_F(URLRequestHttpJobTest,
       PlatformLocalNetworkAccessPermissionDenied_Async) {
  MockConnect mock_connect(ASYNC, ERR_LOCAL_NETWORK_PERMISSION_MISSING);
  StaticSocketDataProvider socket_data;
  socket_data.set_connect_data(mock_connect);

  MockClientSocketFactory socket_factory;
  socket_factory.AddSocketDataProvider(&socket_data);

  auto context_builder = CreateTestURLRequestContextBuilder();
  context_builder->set_client_socket_factory_for_testing(&socket_factory);
  context_builder->DisableHttpCache();
  auto context = context_builder->Build();

  TestDelegate delegate;
  delegate.set_platform_network_access_behavior(
      TestDelegate::PlatformNetworkAccessBehavior::kDeny);
  delegate.set_async_platform_local_network_access_decision(true);

  std::unique_ptr<URLRequest> req(context->CreateRequest(
      GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle));
  req->Start();
  delegate.RunUntilComplete();

  EXPECT_THAT(delegate.request_status(),
              IsError(ERR_LOCAL_NETWORK_PERMISSION_MISSING));
}

TEST_F(URLRequestHttpJobTest, PlatformLocalNetworkAccessDefault_Sync) {
  MockConnect mock_connect(SYNCHRONOUS, ERR_LOCAL_NETWORK_PERMISSION_MISSING);
  StaticSocketDataProvider socket_data;
  socket_data.set_connect_data(mock_connect);

  MockClientSocketFactory socket_factory;
  socket_factory.AddSocketDataProvider(&socket_data);

  auto context_builder = CreateTestURLRequestContextBuilder();
  context_builder->set_client_socket_factory_for_testing(&socket_factory);
  context_builder->DisableHttpCache();
  auto context = context_builder->Build();

  TestDelegate delegate;
  // TestDelegate::OnPlatformLocalNetworkAccessPermissionRequired will call the
  // default implementation when behavior is kDefault.
  delegate.set_platform_network_access_behavior(
      TestDelegate::PlatformNetworkAccessBehavior::kDefault);

  std::unique_ptr<URLRequest> req(context->CreateRequest(
      GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle));
  req->Start();
  delegate.RunUntilComplete();

  EXPECT_THAT(delegate.request_status(),
              IsError(ERR_LOCAL_NETWORK_PERMISSION_MISSING));
}

TEST_F(URLRequestHttpJobTest, PlatformLocalNetworkAccessDefault_Async) {
  MockConnect mock_connect(ASYNC, ERR_LOCAL_NETWORK_PERMISSION_MISSING);
  StaticSocketDataProvider socket_data;
  socket_data.set_connect_data(mock_connect);

  MockClientSocketFactory socket_factory;
  socket_factory.AddSocketDataProvider(&socket_data);

  auto context_builder = CreateTestURLRequestContextBuilder();
  context_builder->set_client_socket_factory_for_testing(&socket_factory);
  context_builder->DisableHttpCache();
  auto context = context_builder->Build();

  TestDelegate delegate;
  delegate.set_platform_network_access_behavior(
      TestDelegate::PlatformNetworkAccessBehavior::kDefault);
  delegate.set_async_platform_local_network_access_decision(true);

  std::unique_ptr<URLRequest> req(context->CreateRequest(
      GURL("http://www.example.com"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle));
  req->Start();
  delegate.RunUntilComplete();

  EXPECT_THAT(delegate.request_status(),
              IsError(ERR_LOCAL_NETWORK_PERMISSION_MISSING));
}

TEST_F(URLRequestHttpJobWithMockSocketsTest,
       TestHttpTimeToFirstByteServerPadding) {
  base::HistogramTester histograms;
  MockWrite writes[] = {MockWrite(kSimpleGetMockWrite)};
  MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                               "Content-Length: 12\r\n\r\n"),
                      MockRead("Test Content")};

  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);
  SSLSocketDataProvider ssl_data(ASYNC, OK);
  ssl_data.ssl_info.server_padding_received = true;
  socket_factory_.AddSSLSocketDataProvider(&ssl_data);

  TestDelegate delegate;
  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("https://www.example.com"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
  histograms.ExpectTotalCount("Net.HttpTimeToFirstByte.ServerPadding", 0);
  histograms.ExpectTotalCount(
      "Net.HttpTimeToFirstByte.ServerPaddingFirstConnectionOnly", 0);

  request->Start();
  delegate.RunUntilComplete();

  EXPECT_THAT(delegate.request_status(), IsOk());
  histograms.ExpectTotalCount("Net.HttpTimeToFirstByte.ServerPadding", 1);
  histograms.ExpectTotalCount(
      "Net.HttpTimeToFirstByte.ServerPaddingFirstConnectionOnly", 1);
}

TEST_F(URLRequestHttpJobWithMockSocketsTest,
       TestHttpTimeToFirstByteServerPaddingNotSent) {
  base::HistogramTester histograms;
  MockWrite writes[] = {MockWrite(kSimpleGetMockWrite)};
  MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                               "Content-Length: 12\r\n\r\n"),
                      MockRead("Test Content")};

  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);
  SSLSocketDataProvider ssl_data(ASYNC, OK);
  socket_factory_.AddSSLSocketDataProvider(&ssl_data);

  TestDelegate delegate;
  std::unique_ptr<URLRequest> request = context_->CreateRequest(
      GURL("https://www.example.com"), DEFAULT_PRIORITY, &delegate,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
  histograms.ExpectTotalCount("Net.HttpTimeToFirstByte.ServerPadding", 0);
  histograms.ExpectTotalCount(
      "Net.HttpTimeToFirstByte.ServerPaddingFirstConnectionOnly", 0);

  request->Start();
  delegate.RunUntilComplete();

  EXPECT_THAT(delegate.request_status(), IsOk());
  histograms.ExpectTotalCount("Net.HttpTimeToFirstByte.ServerPadding", 0);
  histograms.ExpectTotalCount(
      "Net.HttpTimeToFirstByte.ServerPaddingFirstConnectionOnly", 0);
}

TEST_F(URLRequestHttpJobWithMockSocketsTest,
       TestHttpTimeToFirstByteServerPaddingReusedConnection) {
  base::HistogramTester histograms;
  MockWrite writes[] = {
      MockWrite(kSimpleGetMockWrite),
      MockWrite("GET /two HTTP/1.1\r\n"
                "Host: www.example.com\r\n"
                "Connection: keep-alive\r\n"
                "User-Agent: \r\n"
                "Accept-Encoding: gzip, deflate\r\n"
                "Accept-Language: en-us,fr\r\n\r\n"),
  };
  MockRead reads[] = {
      MockRead("HTTP/1.1 200 OK\r\n"
               "Content-Length: 12\r\n\r\n"),
      MockRead("Test Content"),
      MockRead("HTTP/1.1 200 OK\r\n"
               "Content-Length: 12\r\n\r\n"),
      MockRead("Test Content"),
  };

  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);
  SSLSocketDataProvider ssl_data(ASYNC, OK);
  ssl_data.ssl_info.server_padding_received = true;
  socket_factory_.AddSSLSocketDataProvider(&ssl_data);

  // First request: new connection.
  {
    TestDelegate delegate;
    std::unique_ptr<URLRequest> request = context_->CreateRequest(
        GURL("https://www.example.com/"), DEFAULT_PRIORITY, &delegate,
        TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
    request->Start();
    delegate.RunUntilComplete();
    EXPECT_THAT(delegate.request_status(), IsOk());
  }

  histograms.ExpectTotalCount("Net.HttpTimeToFirstByte.ServerPadding", 1);
  histograms.ExpectTotalCount(
      "Net.HttpTimeToFirstByte.ServerPaddingFirstConnectionOnly", 1);

  // Second request: reuses connection.
  {
    TestDelegate delegate;
    std::unique_ptr<URLRequest> request = context_->CreateRequest(
        GURL("https://www.example.com/two"), DEFAULT_PRIORITY, &delegate,
        TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
    request->Start();
    delegate.RunUntilComplete();
    EXPECT_THAT(delegate.request_status(), IsOk());
  }

  histograms.ExpectTotalCount("Net.HttpTimeToFirstByte.ServerPadding", 2);
  histograms.ExpectTotalCount(
      "Net.HttpTimeToFirstByte.ServerPaddingFirstConnectionOnly", 1);
}

TEST_F(URLRequestHttpJobWithMockSocketsTest,
       TestHttpTimeToFirstByteServerPaddingCachedResponse) {
  base::HistogramTester histograms;
  MockWrite writes[] = {MockWrite(kSimpleGetMockWrite)};
  MockRead reads[] = {MockRead("HTTP/1.1 200 OK\r\n"
                               "Cache-Control: max-age=3600\r\n"
                               "Content-Length: 12\r\n\r\n"),
                      MockRead("Test Content")};

  StaticSocketDataProvider socket_data(reads, writes);
  socket_factory_.AddSocketDataProvider(&socket_data);
  SSLSocketDataProvider ssl_data(ASYNC, OK);
  ssl_data.ssl_info.server_padding_received = true;
  socket_factory_.AddSSLSocketDataProvider(&ssl_data);

  // First request: network response, cached.
  {
    TestDelegate delegate;
    std::unique_ptr<URLRequest> request = context_->CreateRequest(
        GURL("https://www.example.com"), DEFAULT_PRIORITY, &delegate,
        TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
    request->Start();
    delegate.RunUntilComplete();
    EXPECT_THAT(delegate.request_status(), IsOk());
    EXPECT_FALSE(request->was_cached());
  }

  histograms.ExpectTotalCount("Net.HttpTimeToFirstByte.ServerPadding", 1);
  histograms.ExpectTotalCount(
      "Net.HttpTimeToFirstByte.ServerPaddingFirstConnectionOnly", 1);

  // Second request: served from cache.
  {
    TestDelegate delegate;
    std::unique_ptr<URLRequest> request = context_->CreateRequest(
        GURL("https://www.example.com"), DEFAULT_PRIORITY, &delegate,
        TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
    request->Start();
    delegate.RunUntilComplete();
    EXPECT_THAT(delegate.request_status(), IsOk());
    EXPECT_TRUE(request->was_cached());
  }

  histograms.ExpectTotalCount("Net.HttpTimeToFirstByte.ServerPadding", 1);
  histograms.ExpectTotalCount(
      "Net.HttpTimeToFirstByte.ServerPaddingFirstConnectionOnly", 1);
}

}  // namespace net

#if BUILDFLAG(IS_ANDROID)
DEFINE_JNI(AndroidNetworkLibraryTestUtil)
#endif
