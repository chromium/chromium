// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/preloading/preload_activation_report_manager.h"

#include <string>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/cookie_access_details.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/content_client.h"
#include "content/public/test/test_renderer_host.h"
#include "net/cookies/canonical_cookie.h"
#include "net/cookies/cookie_access_result.h"
#include "net/cookies/cookie_options.h"
#include "net/cookies/cookie_setting_override.h"
#include "net/cookies/cookie_util.h"
#include "net/http/http_request_headers.h"
#include "net/url_request/redirect_info.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/cookie_manager.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "url/origin.h"

namespace content {

class PreloadActivationReportManagerTest : public RenderViewHostTestHarness {
 public:
  PreloadActivationReportManagerTest() = default;

  void SetUp() override {
    RenderViewHostTestHarness::SetUp();

    auto* manager =
        PreloadActivationReportManager::GetOrCreateForBrowserContext(
            web_contents()->GetBrowserContext());
    manager->SetURLLoaderFactoryForTesting(
        test_url_loader_factory_.GetSafeWeakWrapper());
  }

 protected:
  void SetCookie(const GURL& url, const std::string& cookie_line) {
    auto cookie = net::CanonicalCookie::CreateForTesting(
        url, cookie_line, base::Time::Now(), net::CookieSourceType::kOther);
    ASSERT_TRUE(cookie);
    base::test::TestFuture<net::CookieAccessResult> future;
    main_rfh()
        ->GetStoragePartition()
        ->GetCookieManagerForBrowserProcess()
        ->SetCanonicalCookie(*cookie, url,
                             net::CookieOptions::MakeAllInclusive(),
                             future.GetCallback());
    ASSERT_TRUE(future.Get().status.IsInclude());
  }

  network::TestURLLoaderFactory test_url_loader_factory_;
};

TEST_F(PreloadActivationReportManagerTest, ReportActivation) {
  base::HistogramTester histogram_tester;
  auto* manager = PreloadActivationReportManager::GetOrCreateForBrowserContext(
      web_contents()->GetBrowserContext());
  ASSERT_TRUE(manager);

  GURL endpoint("https://example.com/beacon");

  EXPECT_EQ(manager->GetLoaderCountForTesting(), 0u);
  manager->ReportActivation(endpoint, main_rfh(),
                            PreloadActivationReportType::kPrefetch);
  EXPECT_EQ(manager->GetLoaderCountForTesting(), 1u);
  histogram_tester.ExpectUniqueSample(
      "Preloading.ActivationBeacon.ReportPreloadType",
      PreloadActivationReportType::kPrefetch, 1);

  // Verify that a pending request was created in the factory.
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 1);
  const network::ResourceRequest& request =
      test_url_loader_factory_.GetPendingRequest(0)->request;
  EXPECT_EQ(request.url, endpoint);
  EXPECT_EQ(request.method, "GET");
  EXPECT_EQ(request.credentials_mode, network::mojom::CredentialsMode::kOmit);
  EXPECT_TRUE(request.skip_service_worker);
  EXPECT_FALSE(request.headers.HasHeader(net::HttpRequestHeaders::kCookie));
  EXPECT_TRUE(request.devtools_request_id.has_value());

  // Simulate successful response.
  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      endpoint.spec(), ""));

  // The loader should be destroyed.
  EXPECT_EQ(manager->GetLoaderCountForTesting(), 0u);
  histogram_tester.ExpectUniqueSample(
      "Preloading.ActivationBeacon.ReportSuccess", true, 1);
}

TEST_F(PreloadActivationReportManagerTest, ReportActivationNetworkError) {
  base::HistogramTester histogram_tester;
  auto* manager = PreloadActivationReportManager::GetOrCreateForBrowserContext(
      web_contents()->GetBrowserContext());
  ASSERT_TRUE(manager);

  GURL endpoint("https://example.com/beacon");

  manager->ReportActivation(endpoint, main_rfh(),
                            PreloadActivationReportType::kPrerender);
  histogram_tester.ExpectUniqueSample(
      "Preloading.ActivationBeacon.ReportPreloadType",
      PreloadActivationReportType::kPrerender, 1);

  // Simulate failed response.
  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      endpoint, network::URLLoaderCompletionStatus(net::ERR_FAILED),
      network::mojom::URLResponseHead::New(), ""));

  EXPECT_EQ(manager->GetLoaderCountForTesting(), 0u);
  histogram_tester.ExpectUniqueSample(
      "Preloading.ActivationBeacon.ReportSuccess", false, 1);
}

