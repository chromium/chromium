// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/nearby_sharing/nearby_sharing_service_impl.h"

#include <optional>
#include <string>

#include "base/strings/string_util.h"
#include "chrome/browser/nearby_sharing/nearby_sharing_service.h"
#include "chrome/browser/nearby_sharing/nearby_sharing_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace {

class OpenUrlNavigationObserver : public content::TestNavigationObserver {
 public:
  explicit OpenUrlNavigationObserver(const GURL& expected_target_url)
      : content::TestNavigationObserver(expected_target_url) {}
  ~OpenUrlNavigationObserver() override = default;

  std::optional<bool> is_renderer_initiated() const {
    return is_renderer_initiated_;
  }

  std::optional<ui::PageTransition> page_transition() const {
    return page_transition_;
  }

 protected:
  void NavigationOfInterestDidFinish(
      content::NavigationHandle* navigation_handle) override {
    is_renderer_initiated_ = navigation_handle->IsRendererInitiated();
    page_transition_ = navigation_handle->GetPageTransition();
  }

 private:
  std::optional<bool> is_renderer_initiated_;
  std::optional<ui::PageTransition> page_transition_;
};

class NearbySharingServiceImplBrowserTest : public InProcessBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

  NearbySharingService* GetNearbySharingService() {
    return NearbySharingServiceFactory::GetForBrowserContext(
        browser()->GetProfile());
  }

  void VerifyOpensUrlAsCrossSite(const GURL& target_url) {
    NearbySharingService* service = GetNearbySharingService();
    ASSERT_NE(nullptr, service);

    TabStripModel* tab_strip_model = browser()->GetTabStripModel();
    ASSERT_NE(nullptr, tab_strip_model);
    const size_t initial_browser_count =
        GlobalBrowserCollection::GetInstance()->GetSize();
    const int initial_tab_count = tab_strip_model->count();
    content::WebContents* initial_contents =
        tab_strip_model->GetActiveWebContents();

    OpenUrlNavigationObserver observer(target_url);
    observer.StartWatchingNewWebContents();
    service->OpenURL(target_url);
    observer.Wait();

    ASSERT_TRUE(observer.last_navigation_succeeded());
    EXPECT_EQ(target_url, observer.last_navigation_url());
    ASSERT_TRUE(observer.is_renderer_initiated().has_value());
    EXPECT_TRUE(*observer.is_renderer_initiated());
    ASSERT_TRUE(observer.last_initiator_origin().has_value());
    EXPECT_TRUE(observer.last_initiator_origin()->opaque());
    ASSERT_TRUE(observer.page_transition().has_value());
    EXPECT_TRUE(ui::PageTransitionTypeIncludingQualifiersIs(
        *observer.page_transition(),
        ui::PageTransitionFromInt(ui::PAGE_TRANSITION_LINK |
                                  ui::PAGE_TRANSITION_FROM_API)));

    EXPECT_EQ(initial_browser_count,
              GlobalBrowserCollection::GetInstance()->GetSize());
    EXPECT_EQ(initial_tab_count + 1, tab_strip_model->count());
    content::WebContents* new_contents =
        tab_strip_model->GetActiveWebContents();
    ASSERT_NE(nullptr, new_contents);
    EXPECT_NE(initial_contents, new_contents);
    EXPECT_EQ(target_url, new_contents->GetLastCommittedURL());

    EXPECT_EQ(false,
              content::EvalJs(new_contents, "navigator.userActivation.isActive",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));
    EXPECT_EQ(false, content::EvalJs(new_contents,
                                     "navigator.userActivation.hasBeenActive",
                                     content::EXECUTE_SCRIPT_NO_USER_GESTURE));

    const std::string headers = base::ToLowerASCII(
        content::EvalJs(new_contents,
                        "document.getElementById('request-headers').innerText",
                        content::EXECUTE_SCRIPT_NO_USER_GESTURE)
            .ExtractString());
    EXPECT_NE(std::string::npos, headers.find("sec-fetch-site: cross-site"))
        << headers;
    EXPECT_NE(std::string::npos, headers.find("samesite_lax=1")) << headers;
    EXPECT_EQ(std::string::npos, headers.find("samesite_strict=1")) << headers;
    EXPECT_EQ(std::string::npos, headers.find("referer:")) << headers;
  }
};

IN_PROC_BROWSER_TEST_F(NearbySharingServiceImplBrowserTest,
                       OpensHttpsUrlWithOpaqueInitiatorAndNoUserActivation) {
  const GURL target_url =
      embedded_https_test_server().GetURL("example.com", "/echoall?key=value");
  Profile* profile = browser()->GetProfile();
  ASSERT_TRUE(
      content::SetCookie(profile, target_url,
                         "samesite_strict=1; SameSite=Strict; Secure; Path=/"));
  ASSERT_TRUE(content::SetCookie(
      profile, target_url, "samesite_lax=1; SameSite=Lax; Secure; Path=/"));

  VerifyOpensUrlAsCrossSite(target_url);
}

IN_PROC_BROWSER_TEST_F(NearbySharingServiceImplBrowserTest,
                       OpensHttpUrlWithOpaqueInitiatorAndNoUserActivation) {
  // Use the loopback HTTP test server so the origin is potentially trustworthy
  // and receives Fetch Metadata headers while still exercising the http scheme.
  const GURL target_url = embedded_test_server()->GetURL("/echoall?key=value");
  ASSERT_EQ("http", target_url.scheme());
  Profile* profile = browser()->GetProfile();
  ASSERT_TRUE(content::SetCookie(profile, target_url,
                                 "samesite_strict=1; SameSite=Strict; Path=/"));
  ASSERT_TRUE(content::SetCookie(profile, target_url,
                                 "samesite_lax=1; SameSite=Lax; Path=/"));

  VerifyOpensUrlAsCrossSite(target_url);
}

IN_PROC_BROWSER_TEST_F(NearbySharingServiceImplBrowserTest,
                       IgnoresUnsupportedUrlSchemesAndInvalidUrls) {
  NearbySharingService* service = GetNearbySharingService();
  ASSERT_NE(nullptr, service);

  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_NE(nullptr, tab_strip_model);
  const size_t initial_browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();
  const int initial_tab_count = tab_strip_model->count();
  content::WebContents* initial_contents =
      tab_strip_model->GetActiveWebContents();
  ASSERT_NE(nullptr, initial_contents);
  const GURL initial_url = initial_contents->GetVisibleURL();

  for (const char* url_str :
       {"", "not a url", "chrome://settings", "chrome://os-settings",
        "about:blank", "file:///etc/hosts", "javascript:void(0)",
        "data:text/html,sample",
        "chrome-extension://abcdefghijklmnop/index.html"}) {
    SCOPED_TRACE(url_str);
    service->OpenURL(GURL(url_str));
    EXPECT_EQ(initial_browser_count,
              GlobalBrowserCollection::GetInstance()->GetSize());
    EXPECT_EQ(initial_tab_count, tab_strip_model->count());
    EXPECT_EQ(initial_contents, tab_strip_model->GetActiveWebContents());
    EXPECT_EQ(initial_url, initial_contents->GetVisibleURL());
  }
}

}  // namespace
