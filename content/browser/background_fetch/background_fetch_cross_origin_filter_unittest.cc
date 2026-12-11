// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/background_fetch/background_fetch_cross_origin_filter.h"

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/memory/scoped_refptr.h"
#include "base/time/time.h"
#include "content/browser/background_fetch/background_fetch_request_info.h"
#include "content/public/browser/background_fetch_response.h"
#include "content/public/test/browser_task_environment.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#include "net/http/http_version.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/fetch/fetch_api_request.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace content {
namespace {

constexpr char kFirstOrigin[] = "https://example.com";
constexpr char kFirstOriginFile[] = "https://example.com/cat.jpg";
constexpr char kSecondOriginFile[] = "https://chrome.com/cat.jpg";

constexpr char kAccessControlAllowOriginHeaderName[] =
    "Access-Control-Allow-Origin";
constexpr char kAccessControlAllowOriginHeader[] =
    "access-control-allow-origin";
constexpr char kAccessControlAllowCredentialsHeader[] =
    "access-control-allow-credentials";
constexpr char kContentRangeHeader[] = "Content-Range";
constexpr char kContentRangeKey[] = "content-range";
constexpr char kContinuationContentRange[] = "bytes 5-9/10";
constexpr char kInitialHeaderName[] = "X-Initial";
constexpr char kInitialHeaderKey[] = "x-initial";
constexpr char kInitialHeaderValue[] = "1";

}  // namespace

class BackgroundFetchCrossOriginFilterTest : public ::testing::Test {
 public:
  BackgroundFetchCrossOriginFilterTest()
      : task_environment_(BrowserTaskEnvironment::REAL_IO_THREAD),
        source_(url::Origin::Create(GURL(kFirstOrigin))) {}

  BackgroundFetchCrossOriginFilterTest(
      const BackgroundFetchCrossOriginFilterTest&) = delete;
  BackgroundFetchCrossOriginFilterTest& operator=(
      const BackgroundFetchCrossOriginFilterTest&) = delete;

  ~BackgroundFetchCrossOriginFilterTest() override = default;

  // Creates a BackgroundFetchRequestInfo instance filled with the information
  // required for the cross-origin filter to work. This method takes a
  // |response_url| and an initializer list for key => value header pairs.
  scoped_refptr<BackgroundFetchRequestInfo> CreateRequestInfo(
      const char* response_url,
      std::initializer_list<
          typename std::map<std::string, std::string>::value_type>
          response_headers,
      bool allow_credentials = false) {
    scoped_refptr<BackgroundFetchRequestInfo> request_info =
        base::MakeRefCounted<BackgroundFetchRequestInfo>(
            0 /* request_info */, blink::mojom::FetchAPIRequest::New(),
            /* has_request_body= */ false);

    request_info->response_headers_ = response_headers;
    request_info->url_chain_ = {GURL(response_url)};
    if (allow_credentials) {
      request_info->fetch_request()->credentials_mode =
          network::mojom::CredentialsMode::kInclude;
    } else {
      request_info->fetch_request()->credentials_mode =
          network::mojom::CredentialsMode::kSameOrigin;
    }

    return request_info;
  }

  scoped_refptr<BackgroundFetchRequestInfo> CreateEmptyRequestInfo(
      int request_index = 0) {
    return base::MakeRefCounted<BackgroundFetchRequestInfo>(
        request_index, blink::mojom::FetchAPIRequest::New(),
        /*request_body_size=*/0);
  }

  std::unique_ptr<BackgroundFetchResult> MakeCompletedResult(
      std::vector<GURL> url_chain,
      scoped_refptr<net::HttpResponseHeaders> headers,
      uint64_t file_size = 10) {
    return std::make_unique<BackgroundFetchResult>(
        std::make_unique<BackgroundFetchResponse>(std::move(url_chain),
                                                  std::move(headers)),
        base::Time::Now(), base::FilePath(), file_size);
  }

 protected:
  BrowserTaskEnvironment task_environment_;  // Must be first member.

  url::Origin source_;
};

TEST_F(BackgroundFetchCrossOriginFilterTest, SameOrigin) {
  auto same_origin_response = CreateRequestInfo(kFirstOriginFile, {});

  BackgroundFetchCrossOriginFilter filter(source_, *same_origin_response);
  EXPECT_TRUE(filter.CanPopulateBody());
}

