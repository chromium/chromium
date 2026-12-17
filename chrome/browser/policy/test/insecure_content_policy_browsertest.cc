// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <atomic>
#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/stack_allocated.h"
#include "base/values.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/content_settings/page_specific_content_settings_delegate.h"
#include "chrome/browser/policy/policy_test_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ssl/https_upgrades_interceptor.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/content_settings/browser/page_specific_content_settings.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace policy {

namespace {

class ScopedHttpsUpgradesPorts {
  STACK_ALLOCATED();

 public:
  ScopedHttpsUpgradesPorts(int http_port, int https_port) {
    HttpsUpgradesInterceptor::SetHttpPortForTesting(http_port);
    HttpsUpgradesInterceptor::SetHttpsPortForTesting(https_port);
  }
  ScopedHttpsUpgradesPorts(const ScopedHttpsUpgradesPorts&) = delete;
  ScopedHttpsUpgradesPorts& operator=(const ScopedHttpsUpgradesPorts&) = delete;
  ~ScopedHttpsUpgradesPorts() {
    HttpsUpgradesInterceptor::SetHttpPortForTesting(0);
    HttpsUpgradesInterceptor::SetHttpsPortForTesting(0);
  }
};

std::unique_ptr<net::test_server::HttpResponse> MakeNoStoreResponse(
    std::string_view content_type,
    std::string_view body) {
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);
  response->set_content_type(std::string(content_type));
  response->AddCustomHeader("Cache-Control", "no-store");
  response->set_content(std::string(body));
  return response;
}

}  // namespace

// Verifies `InsecureContentAllowedForUrls` and `InsecureContentBlockedForUrls`
// across active/passive mixed content, HTTPS upgrades, and Incognito profiles.
// Hit counters (`script_hits_`, `iframe_hits_`, `image_hits_`,
// `https_image_hits_`) are incremented on the `EmbeddedTestServer` thread and
// read on the test thread via `std::atomic<int>` after navigation or load
// promises resolve.
class InsecureContentPolicyTest : public PolicyTest {
 protected:
  void SetUpOnMainThread() override {
    PolicyTest::SetUpOnMainThread();
    embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
        &InsecureContentPolicyTest::HandleHttpRequest, base::Unretained(this)));
    embedded_https_test_server().RegisterRequestHandler(
        base::BindRepeating(&InsecureContentPolicyTest::HandleHttpsRequest,
                            base::Unretained(this)));
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

  std::unique_ptr<net::test_server::HttpResponse> HandleHttpRequest(
      const net::test_server::HttpRequest& request) {
    if (request.relative_url == "/mixed_script.js") {
      script_hits_.fetch_add(1, std::memory_order_relaxed);
      return MakeNoStoreResponse("application/javascript",
                                 "window.__mixedScriptRan = true;");
    }
    if (request.relative_url == "/mixed_iframe.html") {
      iframe_hits_.fetch_add(1, std::memory_order_relaxed);
      return MakeNoStoreResponse("text/html",
                                 "<!doctype html><body>mixed_iframe_ok</body>");
    }
    if (request.relative_url == "/mixed_image.svg") {
      image_hits_.fetch_add(1, std::memory_order_relaxed);
      return MakeNoStoreResponse("image/svg+xml",
                                 "<svg xmlns='http://www.w3.org/2000/svg' "
                                 "width='4' height='4'></svg>");
    }
    if (request.relative_url == "/title1.html") {
      return MakeNoStoreResponse("text/html",
                                 "<!doctype html><body>http_page</body>");
    }
    return nullptr;
  }

  std::unique_ptr<net::test_server::HttpResponse> HandleHttpsRequest(
      const net::test_server::HttpRequest& request) {
    if (request.relative_url == "/mixed_image.svg") {
      https_image_hits_.fetch_add(1, std::memory_order_relaxed);
      return MakeNoStoreResponse("image/svg+xml",
                                 "<svg xmlns='http://www.w3.org/2000/svg' "
                                 "width='4' height='4'></svg>");
    }
    return nullptr;
  }

  void SetInsecureContentPolicies(
      std::initializer_list<std::string_view> allowed_patterns,
      std::initializer_list<std::string_view> blocked_patterns) {
    PolicyMap policies;
    auto add_list = [&](const char* key,
                        std::initializer_list<std::string_view> patterns) {
      if (patterns.size() == 0) {
        return;
      }
      base::ListValue list;
      for (std::string_view pattern : patterns) {
        list.Append(pattern);
      }
      SetPolicy(&policies, key, base::Value(std::move(list)));
    };
    add_list(key::kInsecureContentAllowedForUrls, allowed_patterns);
    add_list(key::kInsecureContentBlockedForUrls, blocked_patterns);
    UpdateProviderPolicy(policies);
  }

  void SetInsecureContentAllowedForUrls(
      std::initializer_list<std::string_view> patterns) {
    SetInsecureContentPolicies(patterns, {});
  }

  void ClearInsecureContentAllowedForUrls() {
    UpdateProviderPolicy(PolicyMap());
  }

  bool TryLoadMixedScript(content::WebContents* web_contents,
                          const GURL& script_url) {
    return content::EvalJs(web_contents, content::JsReplace(
                                             R"(
        new Promise(resolve => {
          window.__mixedScriptRan = false;
          const s = document.createElement('script');
          s.src = $1;
          s.onload = () => resolve(window.__mixedScriptRan === true);
          s.onerror = () => resolve(false);
          document.head.appendChild(s);
        });
      )",
                                             script_url.spec()))
        .ExtractBool();
  }

  bool TryLoadMixedIframe(content::WebContents* web_contents,
                          const GURL& iframe_url) {
    content::TestNavigationManager manager(web_contents, iframe_url);
    EXPECT_TRUE(content::ExecJs(web_contents, content::JsReplace(
                                                  R"(
        const f = document.createElement('iframe');
        f.src = $1;
        document.body.appendChild(f);
      )",
                                                  iframe_url.spec())));
    EXPECT_TRUE(manager.WaitForNavigationFinished());
    return manager.was_successful();
  }

  bool TryLoadMixedImage(content::WebContents* web_contents,
                         const GURL& image_url) {
    return content::EvalJs(web_contents, content::JsReplace(
                                             R"(
        new Promise(resolve => {
          const img = document.createElement('img');
          img.onload = () => resolve(img.naturalWidth === 4);
          img.onerror = () => resolve(false);
          img.src = $1;
          document.body.appendChild(img);
        });
      )",
                                             image_url.spec()))
        .ExtractBool();
  }

  bool NavigateWithLinkTransition(content::WebContents* web_contents,
                                  const GURL& url,
                                  const GURL& expected_commit_url) {
    content::TestNavigationObserver observer(web_contents, 1);
    content::NavigationController::LoadURLParams params(url);
    params.transition_type = ui::PAGE_TRANSITION_LINK;
    web_contents->GetController().LoadURLWithParams(params);
    observer.Wait();
    return observer.last_navigation_succeeded() &&
           web_contents->GetLastCommittedURL() == expected_commit_url;
  }

  std::atomic<int> script_hits_{0};
  std::atomic<int> iframe_hits_{0};
  std::atomic<int> image_hits_{0};
  std::atomic<int> https_image_hits_{0};
};

