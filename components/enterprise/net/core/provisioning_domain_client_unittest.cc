// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/net/core/provisioning_domain_client.h"

#include <optional>
#include <string>
#include <utility>

#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "components/enterprise/net/core/features.h"
#include "net/base/load_flags.h"
#include "net/base/net_errors.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace enterprise_net {

namespace {

constexpr char kTestUrl1[] = "https://example.com/.well-known/pvd";
constexpr char kTestAuthHeaderValue[] = "Bearer token123";
constexpr char kTestCustomHeaderKey[] = "x-custom-header";
constexpr char kTestCustomHeaderValue[] = "custom-val";
constexpr char kTestJsonResponse1[] = R"({"identifier": "example.com"})";

class FakeDelegate : public ProvisioningDomainClient::Delegate {
 public:
  net::HttpRequestHeaders extra_headers;

  net::HttpRequestHeaders GetExtraHeaders() const override {
    return extra_headers;
  }
};

class ProvisioningDomainClientTest : public testing::Test {
 protected:
  scoped_refptr<network::SharedURLLoaderFactory> GetURLLoaderFactory() {
    return base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
        &test_url_loader_factory_);
  }

  // Helper method to initiate an HTTP fetch and simulate a network response.
  ProvisioningDomainClientResult FetchWithSimulatedResponse(
      const GURL& url,
      ProvisioningDomainClient::Delegate* delegate,
      const std::optional<std::string>& access_token,
      const std::string& response_body,
      net::HttpStatusCode status_code = net::HTTP_OK) {
    ProvisioningDomainClient client(url, delegate ? delegate : &fake_delegate_,
                                    GetURLLoaderFactory());
    base::test::TestFuture<ProvisioningDomainClientResult> future;

    client.Fetch(access_token, future.GetCallback());

    if (url.is_valid() && test_url_loader_factory_.NumPending() > 0) {
      test_url_loader_factory_.SimulateResponseForPendingRequest(
          url.spec(), response_body, status_code);
    }

    return future.Take();
  }

  void ExpectFetchTimesOutAfter(
      ProvisioningDomainClient& client,
      base::test::TestFuture<ProvisioningDomainClientResult>& future,
      base::TimeDelta remaining_delay,
      base::TimeDelta expected_total_latency,
      base::HistogramTester& histogram_tester) {
    task_environment_.FastForwardBy(remaining_delay - base::Milliseconds(1));
    EXPECT_TRUE(client.is_fetching());
    EXPECT_FALSE(future.IsReady());

    task_environment_.FastForwardBy(base::Milliseconds(1));
    ASSERT_TRUE(future.IsReady());
    ProvisioningDomainClientResult result = future.Take();
    EXPECT_FALSE(client.is_fetching());
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(net::ERR_TIMED_OUT, result.error().net_error);
    EXPECT_EQ(-1, result.error().response_code);

    histogram_tester.ExpectUniqueSample(
        "Enterprise.ProvisioningDomainClient.FetchResult",
        ProvisioningDomainClientFetchResult::kNetError, 1);
    histogram_tester.ExpectUniqueSample(
        "Enterprise.ProvisioningDomainClient.NetError", -net::ERR_TIMED_OUT, 1);
    histogram_tester.ExpectUniqueTimeSample(
        "Enterprise.ProvisioningDomainClient.HttpLatency",
        expected_total_latency, 1);
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  network::TestURLLoaderFactory test_url_loader_factory_;
  FakeDelegate fake_delegate_;
};

TEST_F(ProvisioningDomainClientTest, SuccessfulFetchWithHeaders) {
  base::HistogramTester histogram_tester;
  FakeDelegate delegate;
  delegate.extra_headers.SetHeader(kTestCustomHeaderKey,
                                   kTestCustomHeaderValue);

  ProvisioningDomainClient client(GURL(kTestUrl1), &delegate,
                                  GetURLLoaderFactory());

  base::test::TestFuture<ProvisioningDomainClientResult> future;
  client.Fetch("token123", future.GetCallback());

  EXPECT_TRUE(client.is_fetching());
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());