TEST_F(BackgroundFetchCrossOriginFilterTest, CrossOrigin) {
  auto cross_origin_response = CreateRequestInfo(kSecondOriginFile, {});

  BackgroundFetchCrossOriginFilter filter(source_, *cross_origin_response);
  EXPECT_FALSE(filter.CanPopulateBody());
}

TEST_F(BackgroundFetchCrossOriginFilterTest, CrossOriginAllowAllOrigins) {
  auto cross_origin_response = CreateRequestInfo(
      kSecondOriginFile, {{kAccessControlAllowOriginHeader, "*"}});

  BackgroundFetchCrossOriginFilter filter(source_, *cross_origin_response);
  EXPECT_TRUE(filter.CanPopulateBody());
}

TEST_F(BackgroundFetchCrossOriginFilterTest, CrossOriginAllowSpecificOrigin) {
  // With a single origin in the Access-Control-Allow-Origin header.
  {
    auto cross_origin_response = CreateRequestInfo(
        kSecondOriginFile, {{kAccessControlAllowOriginHeader, kFirstOrigin}});

    BackgroundFetchCrossOriginFilter filter(source_, *cross_origin_response);
    EXPECT_TRUE(filter.CanPopulateBody());
  }

  // With multiple origins in the Access-Control-Allow-Origin header.
  {
    const char kOriginList[] =
        "https://foo.com, https://example.com, https://bar.com:1500";

    auto cross_origin_response = CreateRequestInfo(
        kSecondOriginFile, {{kAccessControlAllowOriginHeader, kOriginList}});

    BackgroundFetchCrossOriginFilter filter(source_, *cross_origin_response);
    EXPECT_TRUE(filter.CanPopulateBody());
  }

  // With an invalid value included in the Access-Control-Allow-Origin header.
  {
    const char kOriginList[] =
        "https://foo.com, https://example.com, INVALID, https://bar.com:1500";

    auto cross_origin_response = CreateRequestInfo(
        kSecondOriginFile, {{kAccessControlAllowOriginHeader, kOriginList}});

    BackgroundFetchCrossOriginFilter filter(source_, *cross_origin_response);
    EXPECT_FALSE(filter.CanPopulateBody());
  }
}

TEST_F(BackgroundFetchCrossOriginFilterTest, CrossOriginCredentials) {
  // 1: No headers.
  {
    auto request =
        CreateRequestInfo(kSecondOriginFile, {}, /*include_credentials=*/true);
    BackgroundFetchCrossOriginFilter filter(source_, *request);
    EXPECT_FALSE(filter.CanPopulateBody());
  }

  // 2: Valid request.
  {
    auto request =
        CreateRequestInfo(kSecondOriginFile,
                          {{kAccessControlAllowOriginHeader, kFirstOrigin},
                           {kAccessControlAllowCredentialsHeader, "true"}},
                          /*include_credentials=*/true);
    BackgroundFetchCrossOriginFilter filter(source_, *request);
    EXPECT_TRUE(filter.CanPopulateBody());
  }

  // 3: Missing ACAO Header.
  {
    auto request = CreateRequestInfo(
        kSecondOriginFile, {{kAccessControlAllowCredentialsHeader, "true"}},
        /*include_credentials=*/true);
    BackgroundFetchCrossOriginFilter filter(source_, *request);
    EXPECT_FALSE(filter.CanPopulateBody());
  }

  // 4: Missing ACAC header.
  {
    auto request = CreateRequestInfo(
        kSecondOriginFile, {{kAccessControlAllowOriginHeader, kFirstOrigin}},
        /*include_credentials=*/true);
    BackgroundFetchCrossOriginFilter filter(source_, *request);
    EXPECT_FALSE(filter.CanPopulateBody());
  }

  // 5: ACAO any origin.
  {
    auto request =
        CreateRequestInfo(kSecondOriginFile,
                          {{kAccessControlAllowOriginHeader, "*"},
                           {kAccessControlAllowCredentialsHeader, "true"}},
                          /*include_credentials=*/true);
    BackgroundFetchCrossOriginFilter filter(source_, *request);
    EXPECT_FALSE(filter.CanPopulateBody());
  }
}

