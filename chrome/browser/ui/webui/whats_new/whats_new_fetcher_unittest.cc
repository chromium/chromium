// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/whats_new/whats_new_fetcher.h"

#include <memory>
#include <string>
#include <vector>

#include "base/functional/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/webui/whats_new/whats_new_util.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "components/user_education/webui/whats_new_registry.h"
#include "content/public/test/browser_task_environment.h"
#include "net/http/http_status_code.h"
#include "net/url_request/redirect_info.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_url_loader_factory.h"
#include "services/network/test/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace whats_new {

class WhatsNewFetcherTest : public testing::Test {
 public:
  void SetUp() override {
    feature_list_.InitAndEnableFeature(kCrossOriginCspMitigation);
    profile_ = std::make_unique<TestingProfile>();
    ON_CALL(browser_, GetProfile())
        .WillByDefault(testing::Return(profile_.get()));
    ON_CALL(browser_, IsActive()).WillByDefault(testing::Return(true));
  }

 protected:
  GURL GetExpectedServerURL() const {
    const WhatsNewRegistry* registry =
        TestingBrowserProcess::GetGlobal()->GetFeatures()->whats_new_registry();
    return GetServerURL(*registry);
  }

  void StartFetch() {
    StartWhatsNewFetchForTesting(
        &browser_, &test_url_loader_factory_,
        base::BindOnce(&WhatsNewFetcherTest::OnTabOpened,
                       base::Unretained(this)));
  }

  void WaitForFetchComplete() {
    // Every fetch logs two distinct WhatsNew.LoadEvent buckets: kLoadStart when
    // the request begins, followed by one terminal outcome (e.g. kLoadSuccess
    // or kLoadFailCrossOriginRedirect) once the fetch finishes.
    ASSERT_TRUE(base::test::RunUntil([this]() {
      return histogram_tester_.GetAllSamples("WhatsNew.LoadEvent").size() == 2;
    }));
  }

  void OnTabOpened(const GURL& url) { opened_urls_.push_back(url); }

  network::TestURLLoaderFactory::Redirects CreateRedirect(
      const GURL& target_url,
      net::HttpStatusCode status_code = net::HTTP_FOUND) {
    net::RedirectInfo redirect_info;
    redirect_info.status_code = status_code;
    redirect_info.new_method = "GET";
    redirect_info.new_url = target_url;

    auto head = network::CreateURLResponseHead(status_code);
    network::TestURLLoaderFactory::Redirects redirects;
    redirects.emplace_back(redirect_info, std::move(head));
    return redirects;
  }

  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  testing::NiceMock<MockBrowserWindowInterface> browser_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  base::HistogramTester histogram_tester_;
  std::vector<GURL> opened_urls_;
};

TEST_F(WhatsNewFetcherTest, FetchSuccessOpensWhatsNewTab) {
  const GURL server_url = GetExpectedServerURL();
  test_url_loader_factory_.AddResponse(server_url.spec(), "<html>ok</html>");

  StartFetch();
  WaitForFetchComplete();

  EXPECT_THAT(opened_urls_, testing::ElementsAre(GetWebUIStartupURL()));
  histogram_tester_.ExpectBucketCount("WhatsNew.LoadEvent",
                                      LoadEvent::kLoadStart, 1);
  histogram_tester_.ExpectBucketCount("WhatsNew.LoadEvent",
                                      LoadEvent::kLoadSuccess, 1);
  histogram_tester_.ExpectUniqueSample("WhatsNew.LoadResponseCode",
                                       net::HTTP_OK, 1);
}

TEST_F(WhatsNewFetcherTest, FetchSameOriginRedirectOpensWhatsNewTab) {
  const GURL server_url = GetExpectedServerURL();
  const GURL same_origin_target(
      "https://www.google.com/chrome/whats-new/milestones/m159/");
  test_url_loader_factory_.AddResponse(
      server_url, network::CreateURLResponseHead(net::HTTP_OK),
      "<html>ok</html>", network::URLLoaderCompletionStatus(net::OK),
      CreateRedirect(same_origin_target));

  StartFetch();
  WaitForFetchComplete();

  EXPECT_THAT(opened_urls_, testing::ElementsAre(GetWebUIStartupURL()));
  histogram_tester_.ExpectBucketCount("WhatsNew.LoadEvent",
                                      LoadEvent::kLoadStart, 1);
  histogram_tester_.ExpectBucketCount("WhatsNew.LoadEvent",
                                      LoadEvent::kLoadSuccess, 1);
}

TEST_F(WhatsNewFetcherTest, FetchCrossOriginRedirectDoesNotOpenTab) {
  const GURL server_url = GetExpectedServerURL();
  const GURL portal_url("https://captive-portal.example/login");
  test_url_loader_factory_.AddResponse(
      server_url, network::CreateURLResponseHead(net::HTTP_OK),
      "<html>portal login</html>", network::URLLoaderCompletionStatus(net::OK),
      CreateRedirect(portal_url));

  StartFetch();
  WaitForFetchComplete();

  EXPECT_TRUE(opened_urls_.empty());
  histogram_tester_.ExpectBucketCount("WhatsNew.LoadEvent",
                                      LoadEvent::kLoadStart, 1);
  histogram_tester_.ExpectBucketCount(
      "WhatsNew.LoadEvent", LoadEvent::kLoadFailCrossOriginRedirect, 1);
  histogram_tester_.ExpectBucketCount("WhatsNew.LoadEvent",
                                      LoadEvent::kLoadSuccess, 0);
  histogram_tester_.ExpectUniqueSample("WhatsNew.LoadResponseCode",
                                       net::HTTP_FOUND, 1);
}

