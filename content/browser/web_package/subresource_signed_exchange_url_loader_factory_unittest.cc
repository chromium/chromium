// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/web_package/subresource_signed_exchange_url_loader_factory.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "content/browser/web_package/prefetched_signed_exchange_cache.h"
#include "content/public/test/browser_task_environment.h"
#include "mojo/public/cpp/system/data_pipe_utils.h"
#include "mojo/public/cpp/system/functions.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_util.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"
#include "services/network/test/test_url_loader_client.h"
#include "storage/browser/blob/blob_data_builder.h"
#include "storage/browser/blob/blob_data_handle.h"
#include "storage/browser/blob/blob_storage_context.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace content {
namespace {

std::unique_ptr<PrefetchedSignedExchangeCacheEntry> CreateCacheEntry(
    const GURL& outer_url,
    const GURL& inner_url,
    storage::BlobStorageContext* blob_context) {
  auto entry = std::make_unique<PrefetchedSignedExchangeCacheEntry>();
  auto status = std::make_unique<network::URLLoaderCompletionStatus>();
  entry->SetCompletionStatus(std::move(status));
  entry->SetOuterUrl(outer_url);
  entry->SetInnerUrl(inner_url);
  auto headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      net::HttpUtil::AssembleRawHeaders(
          "HTTP/1.1 200 OK\nContent-type: application/custom\n\n"));
  auto outer_response = network::mojom::URLResponseHead::New();
  outer_response->headers = headers;
  entry->SetOuterResponse(std::move(outer_response));
  auto header_integrity = std::make_unique<net::SHA256HashValue>();
  entry->SetHeaderIntegrity(std::move(header_integrity));
  auto inner_response = network::mojom::URLResponseHead::New();
  inner_response->headers = headers;
  entry->SetInnerResponse(std::move(inner_response));
  std::unique_ptr<storage::BlobDataHandle> blob_handle =
      blob_context->AddBrokenBlob("broken_uuid", "",
                                  storage::BlobStatus::ERR_OUT_OF_MEMORY);
  entry->SetBlobDataHandle(std::move(blob_handle));
  entry->SetSignatureExpireTime(base::Time::Now() + base::Days(1));
  return entry;
}

