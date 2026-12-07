// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <atomic>
#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/command_line.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/strcat.h"
#include "chrome/browser/enterprise/isolated_mode/test/isolated_mode_browsing_data_browsertest_base.h"
#include "chrome/browser/policy/chrome_browser_policy_connector.h"
#include "chrome/browser/policy/dm_token_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/safe_browsing/verdict_cache_manager_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/enterprise/connectors/core/reporting_constants.h"
#include "components/policy/core/common/cloud/dm_token.h"
#include "components/policy/core/common/policy_types.h"
#include "components/prefs/pref_service.h"
#include "components/safe_browsing/core/browser/verdict_cache_manager.h"
#include "components/safe_browsing/core/common/proto/realtimeapi.pb.h"
#include "components/safe_browsing/core/common/safebrowsing_switches.h"
#include "content/public/test/browser_test.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace enterprise_isolated_mode {

namespace {

constexpr char kUrlFilteringHost[] = "urlfiltering.example";
constexpr char kUrlFilteringPath[] = "/enterprise-url-lookup";
constexpr char kCanaryHost[] = "isolated-rt-url-canary.example";
constexpr char kCanaryWatermark[] = "isolated-watermark-canary-token";

// Thread-safe fake Enterprise Real-Time URL Lookup server handler.
// `HandleRequest()` runs on `https_server_`'s IO thread while
// `GetRequestCount()` is called on the main test thread.
class UrlLookupRequestHandler : public HttpsRequestHandler {
 public:
  explicit UrlLookupRequestHandler(std::string watermark)
      : watermark_(std::move(watermark)) {}
  UrlLookupRequestHandler(const UrlLookupRequestHandler&) = delete;
  UrlLookupRequestHandler& operator=(const UrlLookupRequestHandler&) = delete;
  ~UrlLookupRequestHandler() override = default;

  // HttpsRequestHandler:
  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) override {
    if (request.GetURL().path() != kUrlFilteringPath) {
      return nullptr;
    }

    safe_browsing::RTLookupRequest lookup_request;
    if (!lookup_request.ParseFromString(request.content)) {
      ADD_FAILURE() << "Failed to parse RTLookupRequest.";
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_BAD_REQUEST);
      return response;
    }

    GURL checked_url(lookup_request.url());
    if (!checked_url.is_valid()) {
      ADD_FAILURE() << "Invalid lookup URL: " << lookup_request.url();
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_BAD_REQUEST);
      return response;
    }

    safe_browsing::RTLookupResponse lookup_response;
    safe_browsing::RTLookupResponse::ThreatInfo* threat_info =
        lookup_response.add_threat_info();
    threat_info->set_verdict_type(
        safe_browsing::RTLookupResponse::ThreatInfo::SAFE);

    // Initial tab creation sends an `about:blank` lookup via
    // `DataProtectionNavigationController`; only populate host-scoped cache
    // metadata and count requests for HTTP(S) navigations.
    if (checked_url.SchemeIsHTTPOrHTTPS()) {
      request_count_.fetch_add(1, std::memory_order_relaxed);
      threat_info->set_cache_duration_sec(3600);
      threat_info->set_cache_expression_using_match_type(
          base::StrCat({checked_url.host(), "/"}));
      threat_info->set_cache_expression_match_type(
          safe_browsing::RTLookupResponse::ThreatInfo::COVERING_MATCH);
      if (!watermark_.empty()) {
        threat_info->set_threat_type(
            safe_browsing::RTLookupResponse::ThreatInfo::MANAGED_POLICY);
        threat_info->mutable_matched_url_navigation_rule()
            ->mutable_watermark_message()
            ->set_watermark_message(watermark_);
      }
    }

    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_code(net::HTTP_OK);
    response->set_content(lookup_response.SerializeAsString());
    return response;
  }

  size_t GetRequestCount() const {
    return request_count_.load(std::memory_order_relaxed);
  }

 private:
  const std::string watermark_;
  std::atomic<size_t> request_count_{0};
};

}  // namespace

class IsolatedModeUrlLookupDataBrowserTest
    : public IsolatedModeBrowsingDataBrowserTestBase {
 public:
  IsolatedModeUrlLookupDataBrowserTest() = default;
  IsolatedModeUrlLookupDataBrowserTest(
      const IsolatedModeUrlLookupDataBrowserTest&) = delete;
  IsolatedModeUrlLookupDataBrowserTest& operator=(
      const IsolatedModeUrlLookupDataBrowserTest&) = delete;
  ~IsolatedModeUrlLookupDataBrowserTest() override = default;

  // InProcessBrowserTest:
  void SetUpInProcessBrowserTestFixture() override {
    policy::ChromeBrowserPolicyConnector::EnableCommandLineSupportForTesting();
    IsolatedModeBrowsingDataBrowserTestBase::SetUpInProcessBrowserTestFixture();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    IsolatedModeBrowsingDataBrowserTestBase::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(
        safe_browsing::switches::kUrlFilteringEndpointFlag,
        GetHttpsURL(kUrlFilteringHost, kUrlFilteringPath).spec());
  }

  void TearDownOnMainThread() override {
    policy::SetDMTokenForTesting(policy::DMToken::CreateEmptyToken());
    IsolatedModeBrowsingDataBrowserTestBase::TearDownOnMainThread();
  }

 protected:
  // IsolatedModeBrowsingDataBrowserTestBase:
  std::vector<std::string> GetHttpsCertHostnames() const override {
    return {kUrlFilteringHost, kCanaryHost};
  }

  std::unique_ptr<HttpsRequestHandler> CreateHttpsRequestHandler() override {
    auto handler = std::make_unique<UrlLookupRequestHandler>(kCanaryWatermark);
    url_lookup_handler_ = handler.get();
    return handler;
  }

  size_t GetUrlLookupRequestCount() const {
    if (!url_lookup_handler_) {
      ADD_FAILURE() << "Expected non-null UrlLookupRequestHandler.";
      return 0;
    }
    return url_lookup_handler_->GetRequestCount();
  }

 private:
  raw_ptr<UrlLookupRequestHandler> url_lookup_handler_ = nullptr;
};

