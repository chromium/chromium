// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <map>
#include <optional>
#include <string>

#include "base/command_line.h"
#include "base/synchronization/lock.h"
#include "base/test/bind.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/policy/safe_search_policy_test.h"
#include "chrome/browser/preloading/scoped_prewarm_feature_list.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/google/core/common/google_switches.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/policy_constants.h"
#include "components/safe_search_api/safe_search_util.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/http/http_request_headers.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace policy {

void CheckYouTubeRestricted(int youtube_restrict_mode,
                            const net::HttpRequestHeaders& headers) {
  std::string header =
      headers.GetHeader(safe_search_api::kYouTubeRestrictHeaderName)
          .value_or(std::string());
  if (youtube_restrict_mode == safe_search_api::YOUTUBE_RESTRICT_OFF) {
    EXPECT_TRUE(header.empty());
  } else if (youtube_restrict_mode ==
             safe_search_api::YOUTUBE_RESTRICT_MODERATE) {
    EXPECT_EQ(header, safe_search_api::kYouTubeRestrictHeaderValueModerate);
  } else if (youtube_restrict_mode ==
             safe_search_api::YOUTUBE_RESTRICT_STRICT) {
    EXPECT_EQ(header, safe_search_api::kYouTubeRestrictHeaderValueStrict);
  }
}

void CheckAllowedDomainsHeader(const std::string& allowed_domain,
                               const net::HttpRequestHeaders& headers) {
  if (allowed_domain.empty()) {
    EXPECT_TRUE(!headers.HasHeader(safe_search_api::kGoogleAppsAllowedDomains));
    return;
  }

  EXPECT_EQ(headers.GetHeader(safe_search_api::kGoogleAppsAllowedDomains),
            allowed_domain);
}

class PolicyTestGoogle : public SafeSearchPolicyTest,
                         public testing::WithParamInterface<bool> {
 public:
  PolicyTestGoogle() : https_server_(net::EmbeddedTestServer::TYPE_HTTPS) {}

  net::EmbeddedTestServer* https_server() { return &https_server_; }

  std::map<std::string, net::HttpRequestHeaders> urls_requested() {
    base::AutoLock auto_lock(lock_);
    return urls_requested_;
  }

  content::WebContents* GetWebContents() {
#if !BUILDFLAG(IS_ANDROID)
    if (is_incognito()) {
      if (!incognito_browser_) {
        incognito_browser_ = CreateIncognitoBrowser(browser()->GetProfile());
      }
      return incognito_browser_->GetTabStripModel()->GetActiveWebContents();
    }
#endif  // !BUILDFLAG(IS_ANDROID)
    return chrome_test_utils::GetActiveWebContents(this);
  }

 private:
  void SetUpOnMainThread() override {
    SafeSearchPolicyTest::SetUpOnMainThread();

    https_server_.AddDefaultHandlers(GetChromeTestDataDir());

    https_server_.RegisterRequestMonitor(base::BindLambdaForTesting(
        [&](const net::test_server::HttpRequest& request) {
          net::HttpRequestHeaders headers;
          for (auto& header : request.headers)
            headers.SetHeader(header.first, header.second);
          base::AutoLock auto_lock(lock_);
          urls_requested_[request.relative_url] = headers;
        }));

    https_server_.SetCertHostnames(
        {"google.com", "www.google.com", "youtube.com"});
    ASSERT_TRUE(https_server_.Start());
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    SafeSearchPolicyTest::SetUpCommandLine(command_line);

    // The production code only allows known ports (80 for http and 443 for
    // https), but the test server runs on a random port.
    command_line->AppendSwitch(switches::kIgnoreGooglePortNumbers);
  }

  bool is_incognito() const { return GetParam(); }

  // TODO(https://crbug.com/423465927): Explore a better approach to make the
  // existing tests run with the prewarm feature enabled.
  test::ScopedPrewarmFeatureList scoped_prewarm_feature_list_{
      test::ScopedPrewarmFeatureList::PrewarmState::kDisabled};
  // Note for the google and youtube tests below, the throttles expect that
  // the URLs are to google.com or youtube.com. Networking code also
  // automatically upgrades http requests to these domains to https (see the
  // preload list in https://www.chromium.org/hsts). So as a result we need
  // to make the requests to an https server.
  net::EmbeddedTestServer https_server_;
  base::Lock lock_;
  std::map<std::string, net::HttpRequestHeaders> urls_requested_;
#if !BUILDFLAG(IS_ANDROID)
  raw_ptr<BrowserWindowInterface, AcrossTasksDanglingUntriaged>
      incognito_browser_ = nullptr;
#endif  // !BUILDFLAG(IS_ANDROID)
};