IN_PROC_BROWSER_TEST_F(InsecureContentPolicyTest,
                       AllowsActiveSubresourceAndSubframeMixedContent) {
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  const GURL a_url =
      embedded_https_test_server().GetURL("a.com", "/title1.html");
  const GURL sub_a_url =
      embedded_https_test_server().GetURL("sub.a.com", "/title1.html");
  const GURL b_url =
      embedded_https_test_server().GetURL("b.com", "/title1.html");
  const GURL http_script_url =
      embedded_test_server()->GetURL("b.com", "/mixed_script.js");
  const GURL http_iframe_url =
      embedded_test_server()->GetURL("b.com", "/mixed_iframe.html");

  ASSERT_TRUE(content::NavigateToURL(web_contents, a_url));
  EXPECT_FALSE(TryLoadMixedScript(web_contents, http_script_url));
  EXPECT_FALSE(TryLoadMixedIframe(web_contents, http_iframe_url));
  EXPECT_EQ(0, script_hits_.load(std::memory_order_relaxed));
  EXPECT_EQ(0, iframe_hits_.load(std::memory_order_relaxed));

  SetInsecureContentAllowedForUrls({"[*.]a.com", "http://[invalid"});

  ASSERT_TRUE(content::NavigateToURL(web_contents, a_url));
  EXPECT_TRUE(TryLoadMixedScript(web_contents, http_script_url));
  EXPECT_TRUE(TryLoadMixedIframe(web_contents, http_iframe_url));
  EXPECT_EQ(1, script_hits_.load(std::memory_order_relaxed));
  EXPECT_EQ(1, iframe_hits_.load(std::memory_order_relaxed));

  ASSERT_TRUE(content::NavigateToURL(web_contents, sub_a_url));
  EXPECT_TRUE(TryLoadMixedScript(web_contents, http_script_url));
  EXPECT_TRUE(TryLoadMixedIframe(web_contents, http_iframe_url));
  EXPECT_EQ(2, script_hits_.load(std::memory_order_relaxed));
  EXPECT_EQ(2, iframe_hits_.load(std::memory_order_relaxed));

  ASSERT_TRUE(content::NavigateToURL(web_contents, b_url));
  EXPECT_FALSE(TryLoadMixedScript(web_contents, http_script_url));
  EXPECT_FALSE(TryLoadMixedIframe(web_contents, http_iframe_url));
  EXPECT_EQ(2, script_hits_.load(std::memory_order_relaxed));
  EXPECT_EQ(2, iframe_hits_.load(std::memory_order_relaxed));

  // Narrower `InsecureContentBlockedForUrls` exclusion overrides the wildcard
  // allowlist for `sub.a.com` while leaving `a.com` allowed.
  SetInsecureContentPolicies({"[*.]a.com"}, {"https://sub.a.com"});
  ASSERT_TRUE(content::NavigateToURL(web_contents, sub_a_url));
  EXPECT_FALSE(TryLoadMixedScript(web_contents, http_script_url));
  EXPECT_FALSE(TryLoadMixedIframe(web_contents, http_iframe_url));
  EXPECT_EQ(2, script_hits_.load(std::memory_order_relaxed));
  EXPECT_EQ(2, iframe_hits_.load(std::memory_order_relaxed));

  ASSERT_TRUE(content::NavigateToURL(web_contents, a_url));
  EXPECT_TRUE(TryLoadMixedScript(web_contents, http_script_url));
  EXPECT_TRUE(TryLoadMixedIframe(web_contents, http_iframe_url));
  EXPECT_EQ(3, script_hits_.load(std::memory_order_relaxed));
  EXPECT_EQ(3, iframe_hits_.load(std::memory_order_relaxed));

  // Clearing `InsecureContentBlockedForUrls` dynamically restores allowlist
  // behavior for `sub.a.com`.
  SetInsecureContentAllowedForUrls({"[*.]a.com"});
  ASSERT_TRUE(content::NavigateToURL(web_contents, sub_a_url));
  EXPECT_TRUE(TryLoadMixedScript(web_contents, http_script_url));
  EXPECT_TRUE(TryLoadMixedIframe(web_contents, http_iframe_url));
  EXPECT_EQ(4, script_hits_.load(std::memory_order_relaxed));
  EXPECT_EQ(4, iframe_hits_.load(std::memory_order_relaxed));

  ClearInsecureContentAllowedForUrls();

  ASSERT_TRUE(content::NavigateToURL(web_contents, a_url));
  EXPECT_FALSE(TryLoadMixedScript(web_contents, http_script_url));
  EXPECT_FALSE(TryLoadMixedIframe(web_contents, http_iframe_url));
  EXPECT_EQ(4, script_hits_.load(std::memory_order_relaxed));
  EXPECT_EQ(4, iframe_hits_.load(std::memory_order_relaxed));
}

