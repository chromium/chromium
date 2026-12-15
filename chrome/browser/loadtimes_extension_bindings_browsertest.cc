// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string_view>

#include "base/values.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/platform_browser_test.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "url/gurl.h"

class LoadtimesExtensionBindingsTest : public PlatformBrowserTest {
 public:
  LoadtimesExtensionBindingsTest() = default;

  content::WebContents* GetActiveWebContents() {
    return chrome_test_utils::GetActiveWebContents(this);
  }

  void CompareBeforeAndAfter() {
    // TODO(simonjam): There's a race on whether or not first paint is populated
    // before we read them. We ought to test that too. Until the race is fixed,
    // zero it out so the test is stable.
    content::WebContents* contents = GetActiveWebContents();
    ASSERT_TRUE(content::ExecJs(contents,
                                "window.before.firstPaintAfterLoadTime = 0;"
                                "window.before.firstPaintTime = 0;"
                                "window.after.firstPaintAfterLoadTime = 0;"
                                "window.after.firstPaintTime = 0;"));

    std::string before =
        content::EvalJs(contents, "JSON.stringify(before)").ExtractString();
    std::string after =
        content::EvalJs(contents, "JSON.stringify(after)").ExtractString();
    EXPECT_EQ(before, after);
  }
};

IN_PROC_BROWSER_TEST_F(LoadtimesExtensionBindingsTest, LoadTimesSetup) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL plain_url = embedded_test_server()->GetURL("/simple.html");
  content::WebContents* contents = GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(contents, plain_url));
  ASSERT_TRUE(content::ExecJs(
      contents, "typeof(window.chrome.loadTimes().requestTime) === 'number'"));
  ASSERT_TRUE(content::ExecJs(
      contents,
      "typeof(window.chrome.loadTimes().connectionInfo) === 'string'"));
  ASSERT_TRUE(content::ExecJs(contents,
                              "typeof(window.chrome.csi().tran) === 'number'"));
}

IN_PROC_BROWSER_TEST_F(LoadtimesExtensionBindingsTest,
                       LoadTimesDoesNotInvokeChildFrameNamedChromeSetter) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL plain_url = embedded_test_server()->GetURL("/simple.html");
  content::WebContents* contents = GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(contents, plain_url));

  // Name the child frame via its grandchild so `outer`'s `LocalWindowProxy`
  // remains uninitialized until `outer.contentWindow.chrome` is accessed.
  static constexpr std::string_view kScript = R"(
    new Promise((resolve) => {
      const outer = document.createElement('iframe');
      outer.sandbox = 'allow-same-origin';
      outer.srcdoc =
          '<iframe srcdoc="<iframe name=below></iframe>"></iframe>';
      outer.onload = () => {
        const below = window.open('', 'below');
        const child = below.parent;
        child.name = 'chrome';

        let setterCalled = false;
        Object.defineProperty(child, 'loadTimes', {
          configurable: true,
          set() { setterCalled = true; },
        });
        Object.defineProperty(child, 'csi', {
          configurable: true,
          set() { setterCalled = true; },
        });

        const chromeObj = outer.contentWindow.chrome;
        resolve({
          setterCalled,
          isChildOfOuter:
              child !== below && child.parent === outer.contentWindow,
          isOwnChromeObject: chromeObj !== child,
          hasLoadTimes: typeof chromeObj.loadTimes === 'function',
          hasCsi: typeof chromeObj.csi === 'function',
        });
      };
      document.body.appendChild(outer);
    });
  )";

  EXPECT_EQ(base::DictValue()
                .Set("setterCalled", false)
                .Set("isChildOfOuter", true)
                .Set("isOwnChromeObject", true)
                .Set("hasLoadTimes", true)
                .Set("hasCsi", true),
            content::EvalJs(contents, kScript));
}

IN_PROC_BROWSER_TEST_F(LoadtimesExtensionBindingsTest,
                       LoadTimesDoesNotCrashWithCrossOriginChildNamedChrome) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL plain_url = embedded_test_server()->GetURL("/simple.html");
  content::WebContents* contents = GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(contents, plain_url));

  static constexpr std::string_view kScript = R"(
    new Promise((resolve) => {
      const outer = document.createElement('iframe');
      outer.sandbox = 'allow-same-origin';
      outer.srcdoc =
          '<iframe name="chrome" sandbox="" src="/simple.html"></iframe>';
      outer.onload = () => {
        const chromeObj = outer.contentWindow.chrome;
        resolve({
          isOwnChromeObject: chromeObj !== outer.contentWindow[0],
          hasLoadTimes: typeof chromeObj.loadTimes === 'function',
          hasCsi: typeof chromeObj.csi === 'function',
        });
      };
      document.body.appendChild(outer);
    });
  )";

  EXPECT_EQ(base::DictValue()
                .Set("isOwnChromeObject", true)
                .Set("hasLoadTimes", true)
                .Set("hasCsi", true),
            content::EvalJs(contents, kScript));
}

// TODO: crbug.com/329102379 - The test is flaky on all platforms.
IN_PROC_BROWSER_TEST_F(LoadtimesExtensionBindingsTest,
                       DISABLED_LoadTimesSameAfterClientInDocNavigation) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL plain_url = embedded_test_server()->GetURL("/simple.html");
  content::WebContents* contents = GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(contents, plain_url));
  ASSERT_TRUE(
      content::ExecJs(contents, "window.before = window.chrome.loadTimes()"));
  ASSERT_TRUE(content::ExecJs(
      contents, "window.location.href = window.location + \"#\""));
  ASSERT_TRUE(
      content::ExecJs(contents, "window.after = window.chrome.loadTimes()"));
  CompareBeforeAndAfter();
}

// TODO: crbug.com/329102379 - The test is flaky on all platforms.
IN_PROC_BROWSER_TEST_F(LoadtimesExtensionBindingsTest,
                       DISABLED_LoadTimesSameAfterUserInDocNavigation) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL plain_url = embedded_test_server()->GetURL("/simple.html");
  GURL hash_url(plain_url.spec() + "#");
  content::WebContents* contents = GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(contents, plain_url));
  ASSERT_TRUE(
      content::ExecJs(contents, "window.before = window.chrome.loadTimes()"));
  ASSERT_TRUE(content::NavigateToURL(contents, hash_url));
  ASSERT_TRUE(
      content::ExecJs(contents, "window.after = window.chrome.loadTimes()"));
  CompareBeforeAndAfter();
}
