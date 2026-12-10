// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/download/public/common/download_response_handler.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "components/download/public/common/download_create_info.h"
#include "components/download/public/common/download_interrupt_reasons.h"
#include "components/download/public/common/download_save_info.h"
#include "components/download/public/common/download_url_parameters.h"
#include "net/base/isolation_info.h"
#include "net/base/net_errors.h"
#include "net/cookies/site_for_cookies.h"
#include "net/http/http_request_headers.h"
#include "net/url_request/redirect_info.h"
#include "services/network/public/cpp/http_request_headers_update_params.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/mojom/fetch_api.mojom-shared.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace download {
namespace {

class FakeDelegate : public DownloadResponseHandler::Delegate {
 public:
  FakeDelegate() = default;
  ~FakeDelegate() = default;

  // DownloadResponseHandler::Delegate:
  void OnResponseStarted(
      std::unique_ptr<DownloadCreateInfo> download_create_info,
      mojom::DownloadStreamHandlePtr stream_handle) override {
    create_info_ = std::move(download_create_info);
  }
  void OnReceiveRedirect(
      network::HttpRequestHeadersUpdateParams headers_update_params) override {
    ++redirect_count_;
    redirect_removed_headers_.push_back(
        std::move(headers_update_params.removed_headers));
  }
  void OnResponseCompleted() override { response_completed_ = true; }
  bool CanRequestURL(const GURL& url) override { return true; }
  void OnUploadProgress(uint64_t bytes_uploaded) override {}

  const DownloadCreateInfo* create_info() const { return create_info_.get(); }
  int redirect_count() const { return redirect_count_; }
  const std::vector<std::vector<std::string>>& redirect_removed_headers()
      const {
    return redirect_removed_headers_;
  }
  bool response_completed() const { return response_completed_; }

 private:
  std::unique_ptr<DownloadCreateInfo> create_info_;
  int redirect_count_ = 0;
  std::vector<std::vector<std::string>> redirect_removed_headers_;
  bool response_completed_ = false;
};

class DownloadResponseHandlerTest : public testing::Test {
 protected:
  std::unique_ptr<DownloadResponseHandler> CreateHandler(
      const GURL& request_url,
      network::mojom::RedirectMode cross_origin_redirects,
      const DownloadUrlParameters::RequestHeadersType& request_headers = {}) {
    resource_request_.url = request_url;
    resource_request_.method = "GET";
    return std::make_unique<DownloadResponseHandler>(
        &resource_request_, &delegate_, std::make_unique<DownloadSaveInfo>(),
        /*is_parallel_request=*/false,
        /*is_transient=*/false,
        /*fetch_error_body=*/false, cross_origin_redirects, request_headers,
        /*request_origin=*/std::string(), DownloadSource::UNKNOWN,
        /*require_safety_checks=*/true, std::vector<GURL>(1, request_url),
        /*is_background_mode=*/false,
        /*fetch_request_mode=*/network::mojom::RequestMode::kNoCors);
  }

  static net::RedirectInfo MakeRedirectInfo(const GURL& new_url) {
    net::RedirectInfo redirect_info;
    redirect_info.status_code = 302;
    redirect_info.new_method = "GET";
    redirect_info.new_url = new_url;
    return redirect_info;
  }

  network::ResourceRequest resource_request_;
  FakeDelegate delegate_;
};

TEST_F(DownloadResponseHandlerTest, HttpRequestFollowsRedirect) {
  const GURL kRequestUrl("https://a.example.com/file");
  const GURL kRedirectUrl("https://b.example.com/file");
  auto handler =
      CreateHandler(kRequestUrl, network::mojom::RedirectMode::kFollow);

  handler->OnReceiveRedirect(MakeRedirectInfo(kRedirectUrl),
                             network::mojom::URLResponseHead::New());

  EXPECT_EQ(1, delegate_.redirect_count());
  EXPECT_FALSE(delegate_.response_completed());
  EXPECT_FALSE(delegate_.create_info());
}

// Loading a blob: URL never produces an HTTP redirect, so a redirect reported
// while the current request URL is blob: must not be followed and must not be
// appended to the download's URL chain.
TEST_F(DownloadResponseHandlerTest, BlobRequestRejectsRedirect) {
  const GURL kBlobUrl("blob:https://a.example.com/1234");
  const GURL kRedirectUrl("https://b.example.com/payload");
  auto handler = CreateHandler(kBlobUrl, network::mojom::RedirectMode::kFollow);

  handler->OnReceiveRedirect(MakeRedirectInfo(kRedirectUrl),
                             network::mojom::URLResponseHead::New());

  EXPECT_EQ(0, delegate_.redirect_count());
  EXPECT_TRUE(delegate_.response_completed());
  ASSERT_TRUE(delegate_.create_info());
  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NETWORK_INVALID_REQUEST,
            delegate_.create_info()->result);
  ASSERT_EQ(1u, delegate_.create_info()->url_chain.size());
  EXPECT_EQ(kBlobUrl, delegate_.create_info()->url_chain.back());
}