// Verifies that Enterprise Real-Time URL Lookup `RTLookupResponse::ThreatInfo`
// payloads (including matched navigation rule fields) cached in Isolated Mode
// are kept strictly in-memory on the Isolated Mode `VerdictCacheManager` /
// `HostContentSettingsMap` and leave no residue in the parent profile,
// subsequent Isolated Mode sessions, or on disk after session termination.
IN_PROC_BROWSER_TEST_F(IsolatedModeUrlLookupDataBrowserTest,
                       EnterpriseRealTimeUrlLookupDoesNotLeaveArtifacts) {
  policy::SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  PrefService* regular_prefs = browser()->GetProfile()->GetPrefs();
  regular_prefs->SetInteger(
      enterprise_connectors::kEnterpriseRealTimeUrlCheckMode,
      enterprise_connectors::REAL_TIME_CHECK_FOR_MAINFRAME_ENABLED);
  regular_prefs->SetInteger(
      enterprise_connectors::kEnterpriseRealTimeUrlCheckScope,
      policy::POLICY_SCOPE_MACHINE);

  BrowserWindowInterface* isolated_browser = CreateIsolatedModeBrowser();
  ASSERT_TRUE(isolated_browser);
  Profile* isolated_profile = isolated_browser->GetProfile();

  const GURL target_url = GetHttpsURL(kCanaryHost, "/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(isolated_browser, target_url));

  EXPECT_GE(GetUrlLookupRequestCount(), 1u);

  // Verdict must be cached in the Isolated Mode profile's
  // `VerdictCacheManager`, and absent from the regular profile's
  // `VerdictCacheManager`.
  safe_browsing::VerdictCacheManager* isolated_cache =
      safe_browsing::VerdictCacheManagerFactory::GetForProfile(
          isolated_profile);
  ASSERT_TRUE(isolated_cache);
  safe_browsing::RTLookupResponse::ThreatInfo cached_threat;
  EXPECT_EQ(
      isolated_cache->GetCachedRealTimeUrlVerdict(target_url, &cached_threat),
      safe_browsing::RTLookupResponse::ThreatInfo::SAFE);
  EXPECT_EQ(cached_threat.matched_url_navigation_rule()
                .watermark_message()
                .watermark_message(),
            kCanaryWatermark);
  const std::string encoded_threat =
      base::Base64Encode(cached_threat.SerializeAsString());
  ASSERT_FALSE(encoded_threat.empty());

  safe_browsing::VerdictCacheManager* regular_cache =
      safe_browsing::VerdictCacheManagerFactory::GetForProfile(
          browser()->GetProfile());
  ASSERT_TRUE(regular_cache);
  safe_browsing::RTLookupResponse::ThreatInfo regular_threat;
  EXPECT_EQ(
      regular_cache->GetCachedRealTimeUrlVerdict(target_url, &regular_threat),
      safe_browsing::RTLookupResponse::ThreatInfo::VERDICT_TYPE_UNSPECIFIED);

  CloseIsolatedBrowserAndVerifyClean(
      isolated_browser, {kCanaryHost, kCanaryWatermark, encoded_threat});

  // Verify a newly opened Isolated Mode session starts with an empty verdict
  // cache for `target_url`.
  BrowserWindowInterface* new_isolated_browser = CreateIsolatedModeBrowser();
  ASSERT_TRUE(new_isolated_browser);
  safe_browsing::VerdictCacheManager* new_isolated_cache =
      safe_browsing::VerdictCacheManagerFactory::GetForProfile(
          new_isolated_browser->GetProfile());
  ASSERT_TRUE(new_isolated_cache);
  safe_browsing::RTLookupResponse::ThreatInfo fresh_threat;
  EXPECT_EQ(
      new_isolated_cache->GetCachedRealTimeUrlVerdict(target_url,
                                                      &fresh_threat),
      safe_browsing::RTLookupResponse::ThreatInfo::VERDICT_TYPE_UNSPECIFIED);
  CloseIsolatedBrowser(new_isolated_browser);
}

}  // namespace enterprise_isolated_mode