TEST_F(BackgroundFetchCrossOriginFilterTest,
       SetResultRefreshesResponseHeadersOnRetry) {
  scoped_refptr<BackgroundFetchRequestInfo> request_info =
      base::MakeRefCounted<BackgroundFetchRequestInfo>(
          /*request_index=*/0, blink::mojom::FetchAPIRequest::New(),
          /*request_body_size=*/0);

  auto initial_headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      "HTTP/1.1 405 Method Not Allowed");
  initial_headers->SetHeader(kAccessControlAllowOriginHeaderName, "*");
  request_info->PopulateWithResponse(std::make_unique<BackgroundFetchResponse>(
      std::vector<GURL>{GURL(kSecondOriginFile)}, initial_headers));
  EXPECT_TRUE(BackgroundFetchCrossOriginFilter(source_, *request_info)
                  .CanPopulateBody());

  const GURL kRetryOriginFile("https://other.example.org/cat.jpg");
  auto retry_headers =
      base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
  auto retry_response = std::make_unique<BackgroundFetchResponse>(
      std::vector<GURL>{kRetryOriginFile}, retry_headers);
  auto result = std::make_unique<BackgroundFetchResult>(
      std::move(retry_response), base::Time::Now(), base::FilePath(),
      /*file_size=*/10);
  request_info->SetResult(std::move(result));

  EXPECT_EQ(200, request_info->GetResponseCode());
  EXPECT_EQ(std::vector<GURL>{kRetryOriginFile}, request_info->GetURLChain());
  EXPECT_FALSE(request_info->GetResponseHeaders().contains(
      kAccessControlAllowOriginHeader));
  EXPECT_FALSE(BackgroundFetchCrossOriginFilter(source_, *request_info)
                   .CanPopulateBody());

  // Calling SetResult() with null headers preserves existing response metadata.
  scoped_refptr<BackgroundFetchRequestInfo> preserved_request =
      base::MakeRefCounted<BackgroundFetchRequestInfo>(
          /*request_index=*/1, blink::mojom::FetchAPIRequest::New(),
          /*request_body_size=*/0);
  preserved_request->PopulateWithResponse(
      std::make_unique<BackgroundFetchResponse>(
          std::vector<GURL>{GURL(kSecondOriginFile)}, initial_headers));
  auto null_header_response = std::make_unique<BackgroundFetchResponse>(
      std::vector<GURL>{}, /*headers=*/nullptr);
  preserved_request->SetResult(std::make_unique<BackgroundFetchResult>(
      std::move(null_header_response), base::Time::Now(), base::FilePath(),
      /*file_size=*/0));
  EXPECT_EQ(405, preserved_request->GetResponseCode());
  EXPECT_TRUE(preserved_request->GetResponseHeaders().contains(
      kAccessControlAllowOriginHeader));
  EXPECT_EQ(std::vector<GURL>{GURL(kSecondOriginFile)},
            preserved_request->GetURLChain());
}

TEST_F(BackgroundFetchCrossOriginFilterTest,
       SetResultPreservesInitialResponseOnSameUrlPartialResume) {
  const GURL initial_url(kSecondOriginFile);

  // When the initial 200 response had headers, a compatible 206 resume on the
  // same URL chain preserves the original status code and headers.
  {
    scoped_refptr<BackgroundFetchRequestInfo> request_info =
        CreateEmptyRequestInfo(/*request_index=*/0);
    auto initial_headers =
        net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
            .AddHeader(kAccessControlAllowOriginHeaderName, "*")
            .AddHeader(kInitialHeaderName, kInitialHeaderValue)
            .Build();
    request_info->PopulateWithResponse(
        std::make_unique<BackgroundFetchResponse>(
            std::vector<GURL>{initial_url}, initial_headers));

    auto partial_headers_with_acao =
        net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                          "206 Partial Content")
            .AddHeader(kContentRangeHeader, kContinuationContentRange)
            .AddHeader(kAccessControlAllowOriginHeaderName, "*")
            .Build();
    request_info->SetResult(
        MakeCompletedResult({initial_url}, partial_headers_with_acao));

    EXPECT_EQ(request_info->GetResponseCode(), net::HTTP_OK);
    EXPECT_EQ(request_info->GetURLChain(), std::vector<GURL>{initial_url});
    EXPECT_THAT(request_info->GetResponseHeaders(),
                testing::UnorderedElementsAre(
                    testing::Pair(kAccessControlAllowOriginHeader, "*"),
                    testing::Pair(kInitialHeaderKey, kInitialHeaderValue)));
    EXPECT_FALSE(request_info->GetResponseHeaders().contains(kContentRangeKey));
    EXPECT_TRUE(BackgroundFetchCrossOriginFilter(source_, *request_info)
                    .CanPopulateBody());
  }

  // Even when the initial 200 response had no header lines, a 206 resume on
  // the same URL chain must still preserve the 200 status code.
  {
    scoped_refptr<BackgroundFetchRequestInfo> request_info =
        CreateEmptyRequestInfo(/*request_index=*/1);
    auto headerless_ok =
        net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
            .Build();
    request_info->PopulateWithResponse(
        std::make_unique<BackgroundFetchResponse>(
            std::vector<GURL>{initial_url}, headerless_ok));

    auto partial_headers =
        net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                          "206 Partial Content")
            .AddHeader(kContentRangeHeader, kContinuationContentRange)
            .Build();
    request_info->SetResult(
        MakeCompletedResult({initial_url}, partial_headers));

    EXPECT_EQ(request_info->GetResponseCode(), net::HTTP_OK);
    EXPECT_EQ(request_info->GetURLChain(), std::vector<GURL>{initial_url});
    EXPECT_TRUE(request_info->GetResponseHeaders().empty());
  }
}