  const network::ResourceRequest& pending_req =
      test_url_loader_factory_.GetPendingRequest(0)->request;
  EXPECT_EQ(kTestUrl1, pending_req.url.spec());
  EXPECT_TRUE(pending_req.load_flags & net::LOAD_BYPASS_PROXY);
  EXPECT_TRUE(pending_req.load_flags & net::LOAD_DISABLE_CERT_NETWORK_FETCHES);
  EXPECT_EQ(
      kTestAuthHeaderValue,
      pending_req.headers.GetHeader(net::HttpRequestHeaders::kAuthorization)
          .value_or(""));
  EXPECT_EQ(kTestCustomHeaderValue,
            pending_req.headers.GetHeader(kTestCustomHeaderKey).value_or(""));

  task_environment_.AdvanceClock(base::Milliseconds(75));
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      kTestUrl1, kTestJsonResponse1, net::HTTP_OK);

  ProvisioningDomainClientResult result = future.Take();
  EXPECT_FALSE(client.is_fetching());
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(kTestJsonResponse1, *result);
  histogram_tester.ExpectUniqueSample(
      "Enterprise.ProvisioningDomainClient.FetchResult",
      ProvisioningDomainClientFetchResult::kSuccess, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Enterprise.ProvisioningDomainClient.HttpLatency", base::Milliseconds(75),
      1);
}

TEST_F(ProvisioningDomainClientTest, Http201CreatedReturnsSuccess) {
  base::HistogramTester histogram_tester;

  ProvisioningDomainClientResult result = FetchWithSimulatedResponse(
      GURL(kTestUrl1), /*delegate=*/nullptr, /*access_token=*/std::nullopt,
      kTestJsonResponse1, net::HTTP_CREATED);

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(kTestJsonResponse1, *result);
  histogram_tester.ExpectUniqueSample(
      "Enterprise.ProvisioningDomainClient.FetchResult",
      ProvisioningDomainClientFetchResult::kSuccess, 1);
}

TEST_F(ProvisioningDomainClientTest, Http404ErrorWithBodyReturnsError) {
  base::HistogramTester histogram_tester;

  ProvisioningDomainClientResult result = FetchWithSimulatedResponse(
      GURL(kTestUrl1), /*delegate=*/nullptr, /*access_token=*/std::nullopt,
      R"({"error": "not_found"})", net::HTTP_NOT_FOUND);

  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(net::HTTP_NOT_FOUND, result.error().response_code);
  histogram_tester.ExpectUniqueSample(
      "Enterprise.ProvisioningDomainClient.FetchResult",
      ProvisioningDomainClientFetchResult::kHttpError, 1);
  histogram_tester.ExpectUniqueSample(
      "Enterprise.ProvisioningDomainClient.HttpResponseCode", 404, 1);
  histogram_tester.ExpectTotalCount(
      "Enterprise.ProvisioningDomainClient.HttpLatency", 1);
}

TEST_F(ProvisioningDomainClientTest, NetworkErrorReturnsNetError) {
  base::HistogramTester histogram_tester;
  ProvisioningDomainClient client(GURL(kTestUrl1), &fake_delegate_,
                                  GetURLLoaderFactory());

  base::test::TestFuture<ProvisioningDomainClientResult> future;
  client.Fetch(/*access_token=*/std::nullopt, future.GetCallback());

  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  task_environment_.AdvanceClock(base::Milliseconds(40));
  network::URLLoaderCompletionStatus status(net::ERR_CONNECTION_FAILED);
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      GURL(kTestUrl1), status, network::mojom::URLResponseHead::New(), "");

  ProvisioningDomainClientResult result = future.Take();
  EXPECT_FALSE(client.is_fetching());
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(net::ERR_CONNECTION_FAILED, result.error().net_error);
  histogram_tester.ExpectUniqueSample(
      "Enterprise.ProvisioningDomainClient.FetchResult",
      ProvisioningDomainClientFetchResult::kNetError, 1);
  histogram_tester.ExpectUniqueSample(
      "Enterprise.ProvisioningDomainClient.NetError",
      -net::ERR_CONNECTION_FAILED, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Enterprise.ProvisioningDomainClient.HttpLatency", base::Milliseconds(40),
      1);
}