TEST_F(PreloadActivationReportManagerTest, ReportActivationWithCookies) {
  class CookieAccessRecorder : public WebContentsObserver {
   public:
    explicit CookieAccessRecorder(WebContents* web_contents)
        : WebContentsObserver(web_contents) {}

    void OnCookiesAccessed(RenderFrameHost* rfh,
                           const CookieAccessDetails& details) override {
      accesses_.push_back(details);
    }

    const std::vector<CookieAccessDetails>& accesses() const {
      return accesses_;
    }

   private:
    std::vector<CookieAccessDetails> accesses_;
  };

  auto* manager = PreloadActivationReportManager::GetOrCreateForBrowserContext(
      web_contents()->GetBrowserContext());
  ASSERT_TRUE(manager);

  GURL cookie_url("https://example.com/prefetched");
  GURL endpoint("https://example.com/beacon");
  SetCookie(cookie_url, "c1=updated; Path=/");
  SetCookie(cookie_url, "c3=new; Path=/");
  SetCookie(cookie_url, "path_cookie=path_updated; Path=/prefetched");

  CookieAccessRecorder cookie_recorder(web_contents());
  net::cookie_util::ParsedRequestCookies request_cookies = {
      {"c1", "v1"}, {"c2", "v2"}, {"path_cookie", "v3"}};

  EXPECT_EQ(manager->GetLoaderCountForTesting(), 0u);
  manager->ReportActivation(endpoint, main_rfh(),
                            PreloadActivationReportType::kPrefetch,
                            request_cookies, cookie_url);
  test_url_loader_factory_.WaitForRequest(endpoint);
  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  EXPECT_EQ(manager->GetLoaderCountForTesting(), 1u);

  const network::ResourceRequest& request =
      test_url_loader_factory_.GetPendingRequest(0)->request;
  EXPECT_EQ(request.url, endpoint);
  EXPECT_EQ(request.method, "GET");
  EXPECT_EQ(request.credentials_mode, network::mojom::CredentialsMode::kOmit);
  EXPECT_TRUE(request.skip_service_worker);
  EXPECT_EQ(request.headers.GetHeader(net::HttpRequestHeaders::kCookie),
            "path_cookie=path_updated; c1=updated");

  ASSERT_EQ(cookie_recorder.accesses().size(), 1u);
  EXPECT_EQ(cookie_recorder.accesses()[0].type,
            CookieAccessDetails::Type::kRead);
  EXPECT_EQ(cookie_recorder.accesses()[0].url, endpoint);
  EXPECT_FALSE(cookie_recorder.accesses()[0].blocked_by_policy);
  EXPECT_EQ(cookie_recorder.accesses()[0].cookie_access_result_list.size(), 2u);

  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      endpoint.spec(), ""));
  EXPECT_EQ(manager->GetLoaderCountForTesting(), 0u);
}

TEST_F(PreloadActivationReportManagerTest,
       ReportActivationOmitsCookiesWhenDeletedFromStore) {
  auto* manager = PreloadActivationReportManager::GetOrCreateForBrowserContext(
      web_contents()->GetBrowserContext());
  ASSERT_TRUE(manager);

  GURL endpoint("https://example.com/beacon");
  net::cookie_util::ParsedRequestCookies request_cookies = {{"deleted", "v1"}};

  manager->ReportActivation(endpoint, main_rfh(),
                            PreloadActivationReportType::kPrefetch,
                            request_cookies, endpoint);
  test_url_loader_factory_.WaitForRequest(endpoint);
  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);

  const network::ResourceRequest& request =
      test_url_loader_factory_.GetPendingRequest(0)->request;
  EXPECT_EQ(request.url, endpoint);
  EXPECT_FALSE(request.headers.HasHeader(net::HttpRequestHeaders::kCookie));

  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      endpoint.spec(), ""));
  EXPECT_EQ(manager->GetLoaderCountForTesting(), 0u);
}