TEST_F(BackgroundFetchCrossOriginFilterTest,
       SetResultRefreshesResponseOnPartialResponseWithChangedUrlChain) {
  const GURL initial_url(kSecondOriginFile);
  const GURL redirected_url("https://other.example.org/secret.jpg");

  scoped_refptr<BackgroundFetchRequestInfo> request_info =
      CreateEmptyRequestInfo();

  auto initial_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader(kAccessControlAllowOriginHeaderName, "*")
          .AddHeader(kInitialHeaderName, kInitialHeaderValue)
          .Build();
  request_info->PopulateWithResponse(std::make_unique<BackgroundFetchResponse>(
      std::vector<GURL>{initial_url}, initial_headers));
  EXPECT_TRUE(BackgroundFetchCrossOriginFilter(source_, *request_info)
                  .CanPopulateBody());

  auto partial_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                        "206 Partial Content")
          .AddHeader(kContentRangeHeader, kContinuationContentRange)
          .AddHeader(kAccessControlAllowOriginHeaderName, "*")
          .Build();
  request_info->SetResult(
      MakeCompletedResult({initial_url, redirected_url}, partial_headers));

  EXPECT_EQ(request_info->GetResponseCode(), net::HTTP_PARTIAL_CONTENT);
  EXPECT_EQ(request_info->GetURLChain(),
            (std::vector<GURL>{initial_url, redirected_url}));
  EXPECT_FALSE(request_info->GetResponseHeaders().contains(kInitialHeaderKey));
  EXPECT_THAT(request_info->GetResponseHeaders(),
              testing::UnorderedElementsAre(
                  testing::Pair(kAccessControlAllowOriginHeader, "*"),
                  testing::Pair(kContentRangeKey, kContinuationContentRange)));
}

TEST_F(BackgroundFetchCrossOriginFilterTest,
       SetResultPopulatesPartialResponseWhenNoInitialResponse) {
  const GURL initial_url(kSecondOriginFile);

  // When no initial response was recorded before a browser restart, a partial
  // continuation response populates the status code, headers, and URL chain.
  {
    scoped_refptr<BackgroundFetchRequestInfo> request_info =
        CreateEmptyRequestInfo(/*request_index=*/0);

    auto partial_headers =
        net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                          "206 Partial Content")
            .AddHeader(kContentRangeHeader, kContinuationContentRange)
            .Build();
    request_info->SetResult(
        MakeCompletedResult({initial_url}, partial_headers));

    EXPECT_EQ(request_info->GetResponseCode(), net::HTTP_PARTIAL_CONTENT);
    EXPECT_EQ(request_info->GetURLChain(), std::vector<GURL>{initial_url});
    EXPECT_THAT(request_info->GetResponseHeaders(),
                testing::UnorderedElementsAre(testing::Pair(
                    kContentRangeKey, kContinuationContentRange)));
  }

  // When no initial response was recorded and SetResult() receives null
  // headers with a non-empty URL chain, the URL chain is still populated
  // while the response code remains 0.
  {
    scoped_refptr<BackgroundFetchRequestInfo> request_info =
        CreateEmptyRequestInfo(/*request_index=*/1);

    request_info->SetResult(MakeCompletedResult(
        {initial_url}, /*headers=*/nullptr, /*file_size=*/0));

    EXPECT_EQ(request_info->GetResponseCode(), 0);
    EXPECT_EQ(request_info->GetURLChain(), std::vector<GURL>{initial_url});
    EXPECT_TRUE(request_info->GetResponseHeaders().empty());
  }
}

