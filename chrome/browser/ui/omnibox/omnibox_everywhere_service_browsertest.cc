// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/omnibox/omnibox_everywhere_service.h"

#include <map>
#include <memory>
#include <optional>
#include <string>

#include "base/functional/bind.h"
#include "base/synchronization/lock.h"
#include "base/test/scoped_feature_list.h"
#include "base/thread_annotations.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere_service_factory.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/omnibox/browser/autocomplete_controller.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace {

class OmniboxEverywhereServiceBrowserTest : public InProcessBrowserTest {
 public:
  explicit OmniboxEverywhereServiceBrowserTest(bool open_in_new_window) {
    feature_list_.InitWithFeatureState(
        omnibox::kOmniboxEverywhereNewWindowForAllQueries, open_in_new_window);
  }
  OmniboxEverywhereServiceBrowserTest()
      : OmniboxEverywhereServiceBrowserTest(/*open_in_new_window=*/false) {}
  ~OmniboxEverywhereServiceBrowserTest() override = default;

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    embedded_test_server()->RegisterRequestMonitor(base::BindRepeating(
        &OmniboxEverywhereServiceBrowserTest::MonitorRequest,
        base::Unretained(this)));
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  void TearDownOnMainThread() override {
    ASSERT_TRUE(embedded_test_server()->ShutdownAndWaitUntilComplete());
    InProcessBrowserTest::TearDownOnMainThread();
  }

 protected:
  // Returns the factory-owned service on Mac/Win, or creates a scoped instance
  // on other desktop platforms where the factory returns null.
  OmniboxEverywhereService& GetOrCreateService(
      std::unique_ptr<OmniboxEverywhereService>& owned_service) {
    Profile* profile = browser()->GetProfile();
    if (auto* service =
            OmniboxEverywhereServiceFactory::GetForProfile(profile)) {
      return *service;
    }
    owned_service = std::make_unique<OmniboxEverywhereService>(profile);
    return *owned_service;
  }

  void OpenCrossOriginRedirectWithExtraHeaders() {
    static constexpr char kEncodedPrompt[] = "hello%20world";
    static constexpr char kExtraHeaders[] =
        "X-Omnibox-Gemini: hello%20world\r\n";

    const GURL target_url =
        embedded_test_server()->GetURL("b.test", "/title1.html");
    const GURL redirect_url = embedded_test_server()->GetURL(
        "a.test", "/server-redirect?" + target_url.spec());

    std::unique_ptr<OmniboxEverywhereService> owned_service;
    OmniboxEverywhereService& service = GetOrCreateService(owned_service);

    content::TestNavigationObserver nav_observer(target_url);
    nav_observer.StartWatchingNewWebContents();
    service.OpenQueryUrl(redirect_url,
                         ui::mojom::WindowOpenDisposition::kCurrentTab,
                         ui::PAGE_TRANSITION_KEYWORD, kExtraHeaders);
    nav_observer.Wait();
    EXPECT_TRUE(nav_observer.last_navigation_succeeded());

    base::AutoLock lock(lock_);
    auto initial_it = gemini_headers_by_path_.find("/server-redirect");
    ASSERT_NE(initial_it, gemini_headers_by_path_.end());
    EXPECT_EQ(initial_it->second, kEncodedPrompt);

    auto redirected_it = gemini_headers_by_path_.find("/title1.html");
    ASSERT_NE(redirected_it, gemini_headers_by_path_.end());
    EXPECT_EQ(redirected_it->second, std::nullopt);
  }

 private:
  void MonitorRequest(const net::test_server::HttpRequest& request) {
    std::optional<std::string> header_value;
    if (auto it = request.headers.find(kOmniboxGeminiHeader);
        it != request.headers.end()) {
      header_value = it->second;
    }
    base::AutoLock lock(lock_);
    gemini_headers_by_path_[request.GetURL().GetPath()] = header_value;
  }

  base::test::ScopedFeatureList feature_list_;
  base::Lock lock_;
  std::map<std::string, std::optional<std::string>> gemini_headers_by_path_
      GUARDED_BY(lock_);
};

class OmniboxEverywhereServiceNewWindowBrowserTest
    : public OmniboxEverywhereServiceBrowserTest {
 public:
  OmniboxEverywhereServiceNewWindowBrowserTest()
      : OmniboxEverywhereServiceBrowserTest(/*open_in_new_window=*/true) {}
};

IN_PROC_BROWSER_TEST_F(
    OmniboxEverywhereServiceBrowserTest,
    OpenQueryUrlForwardsExtraHeadersAndStripsOnCrossOriginRedirect) {
  ASSERT_EQ(1, browser()->GetTabStripModel()->count());
  OpenCrossOriginRedirectWithExtraHeaders();
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
}

IN_PROC_BROWSER_TEST_F(
    OmniboxEverywhereServiceNewWindowBrowserTest,
    OpenQueryUrlForwardsExtraHeadersAndStripsOnCrossOriginRedirect) {
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  OpenCrossOriginRedirectWithExtraHeaders();
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
}

}  // namespace
