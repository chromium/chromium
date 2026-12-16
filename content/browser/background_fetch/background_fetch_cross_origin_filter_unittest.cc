// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/background_fetch/background_fetch_cross_origin_filter.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/time/time.h"
#include "content/browser/background_fetch/background_fetch_request_info.h"
#include "content/public/browser/background_fetch_response.h"
#include "content/public/test/browser_task_environment.h"
#include "net/http/http_response_headers.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/fetch/fetch_api_request.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace content {

const char kFirstOrigin[] = "https://example.com";
const char kFirstOriginFile[] = "https://example.com/cat.jpg";
const char kSecondOriginFile[] = "https://chrome.com/cat.jpg";

const char kAccessControlAllowOriginHeader[] = "access-control-allow-origin";
const char kAccessControlAllowCredentialsHeader[] =
    "access-control-allow-credentials";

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
  initial_headers->SetHeader("Access-Control-Allow-Origin", "*");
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
      /*blob_handle=*/std::nullopt, /*file_size=*/10);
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
      /*blob_handle=*/std::nullopt, /*file_size=*/0));
  EXPECT_EQ(405, preserved_request->GetResponseCode());
  EXPECT_TRUE(preserved_request->GetResponseHeaders().contains(
      kAccessControlAllowOriginHeader));
  EXPECT_EQ(std::vector<GURL>{GURL(kSecondOriginFile)},
            preserved_request->GetURLChain());
}

}  // namespace content