// This is a regression test for https://crbug.com/345261068.
// (Note that the repro may require `enable_dangling_raw_ptr_checks` in
// `args.gn`. See also `//docs/dangling_ptr_guide.md`)
TEST(SubresourceSignedExchangeURLLoaderFactoryTest,
     ShortlivedFactoryAndLonglivedLoader) {
  BrowserTaskEnvironment task_environment;
  GURL inner_url("https://foo.com/outer/inner");
  GURL outer_url("https://foo.com/outer");
  auto initiator_origin = url::Origin::Create(GURL("https://foo.com"));

  storage::BlobStorageContext blob_context;
  auto entry = CreateCacheEntry(outer_url, inner_url, &blob_context);

  // Create a `SubresourceSignedExchangeURLLoaderFactory`.
  //
  // `SubresourceSignedExchangeURLLoaderFactory` manages its own lifetime
  // (see `SubresourceSignedExchangeURLLoaderFactory::OnMojoDisconnect`)
  // and therefore a raw `new` is okay and expected below.
  mojo::Remote<network::mojom::URLLoaderFactory> factory;
  new content::SubresourceSignedExchangeURLLoaderFactory(
      factory.BindNewPipeAndPassReceiver(), std::move(entry),
      /* request_initiator_origin_lock = */ initiator_origin);

  // Create a `SignedExchangeInnerResponseURLLoader`.
  mojo::Remote<network::mojom::URLLoader> loader;
  network::TestURLLoaderClient client;
  constexpr int kRequestId = 456;
  network::ResourceRequest request;
  request.url = inner_url;
  request.request_initiator = initiator_origin;
  factory->CreateLoaderAndStart(
      loader.BindNewPipeAndPassReceiver(), kRequestId,
      network::mojom::kURLLoadOptionNone, request, client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  // The essence of the repro for https://crbug.com/345261068 is that the
  // remote to `PrefetchedSignedExchangeCacheEntry` is destroyed before
  // `SignedExchangeInnerResponseURLLoader`.  This is orchestrated by the
  // test steps below:
  factory.reset();
  task_environment.RunUntilIdle();
  loader.reset();
}

TEST(SubresourceSignedExchangeURLLoaderFactoryTest,
     CreateLoaderAndStart_InvalidURL) {
  BrowserTaskEnvironment task_environment;
  GURL inner_url("https://foo.com/outer/inner");
  GURL outer_url("https://foo.com/outer");
  auto initiator_origin = url::Origin::Create(GURL("https://foo.com"));

  storage::BlobStorageContext blob_context;
  auto entry = CreateCacheEntry(outer_url, inner_url, &blob_context);

  mojo::Remote<network::mojom::URLLoaderFactory> factory;
  new content::SubresourceSignedExchangeURLLoaderFactory(
      factory.BindNewPipeAndPassReceiver(), std::move(entry),
      /* request_initiator_origin_lock = */ initiator_origin);

  std::string received_error;
  mojo::ScopedDefaultProcessErrorHandlerForTesting error_handler(
      base::BindLambdaForTesting(
          [&](const std::string& error) { received_error = error; }));

  mojo::Remote<network::mojom::URLLoader> loader;
  network::TestURLLoaderClient client;
  network::ResourceRequest request;
  request.url = GURL("https://attacker.com/fake.json");
  request.request_initiator = initiator_origin;
  factory->CreateLoaderAndStart(
      loader.BindNewPipeAndPassReceiver(), 123,
      network::mojom::kURLLoadOptionNone, request, client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  factory.FlushForTesting();
  EXPECT_EQ(received_error,
            "SubresourceSignedExchangeURLLoaderFactory: "
            "request.url does not match inner_url");
}

TEST(SubresourceSignedExchangeURLLoaderFactoryTest,
     CreateLoaderAndStart_InvalidInitiator) {
  BrowserTaskEnvironment task_environment;
  GURL inner_url("https://foo.com/outer/inner");
  GURL outer_url("https://foo.com/outer");
  auto initiator_origin_lock = url::Origin::Create(GURL("https://foo.com"));

  storage::BlobStorageContext blob_context;
  auto entry = CreateCacheEntry(outer_url, inner_url, &blob_context);

  mojo::Remote<network::mojom::URLLoaderFactory> factory;
  new content::SubresourceSignedExchangeURLLoaderFactory(
      factory.BindNewPipeAndPassReceiver(), std::move(entry),
      /* request_initiator_origin_lock = */ initiator_origin_lock);

  std::string received_error;
  mojo::ScopedDefaultProcessErrorHandlerForTesting error_handler(
      base::BindLambdaForTesting(
          [&](const std::string& error) { received_error = error; }));

  mojo::Remote<network::mojom::URLLoader> loader;
  network::TestURLLoaderClient client;
  network::ResourceRequest request;
  request.url = inner_url;
  // Use a different origin than the lock.
  request.request_initiator = url::Origin::Create(GURL("https://attacker.com"));
  factory->CreateLoaderAndStart(
      loader.BindNewPipeAndPassReceiver(), 123,
      network::mojom::kURLLoadOptionNone, request, client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  factory.FlushForTesting();
  EXPECT_EQ(received_error,
            "SubresourceSignedExchangeURLLoaderFactory: "
            "lock VS initiator mismatch");
}

std::unique_ptr<PrefetchedSignedExchangeCacheEntry> CreateWorkingCacheEntry(
    const GURL& outer_url,
    const GURL& inner_url,
    const std::string& inner_body,
    storage::BlobStorageContext* blob_context,
    std::string_view raw_inner_headers =
        "HTTP/1.1 200 OK\nContent-type: application/custom\n\n",
    std::string_view inner_mime_type = "",
    const std::string& blob_uuid = "working_uuid") {
  auto entry = std::make_unique<PrefetchedSignedExchangeCacheEntry>();
  auto status = std::make_unique<network::URLLoaderCompletionStatus>();
  entry->SetCompletionStatus(std::move(status));
  entry->SetOuterUrl(outer_url);
  entry->SetInnerUrl(inner_url);
  auto outer_headers = base::MakeRefCounted<
      net::HttpResponseHeaders>(net::HttpUtil::AssembleRawHeaders(
      "HTTP/1.1 200 OK\nContent-type: application/signed-exchange;v=b3\n\n"));
  auto outer_response = network::mojom::URLResponseHead::New();
  outer_response->headers = outer_headers;
  entry->SetOuterResponse(std::move(outer_response));
  auto header_integrity = std::make_unique<net::SHA256HashValue>();
  entry->SetHeaderIntegrity(std::move(header_integrity));
  auto inner_headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      net::HttpUtil::AssembleRawHeaders(raw_inner_headers));
  auto inner_response = network::mojom::URLResponseHead::New();
  inner_response->headers = inner_headers;
  if (!inner_mime_type.empty()) {
    inner_response->mime_type = std::string(inner_mime_type);
  }
  inner_response->content_length = static_cast<int64_t>(inner_body.size());
  entry->SetInnerResponse(std::move(inner_response));

  auto builder = std::make_unique<storage::BlobDataBuilder>(blob_uuid);
  builder->AppendDataForTesting(inner_body);
  std::unique_ptr<storage::BlobDataHandle> blob_handle =
      blob_context->AddFinishedBlob(std::move(builder));

  entry->SetBlobDataHandle(std::move(blob_handle));
  entry->SetSignatureExpireTime(base::Time::Now() + base::Days(1));
  return entry;
}

TEST(SubresourceSignedExchangeURLLoaderFactoryTest, CorsBypassViaKNavigate) {
  BrowserTaskEnvironment task_environment;
  GURL inner_url("https://target.com/secret.json");
  GURL outer_url("https://target.com/outer");
  auto attacker_origin = url::Origin::Create(GURL("https://attacker.com"));

  storage::BlobStorageContext blob_context;
  std::string secret_data = "flag{bypass}";
  auto entry =
      CreateWorkingCacheEntry(outer_url, inner_url, secret_data, &blob_context);

  mojo::Remote<network::mojom::URLLoaderFactory> factory;
  new content::SubresourceSignedExchangeURLLoaderFactory(
      factory.BindNewPipeAndPassReceiver(), std::move(entry),
      /*request_initiator_origin_lock=*/attacker_origin);

  std::string received_error;
  mojo::ScopedDefaultProcessErrorHandlerForTesting error_handler(
      base::BindLambdaForTesting(
          [&](const std::string& error) { received_error = error; }));

  mojo::Remote<network::mojom::URLLoader> loader;
  network::TestURLLoaderClient client;
  network::ResourceRequest request;
  request.url = inner_url;
  request.request_initiator = attacker_origin;

  // Using kNavigate bypasses CORS and ORB checks in
  // SignedExchangeInnerResponseURLLoader
  request.mode = network::mojom::RequestMode::kNavigate;

  factory->CreateLoaderAndStart(
      loader.BindNewPipeAndPassReceiver(), 123,
      network::mojom::kURLLoadOptionNone, request, client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  client.RunUntilComplete();

  // The request should be rejected with net::ERR_INVALID_ARGUMENT.
  EXPECT_EQ(net::ERR_INVALID_ARGUMENT, client.completion_status().error_code);

  factory.FlushForTesting();
  EXPECT_EQ(received_error,
            "SubresourceSignedExchangeURLLoaderFactory: "
            "kNavigate mode is forbidden for subresources");
}

TEST(SubresourceSignedExchangeURLLoaderFactoryTest,
     RepeatedCrossOriginNoCorsRequestsPreserveHeaders) {
  BrowserTaskEnvironment task_environment;
  const GURL outer_url("https://distributor.example/data.sxg");
  const GURL inner_url("https://origin-b.example/data.json");
  const auto initiator_a =
      url::Origin::Create(GURL("https://origin-a.example"));
  const auto initiator_b =
      url::Origin::Create(GURL("https://origin-b.example"));
  const std::string json_payload = R"({"key":"sample_data"})";

  storage::BlobStorageContext blob_context;
  auto cache_entry =
      CreateWorkingCacheEntry(outer_url, inner_url, json_payload, &blob_context,
                              "HTTP/1.1 200 OK\n"
                              "Content-Type: application/json\n"
                              "X-Content-Type-Options: nosniff\n"
                              "Content-Security-Policy: default-src 'none'\n"
                              "Vary: cookie\n\n",
                              "application/json", "json_uuid");

  // `SubresourceSignedExchangeURLLoaderFactory` manages its own lifetime via
  // `OnMojoDisconnect`, so raw `new` is expected below.
  mojo::Remote<network::mojom::URLLoaderFactory> cross_origin_factory;
  new SubresourceSignedExchangeURLLoaderFactory(
      cross_origin_factory.BindNewPipeAndPassReceiver(), cache_entry->Clone(),
      /*request_initiator_origin_lock=*/initiator_a);

  mojo::Remote<network::mojom::URLLoaderFactory> cloned_factory;
  cross_origin_factory->Clone(cloned_factory.BindNewPipeAndPassReceiver());

  auto issue_no_cors_request =
      [&](mojo::Remote<network::mojom::URLLoaderFactory>& factory,
          const GURL& url, const url::Origin& initiator,
          network::mojom::RequestDestination destination, int request_id,
          network::TestURLLoaderClient* client, std::string* out_body) {
        mojo::Remote<network::mojom::URLLoader> loader;
        network::ResourceRequest request;
        request.url = url;
        request.request_initiator = initiator;
        request.mode = network::mojom::RequestMode::kNoCors;
        request.destination = destination;

        factory->CreateLoaderAndStart(
            loader.BindNewPipeAndPassReceiver(), request_id,
            network::mojom::kURLLoadOptionNone, request, client->CreateRemote(),
            net::MutableNetworkTrafficAnnotationTag(
                TRAFFIC_ANNOTATION_FOR_TESTS));
        client->RunUntilComplete();
        EXPECT_EQ(net::OK, client->completion_status().error_code);
        ASSERT_TRUE(client->has_received_response());
        ASSERT_TRUE(client->response_head());
        ASSERT_TRUE(client->response_body().is_valid());
        EXPECT_TRUE(mojo::BlockingCopyToString(client->response_body_release(),
                                               out_body));
      };

  // First cross-origin no-cors request (as image) is blocked by ORB and returns
  // a sanitized empty response.
  {
    network::TestURLLoaderClient client;
    std::string received_body;
    ASSERT_NO_FATAL_FAILURE(
        issue_no_cors_request(cross_origin_factory, inner_url, initiator_a,
                              network::mojom::RequestDestination::kImage, 1,
                              &client, &received_body));
    EXPECT_TRUE(client.completion_status().should_report_orb_blocking);
    EXPECT_EQ("", received_body);
    EXPECT_EQ(0, client.response_head()->content_length);
    ASSERT_TRUE(client.response_head()->headers);
    EXPECT_EQ("HTTP/1.1 200 OK",
              client.response_head()->headers->GetStatusLine());
    size_t iter = 0;
    std::string name;
    std::string value;
    EXPECT_FALSE(client.response_head()->headers->EnumerateHeaderLines(
        &iter, &name, &value));
  }

  // Second cross-origin no-cors request (as script) via the cloned factory must
  // still see the intact headers on the factory entry and also be blocked.
  {
    network::TestURLLoaderClient client;
    std::string received_body;
    ASSERT_NO_FATAL_FAILURE(
        issue_no_cors_request(cloned_factory, inner_url, initiator_a,
                              network::mojom::RequestDestination::kScript, 2,
                              &client, &received_body));
    EXPECT_TRUE(client.completion_status().should_report_orb_blocking);
    EXPECT_EQ("", received_body);
    EXPECT_EQ(0, client.response_head()->content_length);
    ASSERT_TRUE(client.response_head()->headers);
    EXPECT_EQ("HTTP/1.1 200 OK",
              client.response_head()->headers->GetStatusLine());
    size_t iter = 0;
    std::string name;
    std::string value;
    EXPECT_FALSE(client.response_head()->headers->EnumerateHeaderLines(
        &iter, &name, &value));
  }

  // The cached entry's inner response headers must remain intact.
  const auto& cached_headers = cache_entry->inner_response()->headers;
  ASSERT_TRUE(cached_headers);
  EXPECT_EQ(cached_headers->GetNormalizedHeader("Content-Type"),
            "application/json");
  EXPECT_EQ(cached_headers->GetNormalizedHeader("X-Content-Type-Options"),
            "nosniff");
  EXPECT_EQ(cached_headers->GetNormalizedHeader("Content-Security-Policy"),
            "default-src 'none'");
  EXPECT_EQ(cached_headers->GetNormalizedHeader("Vary"), "cookie");

  // Same-origin requests using a cloned cache entry continue to receive the
  // full body and headers.
  mojo::Remote<network::mojom::URLLoaderFactory> same_origin_factory;
  new SubresourceSignedExchangeURLLoaderFactory(
      same_origin_factory.BindNewPipeAndPassReceiver(), cache_entry->Clone(),
      /*request_initiator_origin_lock=*/initiator_b);
  {
    network::TestURLLoaderClient client;
    std::string received_body;
    ASSERT_NO_FATAL_FAILURE(
        issue_no_cors_request(same_origin_factory, inner_url, initiator_b,
                              network::mojom::RequestDestination::kEmpty, 3,
                              &client, &received_body));
    EXPECT_FALSE(client.completion_status().should_report_orb_blocking);
    EXPECT_EQ(json_payload, received_body);
    ASSERT_TRUE(client.response_head()->headers);
    EXPECT_EQ(
        client.response_head()->headers->GetNormalizedHeader("Content-Type"),
        "application/json");
    EXPECT_EQ(client.response_head()->headers->GetNormalizedHeader(
                  "X-Content-Type-Options"),
              "nosniff");
  }

  // Benign cross-origin JavaScript subresource requests also continue to
  // succeed across repeated loads.
  const GURL script_url("https://origin-b.example/app.js");
  const std::string script_body = "console.log('sample_data');";
  auto script_entry =
      CreateWorkingCacheEntry(outer_url, script_url, script_body, &blob_context,
                              "HTTP/1.1 200 OK\n"
                              "Content-Type: text/javascript\n"
                              "X-Content-Type-Options: nosniff\n\n",
                              "text/javascript", "script_uuid");

  mojo::Remote<network::mojom::URLLoaderFactory> script_factory;
  new SubresourceSignedExchangeURLLoaderFactory(
      script_factory.BindNewPipeAndPassReceiver(), script_entry->Clone(),
      /*request_initiator_origin_lock=*/initiator_a);
  for (int request_id = 4; request_id <= 5; ++request_id) {
    network::TestURLLoaderClient client;
    std::string received_body;
    ASSERT_NO_FATAL_FAILURE(
        issue_no_cors_request(script_factory, script_url, initiator_a,
                              network::mojom::RequestDestination::kScript,
                              request_id, &client, &received_body));
    EXPECT_FALSE(client.completion_status().should_report_orb_blocking);
    EXPECT_EQ(script_body, received_body);
  }
}

TEST(SubresourceSignedExchangeURLLoaderFactoryTest,
     PrefetchedSignedExchangeCacheEntryCloneDeepCopiesHeaders) {
  BrowserTaskEnvironment task_environment;
  const GURL outer_url("https://distributor.example/data.sxg");
  const GURL inner_url("https://origin-b.example/data.json");

  storage::BlobStorageContext blob_context;
  auto entry = CreateWorkingCacheEntry(outer_url, inner_url,
                                       R"({"key":"value"})", &blob_context,
                                       "HTTP/1.1 200 OK\n"
                                       "Content-Type: application/json\n"
                                       "X-Content-Type-Options: nosniff\n"
                                       "Vary: cookie\n\n",
                                       "application/json", "deep_copy_uuid");

  base::HistogramTester histogram_tester;
  auto cloned_entry = entry->Clone();
  auto cloned_inner_response = entry->CloneInnerResponse();
  histogram_tester.ExpectTotalCount("Net.HttpResponseCode2", 0);

  ASSERT_TRUE(cloned_entry->outer_response()->headers);
  ASSERT_TRUE(cloned_entry->inner_response()->headers);
  ASSERT_TRUE(cloned_inner_response->headers);
  EXPECT_NE(entry->outer_response()->headers.get(),
            cloned_entry->outer_response()->headers.get());
  EXPECT_NE(entry->inner_response()->headers.get(),
            cloned_entry->inner_response()->headers.get());
  EXPECT_NE(entry->inner_response()->headers.get(),
            cloned_inner_response->headers.get());
  EXPECT_TRUE(cloned_entry->outer_response()->headers->StrictlyEquals(
      *entry->outer_response()->headers));
  EXPECT_TRUE(cloned_entry->inner_response()->headers->StrictlyEquals(
      *entry->inner_response()->headers));
  EXPECT_TRUE(cloned_inner_response->headers->StrictlyEquals(
      *entry->inner_response()->headers));

  // Mutating headers on cloned responses must not affect the cached entry.
  cloned_entry->outer_response()->headers->RemoveHeader("Content-Type");
  cloned_entry->inner_response()->headers->RemoveHeader("Content-Type");
  cloned_inner_response->headers->RemoveHeader("Vary");

  EXPECT_EQ(
      entry->outer_response()->headers->GetNormalizedHeader("Content-Type"),
      "application/signed-exchange;v=b3");
  EXPECT_EQ(
      entry->inner_response()->headers->GetNormalizedHeader("Content-Type"),
      "application/json");
  EXPECT_EQ(entry->inner_response()->headers->GetNormalizedHeader("Vary"),
            "cookie");
}

void RunMultipartXByterangesRequest(
    const PrefetchedSignedExchangeCacheEntry& cache_entry,
    const url::Origin& initiator,
    bool expect_flag,
    bool expect_blocked,
    std::string_view expected_body) {
  mojo::Remote<network::mojom::URLLoaderFactory> factory;
  new SubresourceSignedExchangeURLLoaderFactory(
      factory.BindNewPipeAndPassReceiver(), cache_entry.Clone(), initiator);

  mojo::Remote<network::mojom::URLLoader> loader;
  network::TestURLLoaderClient client;
  network::ResourceRequest request;
  request.url = cache_entry.inner_url();
  request.request_initiator = initiator;
  request.mode = network::mojom::RequestMode::kNoCors;
  request.destination = network::mojom::RequestDestination::kEmpty;

  factory->CreateLoaderAndStart(
      loader.BindNewPipeAndPassReceiver(), 1,
      network::mojom::kURLLoadOptionNone, request, client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));
  client.RunUntilComplete();
  ASSERT_EQ(net::OK, client.completion_status().error_code);
  EXPECT_EQ(expect_blocked,
            client.completion_status().should_report_orb_blocking);
  ASSERT_TRUE(client.response_head());
  EXPECT_EQ(expect_flag,
            client.response_head()
                ->would_be_blocked_by_orb_for_multipart_x_byteranges);
  std::string received_body;
  ASSERT_TRUE(mojo::BlockingCopyToString(client.response_body_release(),
                                         &received_body));
  EXPECT_EQ(expected_body, received_body);
}

TEST(SubresourceSignedExchangeURLLoaderFactoryTest,
     MultipartXByterangesWouldBeBlockedFlag) {
  BrowserTaskEnvironment task_environment;
  const GURL outer_url("https://distributor.example/data.sxg");
  const GURL inner_url("https://origin-b.example/data");
  const auto cross_origin =
      url::Origin::Create(GURL("https://origin-a.example"));
  const auto same_origin =
      url::Origin::Create(GURL("https://origin-b.example"));
  const std::string body =
      "\r\n--boundary\r\nContent-Type: text/plain\r\n\r\ndata\r\n--boundary--";

  storage::BlobStorageContext blob_context;
  auto entry = CreateWorkingCacheEntry(
      outer_url, inner_url, body, &blob_context,
      "HTTP/1.1 206 Partial Content\n"
      "Content-Type: multipart/x-byteranges; boundary=boundary\n\n",
      "multipart/x-byteranges", "multipart_uuid");

  // Same-origin completes synchronously inside CrossOriginReadBlockingChecker's
  // constructor before `orb_checker_` is assigned.
  RunMultipartXByterangesRequest(*entry, same_origin, /*expect_flag=*/false,
                                 /*expect_blocked=*/false, body);
  // Cross-origin no-cors multipart/x-byteranges is currently allowed after
  // sniffing, with the UseCounter flag propagated via the checker callback.
  RunMultipartXByterangesRequest(*entry, cross_origin, /*expect_flag=*/true,
                                 /*expect_blocked=*/false, body);

  // Cross-origin no-cors multipart/x-byteranges already blocked by HTML
  // sniffing must not set the would-be-blocked flag.
  auto html_entry = CreateWorkingCacheEntry(
      outer_url, inner_url, "<!DOCTYPE html><html><body>secret</body></html>",
      &blob_context,
      "HTTP/1.1 206 Partial Content\n"
      "Content-Type: multipart/x-byteranges; boundary=boundary\n\n",
      "multipart/x-byteranges", "multipart_html_uuid");
  RunMultipartXByterangesRequest(*html_entry, cross_origin,
                                 /*expect_flag=*/false,
                                 /*expect_blocked=*/true, /*expected_body=*/"");
}

}  // namespace
}  // namespace content
