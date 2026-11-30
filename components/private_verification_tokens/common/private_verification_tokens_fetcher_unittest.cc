// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/private_verification_tokens/common/private_verification_tokens_fetcher.h"

#include <memory>
#include <optional>

#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "components/private_verification_tokens/common/private_verification_tokens_parameters.h"
#include "net/base/net_errors.h"
#include "net/http/http_request_headers.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_url_loader_factory.h"
#include "services/network/test/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace private_verification_tokens {

namespace {

constexpr char kExpectedAcceptHeaderValue[] =
    "application/private-token-response";
constexpr char kExpectedContentTypeHeaderValue[] =
    "application/private-token-request";
constexpr char kIssuerHostHeader[] = "X-Goog-PVT-Issuer-Host";
constexpr char kIssuerPathHeader[] = "X-Goog-PVT-Issuer-Path";
constexpr base::TimeDelta kFetchTimeout = base::Minutes(1);
constexpr char kIssuerServerUrl[] = "http://main.example:8080/issuepvt";
constexpr char kProxyServerUrl[] =
    "https://pvtproxy.googleapis.com/v1:proxyRequest";

class PrivateVerificationTokensFetcherTest : public testing::Test {
 protected:
  void SetUp() override {
    pvt_server_issuer_request_url_ = GURL(kIssuerServerUrl);
    fetcher_ = PrivateVerificationTokensFetcher::Create(
        pvt_server_issuer_request_url_,
        test_url_loader_factory_.GetSafeWeakWrapper()->Clone(),
        MaxResponseBodySize());
    ASSERT_TRUE(fetcher_);
  }

  size_t MaxResponseBodySize() const {
    std::optional<PrivateVerificationTokensParameters> params =
        private_verification_tokens::GetParametersForVersion(1);
    CHECK(params.has_value());
    return params->max_response_body_size;
  }

 public:
  void SetResponse(std::string response,
                   std::string expected_request_body,
                   base::TimeDelta response_delay = base::Seconds(0)) {
    test_url_loader_factory_.SetInterceptor(base::BindLambdaForTesting(
        [this, response, expected_request_body,
         response_delay](const network::ResourceRequest& request) {
          EXPECT_TRUE(request.url.is_valid());
          EXPECT_EQ(request.url, pvt_server_issuer_request_url_);
          EXPECT_EQ(request.method, net::HttpRequestHeaders::kPostMethod);
          EXPECT_EQ(request.credentials_mode,
                    network::mojom::CredentialsMode::kInclude);
          EXPECT_THAT(
              request.headers.GetHeader(net::HttpRequestHeaders::kAccept),
              testing::Optional(std::string(kExpectedAcceptHeaderValue)));
          EXPECT_THAT(
              request.headers.GetHeader(net::HttpRequestHeaders::kContentType),
              testing::Optional(std::string(kExpectedContentTypeHeaderValue)));
          EXPECT_FALSE(request.headers.HasHeader(kIssuerHostHeader));
          EXPECT_FALSE(request.headers.HasHeader(kIssuerPathHeader));
          ASSERT_TRUE(request.request_body);
          const std::string request_body = network::GetUploadData(request);
          EXPECT_EQ(request_body, expected_request_body);
          task_environment_.FastForwardBy(response_delay);
          auto head = network::mojom::URLResponseHead::New();
          test_url_loader_factory_.AddResponse(
              pvt_server_issuer_request_url_, std::move(head), response,
              network::URLLoaderCompletionStatus(net::OK));
        }));
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  network::TestURLLoaderFactory test_url_loader_factory_;
  GURL pvt_server_issuer_request_url_;
  std::unique_ptr<PrivateVerificationTokensFetcher> fetcher_;
};

TEST_F(PrivateVerificationTokensFetcherTest, TryGetTokensSuccess) {
  const std::string request_body = "token-request-bytes";
  const std::string response_body = "token-response-bytes";
  SetResponse(response_body, /*expected_request_body = */ request_body);

  base::test::TestFuture<base::expected<std::string, TryGetTokensResult>>
      future;
  fetcher_->TryGetTokens(request_body, future.GetCallback());
  ASSERT_TRUE(future.Wait());
  const auto& result = future.Get<0>();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result, response_body);
}

TEST_F(PrivateVerificationTokensFetcherTest, EmptyResponse) {
  const std::string request_body = "token-request-bytes";
  const std::string response_body = "";
  SetResponse(response_body, /*expected_request_body = */ request_body);

  base::test::TestFuture<base::expected<std::string, TryGetTokensResult>>
      future;
  fetcher_->TryGetTokens(request_body, future.GetCallback());
  ASSERT_TRUE(future.Wait());
  const auto& result = future.Get<0>();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result, response_body);
}