IN_PROC_BROWSER_TEST_F(InsecureContentPolicyTest,
                       DisablesPassiveMixedContentAutoupgrade) {
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  const GURL a_url =
      embedded_https_test_server().GetURL("a.com", "/title1.html");
  const GURL b_url =
      embedded_https_test_server().GetURL("b.com", "/title1.html");
  const GURL http_image_url =
      embedded_test_server()->GetURL("b.com", "/mixed_image.svg");
  GURL::Replacements to_http;
  to_http.SetSchemeStr("http");
  const GURL upgraded_port_image_url = embedded_https_test_server()
                                           .GetURL("b.com", "/mixed_image.svg")
                                           .ReplaceComponents(to_http);

  // When autoupgrade is active, Blink upgrades http://<https_port> to
  // https://<https_port>, hitting the HTTPS server.
  ASSERT_TRUE(content::NavigateToURL(web_contents, a_url));
  EXPECT_TRUE(TryLoadMixedImage(web_contents, upgraded_port_image_url));
  EXPECT_EQ(0, image_hits_.load(std::memory_order_relaxed));
  EXPECT_EQ(1, https_image_hits_.load(std::memory_order_relaxed));

  SetInsecureContentAllowedForUrls({"https://a.com"});

  // On an allowed origin, autoupgrade is disabled: plain HTTP succeeds against
  // the HTTP server, and plain HTTP against the HTTPS server fails without
  // upgrading.
  ASSERT_TRUE(content::NavigateToURL(web_contents, a_url));
  EXPECT_TRUE(TryLoadMixedImage(web_contents, http_image_url));
  EXPECT_EQ(1, image_hits_.load(std::memory_order_relaxed));
  EXPECT_FALSE(TryLoadMixedImage(web_contents, upgraded_port_image_url));
  EXPECT_EQ(1, https_image_hits_.load(std::memory_order_relaxed));

  // Unlisted origins still autoupgrade passive mixed content.
  ASSERT_TRUE(content::NavigateToURL(web_contents, b_url));
  EXPECT_TRUE(TryLoadMixedImage(web_contents, upgraded_port_image_url));
  EXPECT_EQ(1, image_hits_.load(std::memory_order_relaxed));
  EXPECT_EQ(2, https_image_hits_.load(std::memory_order_relaxed));

  ClearInsecureContentAllowedForUrls();

  // Dynamic refresh re-enables autoupgrade on subsequent navigations.
  ASSERT_TRUE(content::NavigateToURL(web_contents, a_url));
  EXPECT_TRUE(TryLoadMixedImage(web_contents, upgraded_port_image_url));
  EXPECT_EQ(1, image_hits_.load(std::memory_order_relaxed));
  EXPECT_EQ(3, https_image_hits_.load(std::memory_order_relaxed));
}