TEST_F(BackgroundFetchCrossOriginFilterTest,
       SetResultRefreshesResponseOnSameUrlPartialRestartFromZero) {
  static constexpr char kFullRestartContentRange[] = "bytes 0-9/10";
  const GURL initial_url(kSecondOriginFile);
  scoped_refptr<BackgroundFetchRequestInfo> request_info =
      CreateEmptyRequestInfo();

  auto initial_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader(kAccessControlAllowOriginHeaderName, "*")
          .AddHeader(kInitialHeaderName, kInitialHeaderValue)
          .Build();
  request_info->PopulateWithResponse(std::make_unique<BackgroundFetchResponse>(
      std::vector<GURL>{initial_url}, initial_headers));
  EXPECT_TRUE(BackgroundFetchCrossOriginFilter(source_, *request_info)
                  .CanPopulateBody());

  auto partial_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                        "206 Partial Content")
          .AddHeader(kContentRangeHeader, kFullRestartContentRange)
          .AddHeader(kAccessControlAllowOriginHeaderName, "*")
          .Build();
  request_info->SetResult(MakeCompletedResult({initial_url}, partial_headers));

  EXPECT_EQ(request_info->GetResponseCode(), net::HTTP_PARTIAL_CONTENT);
  EXPECT_EQ(request_info->GetURLChain(), std::vector<GURL>{initial_url});
  EXPECT_FALSE(request_info->GetResponseHeaders().contains(kInitialHeaderKey));
  EXPECT_THAT(request_info->GetResponseHeaders(),
              testing::UnorderedElementsAre(
                  testing::Pair(kAccessControlAllowOriginHeader, "*"),
                  testing::Pair(kContentRangeKey, kFullRestartContentRange)));
}

TEST_F(BackgroundFetchCrossOriginFilterTest,
       SetResultRefreshesResponseOnSameUrlPartialResponseAfterErrorStatus) {
  const GURL initial_url(kSecondOriginFile);
  scoped_refptr<BackgroundFetchRequestInfo> request_info =
      CreateEmptyRequestInfo();

  auto initial_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "404 Not Found")
          .AddHeader(kAccessControlAllowOriginHeaderName, "*")
          .AddHeader(kInitialHeaderName, kInitialHeaderValue)
          .Build();
  request_info->PopulateWithResponse(std::make_unique<BackgroundFetchResponse>(
      std::vector<GURL>{initial_url}, initial_headers));
  EXPECT_TRUE(BackgroundFetchCrossOriginFilter(source_, *request_info)
                  .CanPopulateBody());

  auto partial_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                        "206 Partial Content")
          .AddHeader(kContentRangeHeader, kContinuationContentRange)
          .AddHeader(kAccessControlAllowOriginHeaderName, "*")
          .Build();
  request_info->SetResult(MakeCompletedResult({initial_url}, partial_headers));

  EXPECT_EQ(request_info->GetResponseCode(), net::HTTP_PARTIAL_CONTENT);
  EXPECT_EQ(request_info->GetURLChain(), std::vector<GURL>{initial_url});
  EXPECT_FALSE(request_info->GetResponseHeaders().contains(kInitialHeaderKey));
  EXPECT_THAT(request_info->GetResponseHeaders(),
              testing::UnorderedElementsAre(
                  testing::Pair(kAccessControlAllowOriginHeader, "*"),
                  testing::Pair(kContentRangeKey, kContinuationContentRange)));
}