TEST_F(PrivateVerificationTokensFetcherTest, LargeResponseWithinLimit) {
  const std::string request_body = "token-request-bytes";
  const std::string response_body(MaxResponseBodySize(), 'a');
  SetResponse(response_body, /*expected_request_body = */ request_body);

  base::test::TestFuture<base::expected<std::string, TryGetTokensResult>>
      future;
  fetcher_->TryGetTokens(request_body, future.GetCallback());
  ASSERT_TRUE(future.Wait());
  const auto& result = future.Get<0>();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result, response_body);
}

TEST_F(PrivateVerificationTokensFetcherTest, LargeResponseOverLimit) {
  const std::string request_body = "token-request-bytes";
  const std::string response_body(MaxResponseBodySize() + 1, 'a');
  SetResponse(response_body, /*expected_request_body = */ request_body);

  base::test::TestFuture<base::expected<std::string, TryGetTokensResult>>
      future;
  fetcher_->TryGetTokens(request_body, future.GetCallback());
  ASSERT_TRUE(future.Wait());
  const auto& result = future.Get<0>();
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(result.error().error, TryGetTokensError::kNetNotOk);
  EXPECT_EQ(result.error().network_error_code, net::ERR_INSUFFICIENT_RESOURCES);
}

TEST_F(PrivateVerificationTokensFetcherTest, OutOfMemory) {
  const std::string response_body = "";
  test_url_loader_factory_.SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        auto head = network::mojom::URLResponseHead::New();
        test_url_loader_factory_.AddResponse(
            pvt_server_issuer_request_url_, std::move(head), response_body,
            network::URLLoaderCompletionStatus(net::ERR_OUT_OF_MEMORY));
      }));

  base::test::TestFuture<base::expected<std::string, TryGetTokensResult>>
      future;
  fetcher_->TryGetTokens("", future.GetCallback());
  ASSERT_TRUE(future.Wait());
  const auto& result = future.Get<0>();
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(result.error().error, TryGetTokensError::kNetNotOk);
  EXPECT_EQ(result.error().network_error_code, net::ERR_OUT_OF_MEMORY);
}

TEST_F(PrivateVerificationTokensFetcherTest, DelayedRequestWithinLimit) {
  const std::string request_body = "some-request";
  const std::string response_body = "some-response";
  SetResponse(response_body, request_body,
              /*response_delay=*/kFetchTimeout - base::Seconds(1));

  base::test::TestFuture<base::expected<std::string, TryGetTokensResult>>
      future;
  fetcher_->TryGetTokens(request_body, future.GetCallback());
  ASSERT_TRUE(future.Wait());
  const auto& result = future.Get<0>();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result, response_body);
}

TEST_F(PrivateVerificationTokensFetcherTest, RequestTimeout) {
  const std::string request_body = "some-request";
  const std::string response_body = "some-response";
  SetResponse(response_body, request_body, /*response_delay=*/kFetchTimeout);

  base::test::TestFuture<base::expected<std::string, TryGetTokensResult>>
      future;
  fetcher_->TryGetTokens(request_body, future.GetCallback());
  ASSERT_TRUE(future.Wait());
  const auto& result = future.Get<0>();
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(result.error().error, TryGetTokensError::kNetNotOk);
  EXPECT_EQ(result.error().network_error_code, net::ERR_TIMED_OUT);
}

TEST_F(PrivateVerificationTokensFetcherTest, TrafficAnnotation) {
  base::RunLoop run_loop;
  fetcher_->TryGetTokens(
      "dummy_body",
      base::IgnoreArgs<base::expected<std::string, TryGetTokensResult>>(
          run_loop.QuitClosure()));

  run_loop.Run();
  const std::vector<network::TestURLLoaderFactory::PendingRequest>& pending =
      *test_url_loader_factory_.pending_requests();
  ASSERT_EQ(pending.size(), 1u);

  net::NetworkTrafficAnnotationTag expected_tag =
      net::DefineNetworkTrafficAnnotation(
          "private_verification_tokens_service_get_tokens", "");
  EXPECT_EQ(pending[0].traffic_annotation.unique_id_hash_code,
            expected_tag.unique_id_hash_code);
}

