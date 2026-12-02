// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/feedback/system_logs/chrome_system_logs_fetcher.h"

#include <memory>
#include <optional>
#include <string>

#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/memory_details.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/feedback/features.h"
#include "components/feedback/feedback_report.h"
#include "components/feedback/system_logs/system_logs_fetcher.h"
#include "content/public/test/browser_test.h"
#include "extensions/buildflags/buildflags.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/profiles/profile.h"
#include "extensions/browser/api/extensions_api_client.h"
#include "extensions/browser/api/feedback_private/feedback_private_delegate.h"
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

namespace system_logs {
namespace {

using ::testing::HasSubstr;
using ::testing::Not;

// The title of chrome/test/data/title2.html.
constexpr char kPageTitle[] = "Title Of Awesomeness";

// Returns the open-tab entry of `response`, or std::nullopt if no logs were
// returned.
std::optional<std::string> GetTabInfo(
    std::unique_ptr<SystemLogsResponse> response) {
  if (!response) {
    return std::nullopt;
  }
  return (*response)[feedback::FeedbackReport::kMemUsageWithTabInfoKey];
}

// Runs `fetcher`, which deletes itself, and returns the open-tab entry.
std::optional<std::string> FetchTabInfo(SystemLogsFetcher* fetcher) {
  base::test::TestFuture<std::unique_ptr<SystemLogsResponse>> future;
  fetcher->Fetch(future.GetCallback());
  return GetTabInfo(future.Take());
}

class ChromeSystemLogsFetcherTest : public InProcessBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(),
        embedded_test_server()->GetURL("mail.example.com", "/title2.html")));
  }
};

IN_PROC_BROWSER_TEST_F(ChromeSystemLogsFetcherTest, DomainsTabInfo) {
  const std::optional<std::string> tab_info =
      FetchTabInfo(BuildChromeSystemLogsFetcher(
          GetProfile(), /*scrub_data=*/true, MemoryDetails::TabInfo::kDomains));
  ASSERT_TRUE(tab_info);

  EXPECT_THAT(*tab_info, HasSubstr("[example.com]"));
  EXPECT_THAT(*tab_info, Not(HasSubstr(kPageTitle)));
  EXPECT_THAT(*tab_info, Not(HasSubstr("mail.example.com")));
}

// Other users of the logs, e.g. "Store logs" in chrome://network, keep titles.
IN_PROC_BROWSER_TEST_F(ChromeSystemLogsFetcherTest, TitlesByDefault) {
  const std::optional<std::string> tab_info = FetchTabInfo(
      BuildChromeSystemLogsFetcher(GetProfile(), /*scrub_data=*/true));
  ASSERT_TRUE(tab_info);

  EXPECT_THAT(*tab_info, HasSubstr(kPageTitle));
}

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
// Fetches the logs as the feedback tool does, and returns the open-tab entry.
std::optional<std::string> FetchFeedbackTabInfo(Profile* profile) {
  base::test::TestFuture<std::unique_ptr<SystemLogsResponse>> future;
  extensions::ExtensionsAPIClient::Get()
      ->GetFeedbackPrivateDelegate()
      ->FetchSystemInformation(profile, future.GetCallback());
  return GetTabInfo(future.Take());
}

// The feedback tool identifies open tabs by domain.
IN_PROC_BROWSER_TEST_F(ChromeSystemLogsFetcherTest, FeedbackUsesDomains) {
  const std::optional<std::string> tab_info =
      FetchFeedbackTabInfo(GetProfile());
  ASSERT_TRUE(tab_info);

  EXPECT_THAT(*tab_info, HasSubstr("[example.com]"));
  EXPECT_THAT(*tab_info, Not(HasSubstr(kPageTitle)));
}

class ChromeSystemLogsFetcherKillSwitchTest
    : public ChromeSystemLogsFetcherTest {
 public:
  ChromeSystemLogsFetcherKillSwitchTest() {
    feature_list_.InitAndDisableFeature(
        feedback::features::kFeedbackTabDomainsOnly);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// With the kill switch off, the feedback tool keeps the titles.
IN_PROC_BROWSER_TEST_F(ChromeSystemLogsFetcherKillSwitchTest,
                       FeedbackUsesTitles) {
  const std::optional<std::string> tab_info =
      FetchFeedbackTabInfo(GetProfile());
  ASSERT_TRUE(tab_info);

  EXPECT_THAT(*tab_info, HasSubstr(kPageTitle));
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

}  // namespace
}  // namespace system_logs