IN_PROC_BROWSER_TEST_F(InsecureContentPolicyTest,
                       DisablesHttpsUpgradesForAllowedOrigin) {
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  chrome_test_utils::GetProfile(this)->GetPrefs()->SetBoolean(
      prefs::kHttpsOnlyModeEnabled, false);

  ScopedHttpsUpgradesPorts ports(embedded_test_server()->port(),
                                 embedded_https_test_server().port());

  const GURL http_a_url =
      embedded_test_server()->GetURL("a.com", "/title1.html");
  const GURL https_a_url =
      embedded_https_test_server().GetURL("a.com", "/title1.html");
  const GURL http_b_url =
      embedded_test_server()->GetURL("b.com", "/title1.html");
  const GURL https_b_url =
      embedded_https_test_server().GetURL("b.com", "/title1.html");

  EXPECT_TRUE(
      NavigateWithLinkTransition(web_contents, http_a_url, https_a_url));

  SetInsecureContentAllowedForUrls({"https://a.com"});

  EXPECT_TRUE(NavigateWithLinkTransition(web_contents, http_a_url, http_a_url));
  EXPECT_TRUE(
      NavigateWithLinkTransition(web_contents, http_b_url, https_b_url));

  ClearInsecureContentAllowedForUrls();

  EXPECT_TRUE(
      NavigateWithLinkTransition(web_contents, http_a_url, https_a_url));
}

IN_PROC_BROWSER_TEST_F(InsecureContentPolicyTest,
                       AppliesInOffTheRecordProfile) {
  SetInsecureContentAllowedForUrls({"https://a.com"});

  Profile* otr_profile =
      chrome_test_utils::GetProfile(this)->GetPrimaryOTRProfile(
          /*create_if_needed=*/true);
  const GURL a_url =
      embedded_https_test_server().GetURL("a.com", "/title1.html");
  const GURL b_url =
      embedded_https_test_server().GetURL("b.com", "/title1.html");
  const GURL http_script_url =
      embedded_test_server()->GetURL("b.com", "/mixed_script.js");

  HostContentSettingsMap* otr_settings =
      HostContentSettingsMapFactory::GetForProfile(otr_profile);
  ASSERT_TRUE(otr_settings);
  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            otr_settings->GetContentSetting(a_url, GURL(),
                                            ContentSettingsType::MIXEDSCRIPT));
  EXPECT_EQ(CONTENT_SETTING_BLOCK,
            otr_settings->GetContentSetting(b_url, GURL(),
                                            ContentSettingsType::MIXEDSCRIPT));

  std::unique_ptr<content::WebContents> otr_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(otr_profile));
  content_settings::PageSpecificContentSettings::CreateForWebContents(
      otr_contents.get(), std::make_unique<PageSpecificContentSettingsDelegate>(
                              otr_contents.get()));

  ASSERT_TRUE(content::NavigateToURL(otr_contents.get(), a_url));
  EXPECT_TRUE(TryLoadMixedScript(otr_contents.get(), http_script_url));
  EXPECT_EQ(1, script_hits_.load(std::memory_order_relaxed));

  ASSERT_TRUE(content::NavigateToURL(otr_contents.get(), b_url));
  EXPECT_FALSE(TryLoadMixedScript(otr_contents.get(), http_script_url));
  EXPECT_EQ(1, script_hits_.load(std::memory_order_relaxed));

  ClearInsecureContentAllowedForUrls();

  ASSERT_TRUE(content::NavigateToURL(otr_contents.get(), a_url));
  EXPECT_FALSE(TryLoadMixedScript(otr_contents.get(), http_script_url));
  EXPECT_EQ(1, script_hits_.load(std::memory_order_relaxed));
}

}  // namespace policy