TEST_F(BackgroundFetchCrossOriginFilterTest,
       SetResultRefreshesResponseOnSameUrlPartialContentWithoutContentRange) {
  static constexpr char kNoRangeHeaderName[] = "X-No-Range-206";
  static constexpr char kNoRangeHeaderKey[] = "x-no-range-206";
  static constexpr char kNoRangeHeaderValue[] = "1";

  const GURL initial_url(kSecondOriginFile);
  scoped_refptr<BackgroundFetchRequestInfo> request_info =
      CreateEmptyRequestInfo();

  auto initial_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader(kAccessControlAllowOriginHeaderName, "*")
          .AddHeader(kInitialHeaderName, kInitialHeaderValue)
          .Build();
  request_info->PopulateWithResponse(std::make_unique<BackgroundFetchResponse>(
      std::vector<GURL>{initial_url}, initial_headers));
  EXPECT_TRUE(BackgroundFetchCrossOriginFilter(source_, *request_info)
                  .CanPopulateBody());

  auto partial_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                        "206 Partial Content")
          .AddHeader(kAccessControlAllowOriginHeaderName, "*")
          .AddHeader(kNoRangeHeaderName, kNoRangeHeaderValue)
          .Build();
  request_info->SetResult(MakeCompletedResult({initial_url}, partial_headers));

  EXPECT_EQ(request_info->GetResponseCode(), net::HTTP_PARTIAL_CONTENT);
  EXPECT_EQ(request_info->GetURLChain(), std::vector<GURL>{initial_url});
  EXPECT_FALSE(request_info->GetResponseHeaders().contains(kInitialHeaderKey));
  EXPECT_THAT(request_info->GetResponseHeaders(),
              testing::UnorderedElementsAre(
                  testing::Pair(kAccessControlAllowOriginHeader, "*"),
                  testing::Pair(kNoRangeHeaderKey, kNoRangeHeaderValue)));
}

TEST_F(BackgroundFetchCrossOriginFilterTest,
       SetResultPreservesUrlChainWhenRefreshedResponseHasEmptyUrlChain) {
  static constexpr char kMarkerHeaderName[] = "X-Refreshed-404";
  static constexpr char kMarkerHeaderKey[] = "x-refreshed-404";
  static constexpr char kMarkerHeaderValue[] = "1";

  const GURL initial_url(kSecondOriginFile);
  scoped_refptr<BackgroundFetchRequestInfo> request_info =
      CreateEmptyRequestInfo();

  auto initial_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader(kAccessControlAllowOriginHeaderName, "*")
          .Build();
  request_info->PopulateWithResponse(std::make_unique<BackgroundFetchResponse>(
      std::vector<GURL>{initial_url}, initial_headers));
  EXPECT_TRUE(BackgroundFetchCrossOriginFilter(source_, *request_info)
                  .CanPopulateBody());

  auto not_found_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "404 Not Found")
          .AddHeader(kMarkerHeaderName, kMarkerHeaderValue)
          .Build();
  request_info->SetResult(
      MakeCompletedResult(/*url_chain=*/{}, not_found_headers));

  EXPECT_EQ(request_info->GetURLChain(), std::vector<GURL>{initial_url});
  EXPECT_EQ(request_info->GetResponseCode(), net::HTTP_NOT_FOUND);
  EXPECT_FALSE(request_info->GetResponseHeaders().contains(
      kAccessControlAllowOriginHeader));
  EXPECT_THAT(request_info->GetResponseHeaders(),
              testing::UnorderedElementsAre(
                  testing::Pair(kMarkerHeaderKey, kMarkerHeaderValue)));
  EXPECT_FALSE(BackgroundFetchCrossOriginFilter(source_, *request_info)
                   .CanPopulateBody());
}

TEST_F(BackgroundFetchCrossOriginFilterTest,
       SetResultRefreshesResponseOnPartialContinuationWithEmptyUrlChain) {
  const GURL initial_url(kSecondOriginFile);
  scoped_refptr<BackgroundFetchRequestInfo> request_info =
      CreateEmptyRequestInfo();

  auto initial_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader(kAccessControlAllowOriginHeaderName, "*")
          .AddHeader(kInitialHeaderName, kInitialHeaderValue)
          .Build();
  request_info->PopulateWithResponse(std::make_unique<BackgroundFetchResponse>(
      std::vector<GURL>{initial_url}, initial_headers));
  EXPECT_TRUE(BackgroundFetchCrossOriginFilter(source_, *request_info)
                  .CanPopulateBody());

  auto partial_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                        "206 Partial Content")
          .AddHeader(kContentRangeHeader, kContinuationContentRange)
          .AddHeader(kAccessControlAllowOriginHeaderName, "*")
          .Build();
  request_info->SetResult(
      MakeCompletedResult(/*url_chain=*/{}, partial_headers));

  EXPECT_EQ(request_info->GetURLChain(), std::vector<GURL>{initial_url});
  EXPECT_EQ(request_info->GetResponseCode(), net::HTTP_PARTIAL_CONTENT);
  EXPECT_FALSE(request_info->GetResponseHeaders().contains(kInitialHeaderKey));
  EXPECT_THAT(request_info->GetResponseHeaders(),
              testing::UnorderedElementsAre(
                  testing::Pair(kAccessControlAllowOriginHeader, "*"),
                  testing::Pair(kContentRangeKey, kContinuationContentRange)));
}