TEST(PrivateVerificationTokensFetcherCreateTest, NullURLLoaderFactory) {
  EXPECT_THAT(PrivateVerificationTokensFetcher::Create(
                  GURL("http://example.com"), nullptr, 0),
              testing::IsNull());
}

TEST(PrivateVerificationTokensFetcherCreateTest, InvalidURL) {
  base::test::TaskEnvironment task_environment;
  network::TestURLLoaderFactory test_url_loader_factory;
  EXPECT_THAT(
      PrivateVerificationTokensFetcher::Create(
          GURL(), test_url_loader_factory.GetSafeWeakWrapper()->Clone(), 0),
      testing::IsNull());
}

TEST_F(PrivateVerificationTokensFetcherTest, TryGetTokensViaProxySuccess) {
  const GURL proxy_url(kProxyServerUrl);
  std::unique_ptr<PrivateVerificationTokensFetcher> proxy_fetcher =
      PrivateVerificationTokensFetcher::CreateForProxy(
          pvt_server_issuer_request_url_, proxy_url,
          test_url_loader_factory_.GetSafeWeakWrapper()->Clone(),
          MaxResponseBodySize());
  ASSERT_TRUE(proxy_fetcher);

  const std::string request_body = "token-request-bytes";
  const std::string response_body = "token-response-bytes";
  test_url_loader_factory_.SetInterceptor(base::BindLambdaForTesting(
      [this, &proxy_url, &request_body,
       &response_body](const network::ResourceRequest& request) {
        EXPECT_TRUE(request.url.is_valid());
        EXPECT_EQ(request.url, proxy_url);
        EXPECT_EQ(request.method, net::HttpRequestHeaders::kPostMethod);
        EXPECT_EQ(request.credentials_mode,
                  network::mojom::CredentialsMode::kOmit);
        EXPECT_THAT(request.headers.GetHeader(net::HttpRequestHeaders::kAccept),
                    testing::Optional(std::string(kExpectedAcceptHeaderValue)));
        EXPECT_THAT(
            request.headers.GetHeader(net::HttpRequestHeaders::kContentType),
            testing::Optional(std::string(kExpectedContentTypeHeaderValue)));
        EXPECT_THAT(request.headers.GetHeader(kIssuerHostHeader),
                    testing::Optional(pvt_server_issuer_request_url_.host()));
        EXPECT_THAT(request.headers.GetHeader(kIssuerPathHeader),
                    testing::Optional(pvt_server_issuer_request_url_.path()));
        ASSERT_TRUE(request.request_body);
        EXPECT_EQ(network::GetUploadData(request), request_body);

        auto head = network::mojom::URLResponseHead::New();
        test_url_loader_factory_.AddResponse(
            proxy_url, std::move(head), response_body,
            network::URLLoaderCompletionStatus(net::OK));
      }));

  base::test::TestFuture<base::expected<std::string, TryGetTokensResult>>
      future;
  proxy_fetcher->TryGetTokens(request_body, future.GetCallback());
  ASSERT_TRUE(future.Wait());
  const auto& result = future.Get<0>();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(), response_body);
}

TEST_F(PrivateVerificationTokensFetcherTest, ProxyTrafficAnnotation) {
  const GURL proxy_url(kProxyServerUrl);
  std::unique_ptr<PrivateVerificationTokensFetcher> proxy_fetcher =
      PrivateVerificationTokensFetcher::CreateForProxy(
          pvt_server_issuer_request_url_, proxy_url,
          test_url_loader_factory_.GetSafeWeakWrapper()->Clone(),
          MaxResponseBodySize());
  ASSERT_TRUE(proxy_fetcher);

  base::RunLoop run_loop;
  proxy_fetcher->TryGetTokens(
      "dummy_body",
      base::IgnoreArgs<base::expected<std::string, TryGetTokensResult>>(
          run_loop.QuitClosure()));

  run_loop.Run();
  const std::vector<network::TestURLLoaderFactory::PendingRequest>& pending =
      *test_url_loader_factory_.pending_requests();
  ASSERT_EQ(pending.size(), 1u);

  net::NetworkTrafficAnnotationTag expected_tag =
      net::DefineNetworkTrafficAnnotation(
          "private_verification_tokens_service_get_proxied_tokens", "");
  EXPECT_EQ(pending[0].traffic_annotation.unique_id_hash_code,
            expected_tag.unique_id_hash_code);
}