TEST_F(ProvisioningDomainClientTest, Http500RetriesAndSucceeds) {
  base::HistogramTester histogram_tester;
  ProvisioningDomainClient client(GURL(kTestUrl1), &fake_delegate_,
                                  GetURLLoaderFactory());

  base::test::TestFuture<ProvisioningDomainClientResult> future;
  client.Fetch(/*access_token=*/std::nullopt, future.GetCallback());

  // Simulate 500 Internal Server Error for initial request -> triggers retry.
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  task_environment_.AdvanceClock(base::Milliseconds(60));
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      kTestUrl1, "", net::HTTP_INTERNAL_SERVER_ERROR);

  // Retry request is queued in test factory; simulate 200 OK for retry attempt.
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  task_environment_.AdvanceClock(base::Milliseconds(90));
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      kTestUrl1, kTestJsonResponse1, net::HTTP_OK);

  ProvisioningDomainClientResult result = future.Take();
  EXPECT_FALSE(client.is_fetching());
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(kTestJsonResponse1, *result);
  histogram_tester.ExpectUniqueSample(
      "Enterprise.ProvisioningDomainClient.FetchResult",
      ProvisioningDomainClientFetchResult::kSuccess, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Enterprise.ProvisioningDomainClient.HttpLatency",
      base::Milliseconds(150), 1);
}

TEST_F(ProvisioningDomainClientTest, InvalidUrlReturnsErrorImmediately) {
  base::HistogramTester histogram_tester;
  ProvisioningDomainClient client(GURL("invalid_url"), &fake_delegate_,
                                  GetURLLoaderFactory());

  base::test::TestFuture<ProvisioningDomainClientResult> future;
  client.Fetch(/*access_token=*/std::nullopt, future.GetCallback());

  ProvisioningDomainClientResult result = future.Take();
  EXPECT_FALSE(client.is_fetching());
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(net::ERR_INVALID_URL, result.error().net_error);
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());
  histogram_tester.ExpectUniqueSample(
      "Enterprise.ProvisioningDomainClient.FetchResult",
      ProvisioningDomainClientFetchResult::kNetError, 1);
  histogram_tester.ExpectUniqueSample(
      "Enterprise.ProvisioningDomainClient.NetError", -net::ERR_INVALID_URL, 1);
  histogram_tester.ExpectTotalCount(
      "Enterprise.ProvisioningDomainClient.HttpLatency", 0);
}

TEST_F(ProvisioningDomainClientTest, ConcurrentFetchesReuseInFlightRequest) {
  base::HistogramTester histogram_tester;
  ProvisioningDomainClient client(GURL(kTestUrl1), &fake_delegate_,
                                  GetURLLoaderFactory());

  base::test::TestFuture<ProvisioningDomainClientResult> future1;
  base::test::TestFuture<ProvisioningDomainClientResult> future2;

  client.Fetch(/*access_token=*/std::nullopt, future1.GetCallback());

  EXPECT_TRUE(client.is_fetching());
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());

  task_environment_.AdvanceClock(base::Milliseconds(20));

  // Second fetch while first is in progress queues callback without creating
  // another network loader.
  client.Fetch(/*access_token=*/std::nullopt, future2.GetCallback());

  EXPECT_TRUE(client.is_fetching());
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());

  task_environment_.AdvanceClock(base::Milliseconds(55));
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      kTestUrl1, kTestJsonResponse1, net::HTTP_OK);

  ProvisioningDomainClientResult result1 = future1.Take();
  ProvisioningDomainClientResult result2 = future2.Take();

  EXPECT_FALSE(client.is_fetching());
  ASSERT_TRUE(result1.has_value());
  EXPECT_EQ(kTestJsonResponse1, *result1);
  ASSERT_TRUE(result2.has_value());
  EXPECT_EQ(kTestJsonResponse1, *result2);
  histogram_tester.ExpectUniqueTimeSample(
      "Enterprise.ProvisioningDomainClient.HttpLatency", base::Milliseconds(75),
      1);
}