TEST_F(WhatsNewFetcherTest, FetchHttpDowngradeRedirectDoesNotOpenTab) {
  const GURL server_url = GetExpectedServerURL();
  const GURL http_url("http://www.google.com/chrome/whats-new/");
  test_url_loader_factory_.AddResponse(
      server_url, network::CreateURLResponseHead(net::HTTP_OK),
      "<html>downgraded</html>", network::URLLoaderCompletionStatus(net::OK),
      CreateRedirect(http_url, net::HTTP_TEMPORARY_REDIRECT));

  StartFetch();
  WaitForFetchComplete();

  EXPECT_TRUE(opened_urls_.empty());
  histogram_tester_.ExpectBucketCount(
      "WhatsNew.LoadEvent", LoadEvent::kLoadFailCrossOriginRedirect, 1);
  histogram_tester_.ExpectBucketCount("WhatsNew.LoadEvent",
                                      LoadEvent::kLoadSuccess, 0);
  histogram_tester_.ExpectUniqueSample("WhatsNew.LoadResponseCode",
                                       net::HTTP_TEMPORARY_REDIRECT, 1);
}

TEST_F(WhatsNewFetcherTest, FetchCrossOriginRedirectWhenInactiveLogsAbort) {
  ON_CALL(browser_, IsActive()).WillByDefault(testing::Return(false));
  const GURL server_url = GetExpectedServerURL();
  const GURL proxy_url("https://proxy.corp.example/auth");
  test_url_loader_factory_.AddResponse(
      server_url, network::CreateURLResponseHead(net::HTTP_OK),
      "<html>auth</html>", network::URLLoaderCompletionStatus(net::OK),
      CreateRedirect(proxy_url));

  StartFetch();
  WaitForFetchComplete();

  EXPECT_TRUE(opened_urls_.empty());
  histogram_tester_.ExpectBucketCount("WhatsNew.LoadEvent",
                                      LoadEvent::kLoadStart, 1);
  histogram_tester_.ExpectBucketCount("WhatsNew.LoadEvent",
                                      LoadEvent::kLoadAbort, 1);
  histogram_tester_.ExpectBucketCount(
      "WhatsNew.LoadEvent", LoadEvent::kLoadFailCrossOriginRedirect, 0);
}

TEST_F(WhatsNewFetcherTest, FetchServerErrorDoesNotOpenTab) {
  const GURL server_url = GetExpectedServerURL();
  test_url_loader_factory_.AddResponse(server_url.spec(), "",
                                       net::HTTP_NOT_FOUND);

  StartFetch();
  WaitForFetchComplete();

  EXPECT_TRUE(opened_urls_.empty());
  histogram_tester_.ExpectBucketCount("WhatsNew.LoadEvent",
                                      LoadEvent::kLoadFailAndDoNotShow, 1);
  histogram_tester_.ExpectBucketCount(
      "WhatsNew.LoadEvent", LoadEvent::kLoadFailCrossOriginRedirect, 0);
  histogram_tester_.ExpectUniqueSample("WhatsNew.LoadResponseCode",
                                       net::HTTP_NOT_FOUND, 1);
}

TEST_F(WhatsNewFetcherTest,
       FetchCrossOriginRedirectOpensTabWhenFeatureDisabled) {
  base::test::ScopedFeatureList disabled_feature;
  disabled_feature.InitAndDisableFeature(kCrossOriginCspMitigation);

  const GURL server_url = GetExpectedServerURL();
  const GURL portal_url("https://captive-portal.example/login");
  test_url_loader_factory_.AddResponse(
      server_url, network::CreateURLResponseHead(net::HTTP_OK),
      "<html>portal login</html>", network::URLLoaderCompletionStatus(net::OK),
      CreateRedirect(portal_url));

  StartFetch();
  WaitForFetchComplete();

  EXPECT_THAT(opened_urls_, testing::ElementsAre(GetWebUIStartupURL()));
  histogram_tester_.ExpectBucketCount("WhatsNew.LoadEvent",
                                      LoadEvent::kLoadSuccess, 1);
  histogram_tester_.ExpectBucketCount(
      "WhatsNew.LoadEvent", LoadEvent::kLoadFailCrossOriginRedirect, 0);
}

TEST_F(WhatsNewFetcherTest, FetchCrossOriginRedirectOpensTabWhenParamDisabled) {
  base::test::ScopedFeatureList param_disabled;
  param_disabled.InitAndEnableFeatureWithParameters(
      kCrossOriginCspMitigation, {{"reject_fetcher_redirects", "false"}});

  const GURL server_url = GetExpectedServerURL();
  const GURL portal_url("https://captive-portal.example/login");
  test_url_loader_factory_.AddResponse(
      server_url, network::CreateURLResponseHead(net::HTTP_OK),
      "<html>portal login</html>", network::URLLoaderCompletionStatus(net::OK),
      CreateRedirect(portal_url));

  StartFetch();
  WaitForFetchComplete();

  EXPECT_THAT(opened_urls_, testing::ElementsAre(GetWebUIStartupURL()));
  histogram_tester_.ExpectBucketCount("WhatsNew.LoadEvent",
                                      LoadEvent::kLoadSuccess, 1);
  histogram_tester_.ExpectBucketCount(
      "WhatsNew.LoadEvent", LoadEvent::kLoadFailCrossOriginRedirect, 0);
}

}  // namespace whats_new