#if BUILDFLAG(IS_ANDROID)
// These tests cannot open an incognito window on Android, so they only run in
// the regular profile there.
INSTANTIATE_TEST_SUITE_P(, PolicyTestGoogle, ::testing::Values(false));
#else
INSTANTIATE_TEST_SUITE_P(, PolicyTestGoogle, ::testing::Bool());
#endif  // BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_P(PolicyTestGoogle, ForceGoogleSafeSearch) {
  ApplySafeSearchPolicy(std::nullopt,  // ForceSafeSearch (legacy)
                        base::Value(true),
                        std::nullopt,   // ForceYouTubeSafetyMode (legacy)
                        std::nullopt);  // ForceYouTubeRestrict

  GURL url = https_server()->GetURL("www.google.com",
                                    "/server-redirect?https://google.com/");
  CheckSafeSearch(GetWebContents(), true, url.spec());
}

IN_PROC_BROWSER_TEST_P(PolicyTestGoogle, ForceYouTubeRestrict) {
  GURL youtube_url(https_server()->GetURL("youtube.com", "/empty.html"));
  GURL youtube_script(https_server()->GetURL("youtube.com", "/json2.js"));
  for (int youtube_restrict_mode = safe_search_api::YOUTUBE_RESTRICT_OFF;
       youtube_restrict_mode < safe_search_api::YOUTUBE_RESTRICT_COUNT;
       ++youtube_restrict_mode) {
    ApplySafeSearchPolicy(std::nullopt,  // ForceSafeSearch (legacy)
                          std::nullopt,  // ForceGoogleSafeSearch
                          std::nullopt,  // ForceYouTubeSafetyMode (legacy)
                          base::Value(youtube_restrict_mode));
    {
      // First check frame requests.
      ASSERT_TRUE(
          chrome_test_utils::NavigateToURL(GetWebContents(), youtube_url));

      CheckYouTubeRestricted(youtube_restrict_mode,
                             urls_requested()[youtube_url.GetPath()]);
    }

    {
      // Now check subresource loads.
      FetchSubresource(GetWebContents(), youtube_script);

      CheckYouTubeRestricted(youtube_restrict_mode,
                             urls_requested()[youtube_script.GetPath()]);
    }

    if (youtube_restrict_mode != safe_search_api::YOUTUBE_RESTRICT_OFF) {
      // If a restriction is active, disable it while the page is open to check
      // that renderer rules are properly updated when a renderer is running.
      ApplySafeSearchPolicy(std::nullopt,  // ForceSafeSearch (legacy)
                            std::nullopt,  // ForceGoogleSafeSearch
                            std::nullopt,  // ForceYouTubeSafetyMode (legacy)
                            base::Value(safe_search_api::YOUTUBE_RESTRICT_OFF));
      FetchSubresource(GetWebContents(), youtube_script);

      CheckYouTubeRestricted(safe_search_api::YOUTUBE_RESTRICT_OFF,
                             urls_requested()[youtube_script.GetPath()]);
    }
  }
}

IN_PROC_BROWSER_TEST_P(PolicyTestGoogle, AllowedDomainsForApps) {
  for (int allowed_domains = 0; allowed_domains < 2; ++allowed_domains) {
    std::string allowed_domain;
    if (allowed_domains) {
      PolicyMap policies;
      allowed_domain = "foo.com";
      SetPolicy(&policies, key::kAllowedDomainsForApps,
                base::Value(allowed_domain));
      UpdateProviderPolicy(policies);
    }

    {
      // First check frame requests.
      GURL google_url = https_server()->GetURL("google.com", "/empty.html");
      ASSERT_TRUE(
          chrome_test_utils::NavigateToURL(GetWebContents(), google_url));

      CheckAllowedDomainsHeader(allowed_domain,
                                urls_requested()[google_url.GetPath()]);
    }

    {
      // Now check subresource loads.
      GURL google_script =
          https_server()->GetURL("google.com", "/result_queue.js");

      FetchSubresource(GetWebContents(), google_script);

      CheckAllowedDomainsHeader(allowed_domain,
                                urls_requested()[google_script.GetPath()]);
    }

    {
      // Double check that a frame to a non-Google url doesn't have the header.
      GURL non_google_url = https_server()->GetURL("/empty.html");
      ASSERT_TRUE(
          chrome_test_utils::NavigateToURL(GetWebContents(), non_google_url));

      CheckAllowedDomainsHeader(std::string(),
                                urls_requested()[non_google_url.GetPath()]);
    }
  }
}

}  // namespace policy