TEST_F(ProvisioningDomainClientTest, CancelDoesNotRecordHttpLatency) {
  base::HistogramTester histogram_tester;
  ProvisioningDomainClient client(GURL(kTestUrl1), &fake_delegate_,
                                  GetURLLoaderFactory());

  bool callback_called = false;
  client.Fetch(
      /*access_token=*/std::nullopt,
      base::BindOnce(
          [](bool* called, ProvisioningDomainClientResult) { *called = true; },
          base::Unretained(&callback_called)));
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());

  task_environment_.AdvanceClock(base::Milliseconds(50));
  client.Cancel();
  EXPECT_FALSE(client.is_fetching());
  EXPECT_FALSE(callback_called);

  // Fast-forwarding past the timeout must not fire `OnFetchTimeout()` or hit
  // `CHECK(fetch_start_time_.has_value())`.
  task_environment_.FastForwardBy(GetPvdFetchTimeout());
  EXPECT_FALSE(callback_called);
  histogram_tester.ExpectTotalCount(
      "Enterprise.ProvisioningDomainClient.FetchResult", 0);
  histogram_tester.ExpectTotalCount(
      "Enterprise.ProvisioningDomainClient.HttpLatency", 0);
}

TEST_F(ProvisioningDomainClientTest, FetchTimesOutWithDefaultAndCustomParam) {
  EXPECT_STREQ("pvd_fetch_timeout", kPvdFetchTimeout.name);

  ProvisioningDomainClient client(GURL(kTestUrl1), &fake_delegate_,
                                  GetURLLoaderFactory());

  // Case 1: Default timeout.
  {
    base::HistogramTester histogram_tester;
    base::test::TestFuture<ProvisioningDomainClientResult> future;
    client.Fetch(/*access_token=*/std::nullopt, future.GetCallback());
    ASSERT_EQ(1, test_url_loader_factory_.NumPending());
    EXPECT_TRUE(client.is_fetching());

    const base::TimeDelta timeout = GetPvdFetchTimeout();
    ExpectFetchTimesOutAfter(client, future, timeout, timeout,
                             histogram_tester);
  }

  // Case 2: Custom `pvd_fetch_timeout` feature param override.
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeatureWithParameters(
        kEnableDynamicRouteFetching, {{kPvdFetchTimeout.name, "5s"}});

    base::HistogramTester histogram_tester;
    base::test::TestFuture<ProvisioningDomainClientResult> future;
    client.Fetch(/*access_token=*/std::nullopt, future.GetCallback());
    ASSERT_EQ(1, test_url_loader_factory_.NumPending());

    ExpectFetchTimesOutAfter(client, future, base::Seconds(5), base::Seconds(5),
                             histogram_tester);
  }

  // Case 3: Non-positive `pvd_fetch_timeout` param falls back to the default.
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeatureWithParameters(
        kEnableDynamicRouteFetching, {{kPvdFetchTimeout.name, "0s"}});

    base::HistogramTester histogram_tester;
    base::test::TestFuture<ProvisioningDomainClientResult> future;
    client.Fetch(/*access_token=*/std::nullopt, future.GetCallback());
    ASSERT_EQ(1, test_url_loader_factory_.NumPending());

    const base::TimeDelta default_timeout = kPvdFetchTimeout.default_value;
    EXPECT_EQ(default_timeout, GetPvdFetchTimeout());
    ExpectFetchTimesOutAfter(client, future, default_timeout, default_timeout,
                             histogram_tester);
  }
}

TEST_F(ProvisioningDomainClientTest, FetchTotalTimeoutBoundsRetriesOnSlow5xx) {
  base::HistogramTester histogram_tester;
  ProvisioningDomainClient client(GURL(kTestUrl1), &fake_delegate_,
                                  GetURLLoaderFactory());

  base::test::TestFuture<ProvisioningDomainClientResult> future;
  client.Fetch(/*access_token=*/std::nullopt, future.GetCallback());
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());

  const base::TimeDelta timeout = GetPvdFetchTimeout();
  const base::TimeDelta first_attempt_elapsed = base::Seconds(8);
  ASSERT_LT(first_attempt_elapsed, timeout);

  // Slow 500 on the first attempt triggers a `SimpleURLLoader` retry; the
  // remaining budget bounds the retry so total duration stays <= `timeout`.
  task_environment_.FastForwardBy(first_attempt_elapsed);
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      kTestUrl1, "", net::HTTP_INTERNAL_SERVER_ERROR);
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  EXPECT_TRUE(client.is_fetching());

  ExpectFetchTimesOutAfter(client, future, timeout - first_attempt_elapsed,
                           timeout, histogram_tester);
}

}  // namespace
}  // namespace enterprise_net
