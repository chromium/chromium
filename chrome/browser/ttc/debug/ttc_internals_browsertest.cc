// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/functional/bind.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ttc/debug/ttc_debug_tools_service.h"
#include "chrome/browser/ttc/debug/ttc_internals_ui.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/platform_browser_test.h"
#include "components/prefs/pref_service.h"
#include "components/webui/chrome_urls/pref_names.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/devtools/console_message.mojom.h"
#include "url/gurl.h"

namespace ttc {
namespace {

class TtcInternalsBrowserTestBase : public PlatformBrowserTest {
 protected:
  content::WebContents* web_contents() {
    return chrome_test_utils::GetActiveWebContents(this);
  }
  Profile* profile() { return chrome_test_utils::GetProfile(this); }

  void EnableInternalDebugPages() {
    g_browser_process->local_state()->SetBoolean(
        chrome_urls::kInternalOnlyUisEnabled, true);
  }

  // Whether the active tab shows the TTC internals page itself, rather than
  // e.g. Chrome's page for disabled internal debugging pages.
  bool ShowsTtcInternals() {
    return content::EvalJs(web_contents(),
                           "!!document.getElementById('empty-state')")
        .ExtractBool();
  }
};

class TtcInternalsBrowserTest : public TtcInternalsBrowserTestBase {
 public:
  TtcInternalsBrowserTest() {
    feature_list_.InitWithFeatures({kTtc, kTtcDebugTools}, {});
  }

  void SetUpOnMainThread() override {
    TtcInternalsBrowserTestBase::SetUpOnMainThread();
    EnableInternalDebugPages();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(TtcInternalsBrowserTest, ShowsEmptyStateWithoutSession) {
  content::WebContentsConsoleObserver console(web_contents());
  console.SetFilter(base::BindRepeating(
      [](const content::WebContentsConsoleObserver::Message& message) {
        return message.log_level == blink::mojom::ConsoleMessageLevel::kError;
      }));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL(kTtcInternalsURL)));
  EXPECT_TRUE(ShowsTtcInternals());
  EXPECT_EQ(content::EvalJs(web_contents(), R"((() => {
    // `hidden` must actually hide, whatever the element's display style.
    const shown = id => {
      const node = document.getElementById(id);
      return !node.hidden && node.getClientRects().length > 0;
    };
    return [document.title, shown('empty-state')].join(',');
  })())"),
            "TTC internals,true");
  EXPECT_TRUE(console.messages().empty()) << console.GetMessageAt(0u);
}

class TtcInternalsDisabledDebugPagesBrowserTest
    : public TtcInternalsBrowserTestBase {
 public:
  TtcInternalsDisabledDebugPagesBrowserTest() {
    feature_list_.InitWithFeatures({kTtc, kTtcDebugTools}, {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Like every internal debugging page, chrome://ttc-internals needs internal
// debugging pages to be enabled in chrome://chrome-urls.
IN_PROC_BROWSER_TEST_F(TtcInternalsDisabledDebugPagesBrowserTest,
                       ShowsDisabledPage) {
  // Chrome shows its page for disabled internal debugging pages instead, but
  // keeps the URL.
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL(kTtcInternalsURL)));
  EXPECT_FALSE(ShowsTtcInternals());

  EnableInternalDebugPages();
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL(kTtcInternalsURL)));
  EXPECT_TRUE(ShowsTtcInternals());
}

class TtcInternalsFlagOffBrowserTest : public TtcInternalsBrowserTestBase {
 public:
  TtcInternalsFlagOffBrowserTest() {
    feature_list_.InitWithFeatures({kTtc}, {kTtcDebugTools});
  }

  void SetUpOnMainThread() override {
    TtcInternalsBrowserTestBase::SetUpOnMainThread();
    EnableInternalDebugPages();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(TtcInternalsFlagOffBrowserTest, PageDoesNotExist) {
  EXPECT_FALSE(TtcDebugToolsService::Get(profile()));
  // chrome:// URLs without a registered, enabled WebUI show an error page.
  EXPECT_FALSE(content::NavigateToURL(web_contents(), GURL(kTtcInternalsURL)));
  EXPECT_TRUE(web_contents()->GetPrimaryMainFrame()->IsErrorDocument());
}

}  // namespace
}  // namespace ttc