TEST_F(PrivateVerificationTokensFetcherTest, TryGetTokensViaProxyNetworkError) {
  const GURL proxy_url(kProxyServerUrl);
  std::unique_ptr<PrivateVerificationTokensFetcher> proxy_fetcher =
      PrivateVerificationTokensFetcher::CreateForProxy(
          pvt_server_issuer_request_url_, proxy_url,
          test_url_loader_factory_.GetSafeWeakWrapper()->Clone(),
          MaxResponseBodySize());
  ASSERT_TRUE(proxy_fetcher);

  const std::string request_body = "token-request-bytes";
  test_url_loader_factory_.SetInterceptor(
      base::BindLambdaForTesting([this, &proxy_url, &request_body](
                                     const network::ResourceRequest& request) {
        EXPECT_EQ(request.url, proxy_url);
        EXPECT_EQ(request.credentials_mode,
                  network::mojom::CredentialsMode::kOmit);
        ASSERT_TRUE(request.request_body);
        EXPECT_EQ(network::GetUploadData(request), request_body);

        auto head = network::mojom::URLResponseHead::New();
        test_url_loader_factory_.AddResponse(
            proxy_url, std::move(head), "",
            network::URLLoaderCompletionStatus(net::ERR_FAILED));
      }));

  base::test::TestFuture<base::expected<std::string, TryGetTokensResult>>
      future;
  proxy_fetcher->TryGetTokens(request_body, future.GetCallback());
  ASSERT_TRUE(future.Wait());
  const auto& result = future.Get<0>();
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(result.error().error, TryGetTokensError::kNetNotOk);
  EXPECT_EQ(result.error().network_error_code, net::ERR_FAILED);
}

TEST(PrivateVerificationTokensFetcherCreateTest, InvalidProxyURL) {
  base::test::TaskEnvironment task_environment;
  network::TestURLLoaderFactory test_url_loader_factory;
  EXPECT_THAT(PrivateVerificationTokensFetcher::CreateForProxy(
                  GURL(kIssuerServerUrl), GURL(),
                  test_url_loader_factory.GetSafeWeakWrapper()->Clone(), 0),
              testing::IsNull());
  EXPECT_THAT(PrivateVerificationTokensFetcher::CreateForProxy(
                  GURL(kIssuerServerUrl), GURL("invalid-url"),
                  test_url_loader_factory.GetSafeWeakWrapper()->Clone(), 0),
              testing::IsNull());
}

TEST(PrivateVerificationTokensFetcherCreateTest,
     ProxyWithMalformedIssuerRequestURL) {
  base::test::TaskEnvironment task_environment;
  network::TestURLLoaderFactory test_url_loader_factory;
  const GURL proxy_url(kProxyServerUrl);

  // Issuer URL with query string should be rejected in proxy mode.
  EXPECT_THAT(PrivateVerificationTokensFetcher::CreateForProxy(
                  GURL("https://issuer.example/issuepvt?foo=bar"), proxy_url,
                  test_url_loader_factory.GetSafeWeakWrapper()->Clone(), 0),
              testing::IsNull());

  // Issuer URL with ref/fragment should be rejected in proxy mode.
  EXPECT_THAT(PrivateVerificationTokensFetcher::CreateForProxy(
                  GURL("https://issuer.example/issuepvt#fragment"), proxy_url,
                  test_url_loader_factory.GetSafeWeakWrapper()->Clone(), 0),
              testing::IsNull());

  // Issuer URL lacking host or path should be rejected in proxy mode.
  EXPECT_THAT(PrivateVerificationTokensFetcher::CreateForProxy(
                  GURL("data:text/plain;base64,SGVsbG8="), proxy_url,
                  test_url_loader_factory.GetSafeWeakWrapper()->Clone(), 0),
              testing::IsNull());
  EXPECT_THAT(PrivateVerificationTokensFetcher::CreateForProxy(
                  GURL("about:blank"), proxy_url,
                  test_url_loader_factory.GetSafeWeakWrapper()->Clone(), 0),
              testing::IsNull());
}

}  // namespace

}  // namespace private_verification_tokens