TEST_F(BackgroundFetchCrossOriginFilterTest,
       SetResultResetsMetadataWhenUrlChainChangesWithNullHeaders) {
  const GURL initial_url(kSecondOriginFile);
  const GURL changed_url("https://other.example.org/cat.jpg");
  scoped_refptr<BackgroundFetchRequestInfo> request_info =
      CreateEmptyRequestInfo();

  auto initial_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader(kAccessControlAllowOriginHeaderName, "*")
          .Build();
  request_info->PopulateWithResponse(std::make_unique<BackgroundFetchResponse>(
      std::vector<GURL>{initial_url}, initial_headers));
  EXPECT_TRUE(BackgroundFetchCrossOriginFilter(source_, *request_info)
                  .CanPopulateBody());

  request_info->SetResult(
      MakeCompletedResult({changed_url}, /*headers=*/nullptr, /*file_size=*/0));

  EXPECT_EQ(request_info->GetURLChain(), std::vector<GURL>{changed_url});
  EXPECT_EQ(request_info->GetResponseCode(), 0);
  EXPECT_TRUE(request_info->GetResponseText().empty());
  EXPECT_TRUE(request_info->GetResponseHeaders().empty());
  EXPECT_FALSE(BackgroundFetchCrossOriginFilter(source_, *request_info)
                   .CanPopulateBody());
}

