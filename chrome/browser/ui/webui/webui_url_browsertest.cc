// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/functional/bind.h"
#include "base/strings/string_util.h"
#include "base/test/scoped_run_loop_timeout.h"
#include "base/test/test_timeouts.h"
#include "build/build_config.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/webui/web_ui_all_urls_browser_test.h"
#include "chrome/browser/ui/webui/webui_urls_for_test.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "content/public/browser/webui_config_map.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace {

using WebUIUrlBrowserTest = ::InProcessBrowserTest;

std::string GetOrigin(std::string_view url) {
  return url::Origin::Resolve(GURL(url), url::Origin()).Serialize();
}

}  // namespace

// Tests that all registered WebUIs have their URL listed in kChromeUrls or in
// kChromeUntestedUrls, so that basic sanity checks can run on them.
IN_PROC_BROWSER_TEST_F(WebUIUrlBrowserTest, UrlsInTestList) {
  const absl::flat_hash_set<std::string> origins_in_test_list = []() {
    absl::flat_hash_set<std::string> origins;
    for (std::string_view url : GetChromeUrlsForTest()) {
      origins.insert(GetOrigin(url));
    }
    for (std::string_view url : GetUntestedChromeUrlsForTest()) {
      origins.insert(GetOrigin(url));
    }
    return origins;
  }();

  std::vector<std::string> missing_entries;
  for (const content::WebUIConfigInfo& config_info :
       content::WebUIConfigMap::GetInstance().GetWebUIConfigList(
           /*browser_context=*/nullptr)) {
    const std::string registered_url = config_info.origin.Serialize();
    if (!origins_in_test_list.contains(registered_url)) {
      missing_entries.push_back(registered_url);
    }
  }

  EXPECT_TRUE(missing_entries.empty())
      << "Please add this URL to kChromeUrls in "
         "//chrome/browser/ui/webui/webui_urls_for_test.h:"
      << std::endl
      << base::JoinString(missing_entries, "\n");
}

static const char* const kConsoleErrorUrls[] = {
#if BUILDFLAG(IS_CHROMEOS)
    "chrome-untrusted://os-feedback",
    // TODO(b/300875336): Navigating to chrome://cloud-upload causes an
    // assertion failure because there are no dialog args.
    "chrome://cloud-upload",
    "chrome://crostini-installer",
    // TODO(https://crbug.com/487113801): Fix file manager flaky console
    // errors on load.
    "chrome://file-manager",
    "chrome://office-fallback",
    "chrome://os-feedback",
    "chrome://parent-access",
    "chrome://personalization",
    "chrome://smb-credentials-dialog",
#if !defined(NDEBUG)
    // TODO(crbug.com/511254271): Flaky console errors on ChromeOS debug.
    "chrome://prefs-internals",
#endif
#else
    "chrome://signin-email-confirmation",
#if BUILDFLAG(IS_LINUX)
    // TODO(crbug.com/512775747): Fix crash error when navigating to
    // signin-internals.
    "chrome://signin-internals",
#endif
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
    // TODO(crbug.com/551624158): Fix console errors on Linux and Windows.
    "chrome://organizer-panel.top-chrome",
#endif
#endif
};

// URLs known to be slow to load leading to test flakiness.
static constexpr const char* const kSlowChromeUrls[] = {
#if BUILDFLAG(IS_LINUX)
    "chrome://prefs-internals",
#else
    // Placeholder entry to prevent zero-sized array which causes template
    // instantiation failures with std::ranges algorithms in
    // std::ranges::contains.
    "",
#endif
};

bool ShouldCheckConsoleErrors(std::string_view url) {
  if (std::ranges::contains(kConsoleErrorUrls, url)) {
    return false;
  }
#if BUILDFLAG(IS_CHROMEOS)
  // TODO(crbug.com/544452049): Re-enable console error checks on ChromeOS.
  // The failing URLs are:
  // - new_tab_page
  // - newtab
  return false;
#else
  return true;
#endif
}

class WebUIUrlChecksTest : public WebUIAllUrlsBrowserTest {
 public:
  void CheckUrl(std::string_view url) {
    std::unique_ptr<base::test::ScopedRunLoopTimeout> timeout;
    if (std::ranges::contains(kSlowChromeUrls, url)) {
      timeout = std::make_unique<base::test::ScopedRunLoopTimeout>(
          FROM_HERE, TestTimeouts::test_launcher_timeout());
    }

    content::WebContents* content =
        browser()->tab_strip_model()->GetActiveWebContents();

    // Observe Trusted Types violations and console/network errors during the
    // page load, and tear down all observers before probing Trusted Types
    // enforcement (which intentionally triggers a Trusted Types error).
    {
      const std::string kTrustedTypesMessageFilter =
          "*Creating a TrustedTypePolicy * violates the following Content "
          "Security Policy directive *";
      content::WebContentsConsoleObserver trusted_types_observer(content);
      trusted_types_observer.SetPattern(kTrustedTypesMessageFilter);

      const bool check_console_errors = ShouldCheckConsoleErrors(url);
      std::optional<content::DevToolsInspectorLogWatcher> log_watcher;
      std::optional<content::WebContentsConsoleObserver> console_observer;
      if (check_console_errors) {
        auto console_error_filter =
            [](const content::WebContentsConsoleObserver::Message& message) {
              return message.log_level ==
                     blink::mojom::ConsoleMessageLevel::kError;
            };
        // Watches for any network load errors.
        log_watcher.emplace(content);
        // Watches for console errors.
        console_observer.emplace(content);
        console_observer->SetFilter(base::BindRepeating(console_error_filter));
      }

      ASSERT_TRUE(embedded_test_server()->Start());
      ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL(url)));
      ASSERT_TRUE(content::WaitForLoadStop(content));

      EXPECT_TRUE(trusted_types_observer.messages().empty());
      if (check_console_errors) {
        EXPECT_TRUE(console_observer->messages().empty());
        log_watcher->FlushAndStopWatching();
        EXPECT_EQ(log_watcher->last_message(), "");
      }
    }

    // TODO(crbug.com/488078915): Re-enable TrustedTypesEnabled check on macOS.
#if !BUILDFLAG(IS_MAC)
    // Verify that Trusted Types checks are actually enabled for all
    // `kChromeUrls`.
    const char kIsTrustedTypesEnabled[] =
        "(function isTrustedTypesEnabled() {"
        "  try {"
        "    document.body.innerHTML = 'foo';"
        "  } catch(e) {"
        "    return true;"
        "  }"
        "  return false;"
        "})();";

    EXPECT_EQ(true, EvalJs(content, kIsTrustedTypesEnabled,
                           content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                           1 /* world_id */));
#endif
  }
};

// Verify that loading each URL in `kChromeUrls` has no Trusted Types
// violations, no console/network errors (except known exclusions), and has
// Trusted Types enabled.
// Note: If one test case fails console error checks, move the failing WebUI
// URL to the untested list in webui_urls_for_test.h or to `kConsoleErrorUrls`
// in this file. DO NOT globally disable all tests in this suite, as this causes
// valuable test coverage to be lost for new and existing UIs.
IN_PROC_BROWSER_TEST_P(WebUIUrlChecksTest, TrustedTypesAndNoConsoleErrors) {
  CheckUrl(GetParam());
  WaitBeforeNavigation();
}

INSTANTIATE_TEST_SUITE_P(,
                         WebUIUrlChecksTest,
                         testing::ValuesIn(GetChromeUrlsForTest()),
                         WebUIAllUrlsBrowserTest::ParamInfoToString);
