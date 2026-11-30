// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/check.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/browsing_data/chrome_browsing_data_model_delegate.h"
#include "chrome/browser/browsing_data/counters/site_data_counting_helper.h"
#include "chrome/browser/enterprise/isolated_mode/test/isolated_mode_browsing_data_browsertest_base.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/browsing_data/content/browsing_data_model.h"
#include "components/browsing_data/content/browsing_data_test_util.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace enterprise_isolated_mode {

namespace {

constexpr char kCanaryHost[] = "isolated-storage-canary.example";

int GetSiteDataCount(content::WebContents* web_contents) {
  CHECK(web_contents);
  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  base::test::TestFuture<int> future;
  (new SiteDataCountingHelper(profile, base::Time(), base::Time::Max(),
                              future.GetCallback()))
      ->CountAndDestroySelfWhenFinished();
  return future.Get();
}

size_t GetTotalModelCount(BrowserWindowInterface* target_browser) {
  CHECK(target_browser);
  Profile* profile = target_browser->GetProfile();
  base::test::TestFuture<std::unique_ptr<BrowsingDataModel>> future;
  BrowsingDataModel::BuildFromDisk(
      profile, ChromeBrowsingDataModelDelegate::CreateForProfile(profile),
      future.GetCallback());
  return future.Take()->size();
}

}  // namespace

class IsolatedModeBrowsingDataBrowserTest
    : public IsolatedModeBrowsingDataBrowserTestBase {
 protected:
  // IsolatedModeBrowsingDataBrowserTestBase:
  std::vector<std::string> GetHttpsCertHostnames() const override {
    return {kCanaryHost};
  }
};

// Baseline web storage forensic check in Isolated Mode: exercises Cookie,
// LocalStorage, FileSystem, SessionStorage, IndexedDb, ServiceWorker, and
// CacheStorage on a unique canary origin and verifies zero disk or
// cross-profile residue after session termination.
IN_PROC_BROWSER_TEST_F(IsolatedModeBrowsingDataBrowserTest,
                       StorageDoesntWriteToDisk) {
  BrowserWindowInterface* regular_browser = browser();
  BrowserWindowInterface* isolated_browser = CreateIsolatedModeBrowser();
  content::WebContents* isolated_contents =
      GetActiveWebContents(isolated_browser);

  ASSERT_EQ(GetSiteDataCount(isolated_contents), 0);
  EXPECT_EQ(GetTotalModelCount(isolated_browser), 0u);

  const GURL url = GetHttpsURL(kCanaryHost, "/browsing_data/site_data.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(isolated_browser, url));

  static constexpr std::string_view kStorageTypes[] = {
      "Cookie",    "LocalStorage",  "FileSystem",   "SessionStorage",
      "IndexedDb", "ServiceWorker", "CacheStorage",
  };
  for (std::string_view type : kStorageTypes) {
    browsing_data_test_util::SetDataForType(std::string(type),
                                            isolated_contents);
    EXPECT_TRUE(browsing_data_test_util::HasDataForType(std::string(type),
                                                        isolated_contents))
        << "Data was not persisted for type: " << type;
  }
  EXPECT_EQ(GetSiteDataCount(isolated_contents), 1);
  EXPECT_EQ(GetTotalModelCount(isolated_browser), 1u);

  // Regular profile must remain untouched.
  EXPECT_EQ(GetSiteDataCount(GetActiveWebContents(regular_browser)), 0);
  EXPECT_EQ(GetTotalModelCount(regular_browser), 0u);

  ASSERT_NO_FATAL_FAILURE(
      CloseIsolatedBrowserAndVerifyClean(isolated_browser, {kCanaryHost}));

  // Reopen a fresh Isolated Mode session and verify none of the prior storage
  // carries over.
  BrowserWindowInterface* new_isolated_browser = CreateIsolatedModeBrowser();
  content::WebContents* new_isolated_contents =
      GetActiveWebContents(new_isolated_browser);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(new_isolated_browser, url));
  EXPECT_EQ(GetSiteDataCount(new_isolated_contents), 0);
  EXPECT_EQ(GetTotalModelCount(new_isolated_browser), 0u);
  for (std::string_view type : kStorageTypes) {
    EXPECT_FALSE(browsing_data_test_util::HasDataForType(std::string(type),
                                                         new_isolated_contents))
        << "Data carried over to new Isolated Mode session for type: " << type;
  }
  CloseIsolatedBrowserAndVerifyClean(new_isolated_browser, {kCanaryHost});
}

}  // namespace enterprise_isolated_mode