TEST_F(BackgroundFetchCrossOriginFilterTest,
       SetResultRefreshesResponseOnIncompatibleSameUrlPartialContinuation) {
  const GURL initial_url(kSecondOriginFile);

  // Case 1: Same-URL 206 continuation drops Access-Control-Allow-Origin.
  {
    scoped_refptr<BackgroundFetchRequestInfo> request_info =
        CreateEmptyRequestInfo(/*request_index=*/0);
    auto initial_headers =
        net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
            .AddHeader(kAccessControlAllowOriginHeaderName, "*")
            .Build();
    request_info->PopulateWithResponse(
        std::make_unique<BackgroundFetchResponse>(
            std::vector<GURL>{initial_url}, initial_headers));
    EXPECT_TRUE(BackgroundFetchCrossOriginFilter(source_, *request_info)
                    .CanPopulateBody());

    auto partial_headers =
        net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                          "206 Partial Content")
            .AddHeader(kContentRangeHeader, kContinuationContentRange)
            .Build();
    request_info->SetResult(
        MakeCompletedResult({initial_url}, partial_headers));

    EXPECT_EQ(request_info->GetResponseCode(), net::HTTP_PARTIAL_CONTENT);
    EXPECT_FALSE(request_info->GetResponseHeaders().contains(
        kAccessControlAllowOriginHeader));
    EXPECT_FALSE(BackgroundFetchCrossOriginFilter(source_, *request_info)
                     .CanPopulateBody());
  }

  // Case 2: Same-URL 206 continuation changes Access-Control-Allow-Credentials.
  {
    scoped_refptr<BackgroundFetchRequestInfo> request_info =
        CreateEmptyRequestInfo(/*request_index=*/1);
    request_info->fetch_request()->credentials_mode =
        network::mojom::CredentialsMode::kInclude;
    auto initial_headers =
        net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
            .AddHeader(kAccessControlAllowOriginHeaderName, kFirstOrigin)
            .AddHeader("Access-Control-Allow-Credentials", "true")
            .Build();
    request_info->PopulateWithResponse(
        std::make_unique<BackgroundFetchResponse>(
            std::vector<GURL>{initial_url}, initial_headers));
    EXPECT_TRUE(BackgroundFetchCrossOriginFilter(source_, *request_info)
                    .CanPopulateBody());

    auto partial_headers =
        net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                          "206 Partial Content")
            .AddHeader(kContentRangeHeader, kContinuationContentRange)
            .AddHeader(kAccessControlAllowOriginHeaderName, kFirstOrigin)
            .AddHeader("Access-Control-Allow-Credentials", "false")
            .Build();
    request_info->SetResult(
        MakeCompletedResult({initial_url}, partial_headers));

    EXPECT_EQ(request_info->GetResponseCode(), net::HTTP_PARTIAL_CONTENT);
    EXPECT_FALSE(BackgroundFetchCrossOriginFilter(source_, *request_info)
                     .CanPopulateBody());
  }

  // Case 3: Same-URL 206 continuation presents conflicting ETag or
  // Last-Modified validators (with matching ACAO to isolate validator checks).
  {
    scoped_refptr<BackgroundFetchRequestInfo> request_info =
        CreateEmptyRequestInfo(/*request_index=*/2);
    auto initial_headers =
        net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
            .AddHeader(kAccessControlAllowOriginHeaderName, "*")
            .AddHeader(kInitialHeaderName, kInitialHeaderValue)
            .AddHeader("ETag", "\"v1\"")
            .AddHeader("Last-Modified", "Wed, 21 Oct 2015 07:28:00 GMT")
            .Build();
    request_info->PopulateWithResponse(
        std::make_unique<BackgroundFetchResponse>(
            std::vector<GURL>{initial_url}, initial_headers));
    EXPECT_TRUE(BackgroundFetchCrossOriginFilter(source_, *request_info)
                    .CanPopulateBody());

    auto conflicting_etag =
        net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                          "206 Partial Content")
            .AddHeader(kContentRangeHeader, kContinuationContentRange)
            .AddHeader(kAccessControlAllowOriginHeaderName, "*")
            .AddHeader("ETag", "\"v2\"")
            .Build();
    request_info->SetResult(
        MakeCompletedResult({initial_url}, conflicting_etag));

    EXPECT_EQ(request_info->GetResponseCode(), net::HTTP_PARTIAL_CONTENT);
    EXPECT_FALSE(
        request_info->GetResponseHeaders().contains(kInitialHeaderKey));
    EXPECT_THAT(request_info->GetResponseHeaders(),
                testing::UnorderedElementsAre(
                    testing::Pair(kAccessControlAllowOriginHeader, "*"),
                    testing::Pair(kContentRangeKey, kContinuationContentRange),
                    testing::Pair("etag", "\"v2\"")));
  }

  {
    scoped_refptr<BackgroundFetchRequestInfo> request_info =
        CreateEmptyRequestInfo(/*request_index=*/3);
    auto initial_headers =
        net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
            .AddHeader(kAccessControlAllowOriginHeaderName, "*")
            .AddHeader(kInitialHeaderName, kInitialHeaderValue)
            .AddHeader("Last-Modified", "Wed, 21 Oct 2015 07:28:00 GMT")
            .Build();
    request_info->PopulateWithResponse(
        std::make_unique<BackgroundFetchResponse>(
            std::vector<GURL>{initial_url}, initial_headers));
    EXPECT_TRUE(BackgroundFetchCrossOriginFilter(source_, *request_info)
                    .CanPopulateBody());

    auto conflicting_last_modified =
        net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                          "206 Partial Content")
            .AddHeader(kContentRangeHeader, kContinuationContentRange)
            .AddHeader(kAccessControlAllowOriginHeaderName, "*")
            .AddHeader("Last-Modified", "Thu, 22 Oct 2015 07:28:00 GMT")
            .Build();
    request_info->SetResult(
        MakeCompletedResult({initial_url}, conflicting_last_modified));

    EXPECT_EQ(request_info->GetResponseCode(), net::HTTP_PARTIAL_CONTENT);
    EXPECT_FALSE(
        request_info->GetResponseHeaders().contains(kInitialHeaderKey));
    EXPECT_THAT(
        request_info->GetResponseHeaders(),
        testing::UnorderedElementsAre(
            testing::Pair(kAccessControlAllowOriginHeader, "*"),
            testing::Pair(kContentRangeKey, kContinuationContentRange),
            testing::Pair("last-modified", "Thu, 22 Oct 2015 07:28:00 GMT")));
  }
}

}  // namespace content