// Same as above with the manual redirect mode: the redirect target must not be
// surfaced to the delegate as an interrupted cross-origin redirect either.
TEST_F(DownloadResponseHandlerTest, BlobRequestRejectsManualRedirect) {
  const GURL kBlobUrl("blob:https://a.example.com/1234");
  const GURL kRedirectUrl("https://b.example.com/payload");
  auto handler = CreateHandler(kBlobUrl, network::mojom::RedirectMode::kManual);

  handler->OnReceiveRedirect(MakeRedirectInfo(kRedirectUrl),
                             network::mojom::URLResponseHead::New());

  EXPECT_EQ(0, delegate_.redirect_count());
  ASSERT_TRUE(delegate_.create_info());
  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NETWORK_INVALID_REQUEST,
            delegate_.create_info()->result);
  ASSERT_EQ(1u, delegate_.create_info()->url_chain.size());
  EXPECT_EQ(kBlobUrl, delegate_.create_info()->url_chain.back());
}

TEST_F(DownloadResponseHandlerTest, DataRequestRejectsRedirect) {
  const GURL kDataUrl("data:text/plain,hello");
  const GURL kRedirectUrl("https://b.example.com/payload");
  auto handler = CreateHandler(kDataUrl, network::mojom::RedirectMode::kFollow);

  handler->OnReceiveRedirect(MakeRedirectInfo(kRedirectUrl),
                             network::mojom::URLResponseHead::New());

  EXPECT_EQ(0, delegate_.redirect_count());
  EXPECT_TRUE(delegate_.response_completed());
  ASSERT_TRUE(delegate_.create_info());
  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NETWORK_INVALID_REQUEST,
            delegate_.create_info()->result);
  ASSERT_EQ(1u, delegate_.create_info()->url_chain.size());
  EXPECT_EQ(kDataUrl, delegate_.create_info()->url_chain.back());
}

TEST_F(DownloadResponseHandlerTest, FileRequestRejectsRedirect) {
  const GURL kFileUrl("file:///path/to/test.file");
  const GURL kRedirectUrl("https://b.example.com/payload");
  auto handler = CreateHandler(kFileUrl, network::mojom::RedirectMode::kFollow);

  handler->OnReceiveRedirect(MakeRedirectInfo(kRedirectUrl),
                             network::mojom::URLResponseHead::New());

  EXPECT_EQ(0, delegate_.redirect_count());
  EXPECT_TRUE(delegate_.response_completed());
  ASSERT_TRUE(delegate_.create_info());
  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NETWORK_INVALID_REQUEST,
            delegate_.create_info()->result);
  ASSERT_EQ(1u, delegate_.create_info()->url_chain.size());
  EXPECT_EQ(kFileUrl, delegate_.create_info()->url_chain.back());
}

TEST_F(DownloadResponseHandlerTest, SameOriginRedirectPreservesRequestHeaders) {
  const GURL kRequestUrl("https://a.example.com/start");
  const GURL kSameOriginUrl("https://a.example.com/same");
  const DownloadUrlParameters::RequestHeadersType kRequestHeaders = {
      {net::HttpRequestHeaders::kAuthorization, "Bearer secret"},
      {"X-Custom", "value"},
  };
  auto handler = CreateHandler(
      kRequestUrl, network::mojom::RedirectMode::kFollow, kRequestHeaders);

  handler->OnReceiveRedirect(MakeRedirectInfo(kSameOriginUrl),
                             network::mojom::URLResponseHead::New());
  handler->OnComplete(network::URLLoaderCompletionStatus(net::OK));

  ASSERT_EQ(1u, delegate_.redirect_removed_headers().size());
  EXPECT_THAT(delegate_.redirect_removed_headers()[0], testing::IsEmpty());
  ASSERT_TRUE(delegate_.create_info());
  EXPECT_EQ(kRequestHeaders, delegate_.create_info()->request_headers);
}