TEST_F(PreloadActivationReportManagerTest,
       ReportActivationOmitsCookiesWhenCookieAccessDisallowed) {
  class CookieBlockingContentBrowserClient : public ContentBrowserClient {
   public:
    bool IsFullCookieAccessAllowed(
        BrowserContext* browser_context,
        WebContents* web_contents,
        const GURL& url,
        const blink::StorageKey& storage_key,
        net::CookieSettingOverrides overrides) override {
      last_browser_context_ = browser_context;
      last_web_contents_ = web_contents;
      last_url_ = url;
      last_storage_key_ = storage_key;
      return false;
    }

    raw_ptr<BrowserContext> last_browser_context_ = nullptr;
    raw_ptr<WebContents> last_web_contents_ = nullptr;
    GURL last_url_;
    blink::StorageKey last_storage_key_;
  };

  CookieBlockingContentBrowserClient test_client;
  ContentBrowserClient* old_client = SetBrowserClientForTesting(&test_client);
  absl::Cleanup restore_client = [old_client] {
    SetBrowserClientForTesting(old_client);
  };

  auto* manager = PreloadActivationReportManager::GetOrCreateForBrowserContext(
      web_contents()->GetBrowserContext());
  ASSERT_TRUE(manager);

  GURL cookie_url("https://example.com/prefetched");
  GURL endpoint("https://example.com/beacon");
  SetCookie(cookie_url, "c1=live; Path=/");
  net::cookie_util::ParsedRequestCookies request_cookies = {{"c1", "v1"}};

  manager->ReportActivation(endpoint, main_rfh(),
                            PreloadActivationReportType::kPrefetch,
                            request_cookies, cookie_url);

  EXPECT_EQ(test_client.last_browser_context_,
            web_contents()->GetBrowserContext());
  EXPECT_EQ(test_client.last_web_contents_, web_contents());
  EXPECT_EQ(test_client.last_url_, cookie_url);
  EXPECT_EQ(
      test_client.last_storage_key_,
      blink::StorageKey::CreateFirstParty(url::Origin::Create(cookie_url)));

  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  const network::ResourceRequest& request =
      test_url_loader_factory_.GetPendingRequest(0)->request;
  EXPECT_EQ(request.url, endpoint);
  EXPECT_EQ(request.credentials_mode, network::mojom::CredentialsMode::kOmit);
  EXPECT_TRUE(request.skip_service_worker);
  EXPECT_FALSE(request.headers.HasHeader(net::HttpRequestHeaders::kCookie));

  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      endpoint.spec(), ""));
  EXPECT_EQ(manager->GetLoaderCountForTesting(), 0u);
}

TEST_F(PreloadActivationReportManagerTest,
       ReportActivationRedirectSameOriginAllowed) {
  base::HistogramTester histogram_tester;
  network::TestURLLoaderFactory custom_factory(
      /*observe_loader_requests=*/true);
  auto* manager = PreloadActivationReportManager::GetOrCreateForBrowserContext(
      web_contents()->GetBrowserContext());
  ASSERT_TRUE(manager);
  manager->SetURLLoaderFactoryForTesting(custom_factory.GetSafeWeakWrapper());

  GURL endpoint("https://example.com/beacon");
  GURL redirect_endpoint("https://example.com/beacon2");

  EXPECT_EQ(manager->GetLoaderCountForTesting(), 0u);
  manager->ReportActivation(endpoint, main_rfh(),
                            PreloadActivationReportType::kPrefetch);
  EXPECT_EQ(manager->GetLoaderCountForTesting(), 1u);
  histogram_tester.ExpectUniqueSample(
      "Preloading.ActivationBeacon.ReportPreloadType",
      PreloadActivationReportType::kPrefetch, 1);

  // Verify that a pending request was created in the factory.
  ASSERT_EQ(custom_factory.NumPending(), 1);
  network::TestURLLoaderFactory::PendingRequest* pending_request =
      custom_factory.GetPendingRequest(0);
  EXPECT_EQ(pending_request->request.url, endpoint);
  EXPECT_EQ(pending_request->request.method, "GET");

  // Simulate redirect.
  net::RedirectInfo redirect_info;
  redirect_info.status_code = 302;
  redirect_info.new_url = redirect_endpoint;
  redirect_info.new_method = "GET";

  auto redirect_head = network::mojom::URLResponseHead::New();
  redirect_head->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      net::HttpUtil::AssembleRawHeaders("HTTP/1.1 302 Found\r\n"
                                        "Location: " +
                                        redirect_endpoint.spec() + "\r\n\r\n"));

  pending_request->client->OnReceiveRedirect(redirect_info,
                                             std::move(redirect_head));

  // Wait for the redirect callback to be processed and FollowRedirect to be
  // called.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    auto* req = custom_factory.GetPendingRequest(0);
    return req && req->test_url_loader &&
           !req->test_url_loader->follow_redirect_params().empty();
  }));

  // Simulate successful response for the redirected request.
  auto final_head = network::mojom::URLResponseHead::New();
  final_head->headers =
      base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK\r\n\r\n");

  // We need to get the pending request again because it might have been
  // modified or we just want to be sure.
  pending_request = custom_factory.GetPendingRequest(0);
  ASSERT_TRUE(pending_request);

  pending_request->client->OnReceiveResponse(
      std::move(final_head), mojo::ScopedDataPipeConsumerHandle(),
      std::nullopt);
  pending_request->client->OnComplete(
      network::URLLoaderCompletionStatus(net::OK));

  // The loader should be destroyed because it completed successfully.
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return manager->GetLoaderCountForTesting() == 0; }));
  histogram_tester.ExpectUniqueSample(
      "Preloading.ActivationBeacon.ReportSuccess", true, 1);
}

