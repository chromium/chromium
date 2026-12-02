// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/feedback/system_logs/log_sources/memory_details_log_source.h"

#include <memory>
#include <string>

#include "base/run_loop.h"
#include "base/test/bind.h"
#include "chrome/browser/memory_details.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/feedback/feedback_report.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "extensions/buildflags/buildflags.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/url_constants.h"

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "base/memory/scoped_refptr.h"
#include "chrome/browser/extensions/chrome_test_extension_loader.h"
#include "chrome/browser/profiles/profile.h"
#include "extensions/common/extension.h"
#include "extensions/test/test_extension_dir.h"
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

namespace system_logs {
namespace {

using ::testing::HasSubstr;
using ::testing::Not;

// The title of chrome/test/data/title2.html.
constexpr char kPageTitle[] = "Title Of Awesomeness";

class MemoryDetailsLogSourceTest : public InProcessBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(),
        embedded_test_server()->GetURL("mail.example.com", "/title2.html")));
  }

  SystemLogsResponse Fetch(MemoryDetailsLogSource& source) {
    base::RunLoop run_loop;
    SystemLogsResponse result;
    source.Fetch(base::BindLambdaForTesting(
        [&](std::unique_ptr<SystemLogsResponse> response) {
          result = std::move(*response);
          run_loop.Quit();
        }));
    run_loop.Run();
    return result;
  }
};

// The default, used by chrome://system and the Support Tool, keeps titles.
IN_PROC_BROWSER_TEST_F(MemoryDetailsLogSourceTest, Titles) {
  MemoryDetailsLogSource source;
  SystemLogsResponse response = Fetch(source);

  EXPECT_THAT(response[feedback::FeedbackReport::kMemUsageWithTabInfoKey],
              HasSubstr(kPageTitle));
  EXPECT_THAT(response["mem_usage"], Not(HasSubstr(kPageTitle)));
}

IN_PROC_BROWSER_TEST_F(MemoryDetailsLogSourceTest, Domains) {
  MemoryDetailsLogSource source(MemoryDetails::TabInfo::kDomains);
  SystemLogsResponse response = Fetch(source);

  const std::string& tab_info =
      response[feedback::FeedbackReport::kMemUsageWithTabInfoKey];
  EXPECT_THAT(tab_info, HasSubstr("[example.com]"));
  EXPECT_THAT(tab_info, Not(HasSubstr(kPageTitle)));
  EXPECT_THAT(tab_info, Not(HasSubstr("mail.example.com")));
  EXPECT_THAT(tab_info, Not(HasSubstr("title2")));
  EXPECT_THAT(response["mem_usage"], Not(HasSubstr("example.com")));
}

// Without a registrable domain, e.g. for an IP address, the host is logged.
IN_PROC_BROWSER_TEST_F(MemoryDetailsLogSourceTest, DomainsFallBackToHost) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title2.html")));
  MemoryDetailsLogSource source(MemoryDetails::TabInfo::kDomains);
  SystemLogsResponse response = Fetch(source);

  const std::string& tab_info =
      response[feedback::FeedbackReport::kMemUsageWithTabInfoKey];
  EXPECT_THAT(tab_info, HasSubstr("[127.0.0.1]"));
  EXPECT_THAT(tab_info, Not(HasSubstr(kPageTitle)));
}

// Without a host, e.g. for about:blank, the scheme is logged.
IN_PROC_BROWSER_TEST_F(MemoryDetailsLogSourceTest, DomainsFallBackToScheme) {
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL(url::kAboutBlankURL)));
  MemoryDetailsLogSource source(MemoryDetails::TabInfo::kDomains);
  SystemLogsResponse response = Fetch(source);

  EXPECT_THAT(response[feedback::FeedbackReport::kMemUsageWithTabInfoKey],
              HasSubstr("[about:]"));
}

// A domain shared by several pages in one process is listed once, with a count.
IN_PROC_BROWSER_TEST_F(MemoryDetailsLogSourceTest,
                       DomainsCountRepeatedDomains) {
  // Pages opened with window.open() share the opener's process.
  content::WebContents* opener = chrome_test_utils::GetActiveWebContents(this);
  const GURL popup_url =
      embedded_test_server()->GetURL("mail.example.com", "/title2.html");
  for (int i = 0; i < 2; ++i) {
    content::TestNavigationObserver popup_observer(popup_url);
    popup_observer.StartWatchingNewWebContents();
    ASSERT_TRUE(content::ExecJs(
        opener, content::JsReplace("window.open($1);", popup_url)));
    popup_observer.Wait();
    ASSERT_TRUE(popup_observer.last_navigation_succeeded());
  }
  MemoryDetailsLogSource source(MemoryDetails::TabInfo::kDomains);
  SystemLogsResponse response = Fetch(source);

  EXPECT_THAT(response[feedback::FeedbackReport::kMemUsageWithTabInfoKey],
              HasSubstr("[example.com x3]"));
}

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
// Extension pages are logged by extension name, which isn't PII, rather than by
// extension ID.
IN_PROC_BROWSER_TEST_F(MemoryDetailsLogSourceTest, DomainsKeepExtensionNames) {
  extensions::TestExtensionDir extension_dir;
  extension_dir.WriteManifest(R"({
        "name": "Memory Details Test Extension",
        "version": "1",
        "manifest_version": 3
      })");
  extension_dir.WriteFile(FILE_PATH_LITERAL("page.html"), "<html></html>");
  scoped_refptr<const extensions::Extension> extension =
      extensions::ChromeTestExtensionLoader(GetProfile())
          .LoadExtension(extension_dir.UnpackedPath());
  ASSERT_TRUE(extension);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), extension->ResolveExtensionURL("page.html")));

  MemoryDetailsLogSource source(MemoryDetails::TabInfo::kDomains);
  SystemLogsResponse response = Fetch(source);

  const std::string& tab_info =
      response[feedback::FeedbackReport::kMemUsageWithTabInfoKey];
  EXPECT_THAT(tab_info, HasSubstr("[Memory Details Test Extension]"));
  EXPECT_THAT(tab_info, Not(HasSubstr(extension->id())));
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

}  // namespace
}  // namespace system_logs