TEST_F(DownloadResponseHandlerTest, StripAuthorizationOnCrossOriginRedirect) {
  const GURL kRequestUrl("https://a.example.com/start");
  const GURL kSameOriginUrl("https://a.example.com/same");
  const GURL kCrossOriginUrl("https://b.example.com/cross");
  auto handler =
      CreateHandler(kRequestUrl, network::mojom::RedirectMode::kFollow,
                    {{net::HttpRequestHeaders::kAuthorization, "Bearer secret"},
                     {"authorization", "Bearer lower"},
                     {"X-Custom", "value"}});

  handler->OnReceiveRedirect(MakeRedirectInfo(kSameOriginUrl),
                             network::mojom::URLResponseHead::New());
  handler->OnReceiveRedirect(MakeRedirectInfo(kCrossOriginUrl),
                             network::mojom::URLResponseHead::New());
  handler->OnComplete(network::URLLoaderCompletionStatus(net::OK));

  ASSERT_EQ(2u, delegate_.redirect_removed_headers().size());
  EXPECT_THAT(delegate_.redirect_removed_headers()[0], testing::IsEmpty());
  EXPECT_THAT(delegate_.redirect_removed_headers()[1],
              testing::ElementsAre(net::HttpRequestHeaders::kAuthorization));
  ASSERT_TRUE(delegate_.create_info());
  EXPECT_THAT(delegate_.create_info()->request_headers,
              testing::ElementsAre(testing::Pair("X-Custom", "value")));
}

TEST_F(DownloadResponseHandlerTest,
       UpdatesIsolationInfoOnRedirectWithFirstPartyUrl) {
  const GURL kRequestUrl("https://a.example/start");
  const GURL kRedirectUrl("https://b.example/target");
  const url::Origin kOriginA = url::Origin::Create(kRequestUrl);
  const url::Origin kOriginB = url::Origin::Create(kRedirectUrl);

  resource_request_.trusted_params = network::ResourceRequest::TrustedParams();
  resource_request_.trusted_params->isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kMainFrame, kOriginA, kOriginA,
      net::SiteForCookies::FromOrigin(kOriginA));
  resource_request_.update_first_party_url_on_redirect = true;
  auto handler =
      CreateHandler(kRequestUrl, network::mojom::RedirectMode::kFollow);

  handler->OnReceiveRedirect(MakeRedirectInfo(kRedirectUrl),
                             network::mojom::URLResponseHead::New());
  handler->OnComplete(network::URLLoaderCompletionStatus(net::OK));

  ASSERT_TRUE(delegate_.create_info());
  ASSERT_TRUE(delegate_.create_info()->isolation_info.has_value());
  EXPECT_TRUE(delegate_.create_info()->isolation_info->IsEqualForTesting(
      net::IsolationInfo::Create(net::IsolationInfo::RequestType::kMainFrame,
                                 kOriginB, kOriginB,
                                 net::SiteForCookies::FromOrigin(kOriginB))));
}

TEST_F(DownloadResponseHandlerTest,
       UpdatesIsolationInfoOnRedirectWithoutUpdatingFirstPartyUrl) {
  const GURL kRequestUrl("https://a.example/start");
  const GURL kRedirectUrl("https://b.example/target");
  const url::Origin kOriginA = url::Origin::Create(kRequestUrl);
  const url::Origin kOriginB = url::Origin::Create(kRedirectUrl);

  resource_request_.trusted_params = network::ResourceRequest::TrustedParams();
  resource_request_.trusted_params->isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kMainFrame, kOriginA, kOriginA,
      net::SiteForCookies::FromOrigin(kOriginA));
  resource_request_.update_first_party_url_on_redirect = false;
  auto handler =
      CreateHandler(kRequestUrl, network::mojom::RedirectMode::kFollow);

  handler->OnReceiveRedirect(MakeRedirectInfo(kRedirectUrl),
                             network::mojom::URLResponseHead::New());
  handler->OnComplete(network::URLLoaderCompletionStatus(net::OK));

  ASSERT_TRUE(delegate_.create_info());
  ASSERT_TRUE(delegate_.create_info()->isolation_info.has_value());
  EXPECT_TRUE(delegate_.create_info()->isolation_info->IsEqualForTesting(
      net::IsolationInfo::Create(net::IsolationInfo::RequestType::kMainFrame,
                                 kOriginB, kOriginB, net::SiteForCookies())));
}

}  // namespace
}  // namespace download