TEST_F(PreloadActivationReportManagerTest,
       ReportActivationRedirectCrossOriginBlocked) {
  base::HistogramTester histogram_tester;
  auto* manager = PreloadActivationReportManager::GetOrCreateForBrowserContext(
      web_contents()->GetBrowserContext());
  ASSERT_TRUE(manager);

  GURL endpoint("https://example.com/beacon");
  GURL redirect_endpoint("https://cross-origin.com/beacon2");

  net::RedirectInfo redirect_info;
  redirect_info.status_code = 302;
  redirect_info.new_url = redirect_endpoint;
  redirect_info.new_method = "GET";

  auto redirect_head = network::mojom::URLResponseHead::New();
  redirect_head->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      net::HttpUtil::AssembleRawHeaders("HTTP/1.1 302 Found\r\n"
                                        "Location: " +
                                        redirect_endpoint.spec() + "\r\n\r\n"));

  network::TestURLLoaderFactory::Redirects redirects;
  redirects.emplace_back(redirect_info, std::move(redirect_head));

  auto final_head = network::mojom::URLResponseHead::New();
  final_head->headers =
      base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK\r\n\r\n");

  test_url_loader_factory_.AddResponse(
      endpoint, std::move(final_head), "",
      network::URLLoaderCompletionStatus(net::OK), std::move(redirects));

  EXPECT_EQ(manager->GetLoaderCountForTesting(), 0u);
  manager->ReportActivation(endpoint, main_rfh(),
                            PreloadActivationReportType::kPrefetch);
  histogram_tester.ExpectUniqueSample(
      "Preloading.ActivationBeacon.ReportPreloadType",
      PreloadActivationReportType::kPrefetch, 1);

  // The loader should be destroyed immediately on redirect due to cross-origin
  // block.
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return manager->GetLoaderCountForTesting() == 0; }));

  // And the redirect_endpoint should NOT have been requested.
  EXPECT_FALSE(test_url_loader_factory_.IsPending(redirect_endpoint.spec()));
  histogram_tester.ExpectUniqueSample(
      "Preloading.ActivationBeacon.ReportSuccess", false, 1);
}

TEST_F(PreloadActivationReportManagerTest,
       ReportActivationRedirectSameOriginMethodChangedBlocked) {
  base::HistogramTester histogram_tester;
  auto* manager = PreloadActivationReportManager::GetOrCreateForBrowserContext(
      web_contents()->GetBrowserContext());
  ASSERT_TRUE(manager);

  GURL endpoint("https://example.com/beacon");
  GURL redirect_endpoint("https://example.com/beacon2");

  net::RedirectInfo redirect_info;
  redirect_info.status_code = 302;
  redirect_info.new_url = redirect_endpoint;
  // Change the method to POST, which should be blocked.
  redirect_info.new_method = "POST";

  auto redirect_head = network::mojom::URLResponseHead::New();
  redirect_head->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      net::HttpUtil::AssembleRawHeaders("HTTP/1.1 302 Found\r\n"
                                        "Location: " +
                                        redirect_endpoint.spec() + "\r\n\r\n"));

  network::TestURLLoaderFactory::Redirects redirects;
  redirects.emplace_back(redirect_info, std::move(redirect_head));

  auto final_head = network::mojom::URLResponseHead::New();
  final_head->headers =
      base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK\r\n\r\n");

  test_url_loader_factory_.AddResponse(
      endpoint, std::move(final_head), "",
      network::URLLoaderCompletionStatus(net::OK), std::move(redirects));

  EXPECT_EQ(manager->GetLoaderCountForTesting(), 0u);
  manager->ReportActivation(endpoint, main_rfh(),
                            PreloadActivationReportType::kPrerender);
  histogram_tester.ExpectUniqueSample(
      "Preloading.ActivationBeacon.ReportPreloadType",
      PreloadActivationReportType::kPrerender, 1);

  // The loader should be destroyed immediately on redirect due to method change
  // block.
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return manager->GetLoaderCountForTesting() == 0; }));

  // And the redirect_endpoint should NOT have been requested.
  EXPECT_FALSE(test_url_loader_factory_.IsPending(redirect_endpoint.spec()));
  histogram_tester.ExpectUniqueSample(
      "Preloading.ActivationBeacon.ReportSuccess", false, 1);
}

}  // namespace content
