// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stddef.h>

#include <string>
#include <string_view>

#include "base/files/file_path.h"
#include "base/strings/stringprintf.h"
#include "base/values.h"
#include "chrome/browser/extensions/extension_browsertest.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/profiles/profile.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_devtools_protocol_client.h"
#include "extensions/browser/background_script_executor.h"
#include "extensions/browser/extension_api_frame_id_map.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_id.h"
#include "extensions/test/test_extension_dir.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/origin.h"

namespace extensions {

namespace {

// Counts the JS contexts of a tab with the DevTools protocol. This is the same
// list of contexts that the DevTools console shows.
class ContextCounter : public content::TestDevToolsProtocolClient {
 public:
  // Returns the number of JS contexts with `origin` that `web_contents` keeps
  // alive in all of its frames.
  size_t CountContextsWithOrigin(content::WebContents* web_contents,
                                 const std::string& origin) {
    AttachToWebContents(web_contents);

    // Collect garbage first. Then the count has only the contexts that the tab
    // keeps alive, and none that only wait for collection.
    EXPECT_TRUE(SendCommandSync("HeapProfiler.collectGarbage"));

    // `Runtime.enable` sends one notification for each context before it
    // responds.
    EXPECT_TRUE(SendCommandSync("Runtime.enable"));
    size_t count = 0;
    while (HasExistingNotification("Runtime.executionContextCreated")) {
      const base::DictValue notification = WaitForNotification(
          "Runtime.executionContextCreated", /*allow_existing=*/true);
      if (notification.FindStrByDottedPath("context.origin") == origin) {
        ++count;
      }
    }

    DetachProtocolClient();
    return count;
  }
};

}  // namespace

// Tests what happens to the content script contexts of an open tab when their
// extension is reloaded.
//
// A stale context mentioned below is a content script context from before a
// reload. The reloaded extension does not use it, because its scripts run in a
// new context.
class ContentScriptReloadBrowserTest : public ExtensionBrowserTest {
 public:
  void SetUpOnMainThread() override {
    ExtensionBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
  }

 protected:
  const ExtensionId& extension_id() const { return extension_id_; }

  content::RenderFrameHost* main_frame() {
    return GetActiveWebContents()->GetPrimaryMainFrame();
  }

  content::RenderFrameHost* iframe() {
    return content::ChildFrameAt(main_frame(), /*index=*/0);
  }

  // Loads an unpacked extension that can inject scripts into any page.
  [[nodiscard]] bool LoadTestExtension() {
    static constexpr char kManifest[] = R"({
          "name": "Content script reload test",
          "version": "1.0",
          "manifest_version": 3,
          "background": {"service_worker": "background.js"},
          "permissions": ["scripting"],
          "host_permissions": ["<all_urls>"]
        })";
    extension_dir_.WriteManifest(kManifest);
    extension_dir_.WriteFile(FILE_PATH_LITERAL("background.js"), "");
    const Extension* extension = LoadExtension(extension_dir_.UnpackedPath());
    if (!extension) {
      return false;
    }
    extension_id_ = extension->id();
    extension_origin_ = extension->origin().Serialize();
    return true;
  }

  // Opens the web page at `relative_url` on the test server. No content script
  // runs in this page until a test injects one.
  [[nodiscard]] bool OpenPage(std::string_view relative_url) {
    return NavigateToURL(
        GetActiveWebContents(),
        embedded_test_server()->GetURL("example.com", relative_url));
  }

  // Injects a content script into `frame` with
  // `chrome.scripting.executeScript()`. The tests use this API because a
  // content script from the manifest runs only when a page loads. It does not
  // run again in an open page after a reload. Both kinds of content script run
  // in the same content script context.
  [[nodiscard]] testing::AssertionResult InjectContentScript(
      content::RenderFrameHost* frame) {
    static constexpr char kInjectContentScript[] = R"(
        chrome.scripting.executeScript({
          target: {tabId: %d, frameIds: [%d]},
          func: () => {},
        }).then(() => chrome.test.sendScriptResult('injected'),
                (error) => chrome.test.sendScriptResult(error.message));)";
    base::Value result;
    {
      SCOPED_TRACE("Waiting for the content script injection");
      result = BackgroundScriptExecutor::ExecuteScript(
          profile(), extension_id_,
          base::StringPrintf(kInjectContentScript,
                             ExtensionTabUtil::GetTabId(GetActiveWebContents()),
                             ExtensionApiFrameIdMap::GetFrameId(frame)),
          BackgroundScriptExecutor::ResultCapture::kSendScriptResult);
    }
    if (result != "injected") {
      return testing::AssertionFailure() << result;
    }
    return testing::AssertionSuccess();
  }

  // Returns the number of content script contexts of the extension that the
  // active tab keeps alive. The count includes stale contexts. DevTools
  // reports a content script context with the origin of its extension.
  size_t GetContentScriptContextCount() {
    return ContextCounter().CountContextsWithOrigin(GetActiveWebContents(),
                                                    extension_origin_);
  }

 private:
  TestExtensionDir extension_dir_;
  ExtensionId extension_id_;
  std::string extension_origin_;
};

// Tests that each reload of an extension leaves one more stale content script
// context in an open tab.
// TODO(crbug.com/580287553): When the tab releases stale contexts, rename
// this test and expect one context after each injection.
IN_PROC_BROWSER_TEST_F(ContentScriptReloadBrowserTest,
                       OldContextsStayAliveAfterReload) {
  ASSERT_TRUE(LoadTestExtension());
  ASSERT_TRUE(OpenPage("/title1.html"));

  ASSERT_TRUE(InjectContentScript(main_frame()));
  ASSERT_EQ(1u, GetContentScriptContextCount());

  ReloadExtension(extension_id());
  // TODO(crbug.com/580287553): Expect 0 when the tab releases stale contexts.
  // The check may have to wait until the renderer handles the unload first.
  EXPECT_EQ(1u, GetContentScriptContextCount());
  ASSERT_TRUE(InjectContentScript(main_frame()));
  EXPECT_EQ(2u, GetContentScriptContextCount());

  ReloadExtension(extension_id());
  // TODO(crbug.com/580287553): Expect 0 when the tab releases stale contexts.
  // The check may have to wait until the renderer handles the unload first.
  EXPECT_EQ(2u, GetContentScriptContextCount());
  ASSERT_TRUE(InjectContentScript(main_frame()));
  EXPECT_EQ(3u, GetContentScriptContextCount());
}

// Tests that a second injection without a reload uses the existing content
// script context. This shows that the stale contexts in the other tests come
// from the reload.
IN_PROC_BROWSER_TEST_F(ContentScriptReloadBrowserTest,
                       InjectionWithoutReloadReusesContext) {
  ASSERT_TRUE(LoadTestExtension());
  ASSERT_TRUE(OpenPage("/title1.html"));

  ASSERT_TRUE(InjectContentScript(main_frame()));
  ASSERT_TRUE(InjectContentScript(main_frame()));

  EXPECT_EQ(1u, GetContentScriptContextCount());
}

// Tests that a stale context follows a frame to its next page. A frame gives
// each new page one context for each content script context of the page
// before it. So the new page also gets a context for the unloaded extension.
// TODO(crbug.com/580287553): When the tab releases stale contexts, rename
// this test and expect one context.
IN_PROC_BROWSER_TEST_F(ContentScriptReloadBrowserTest,
                       OldContextsAreRecreatedWhenFrameNavigates) {
  ASSERT_TRUE(LoadTestExtension());
  ASSERT_TRUE(OpenPage("/iframe.html"));

  ASSERT_TRUE(InjectContentScript(iframe()));
  ReloadExtension(extension_id());
  // TODO(crbug.com/580287553): Expect 0 when the tab releases stale contexts.
  // The check may have to wait until the renderer handles the unload first.
  ASSERT_EQ(1u, GetContentScriptContextCount());
  ASSERT_TRUE(InjectContentScript(iframe()));
  ASSERT_EQ(2u, GetContentScriptContextCount());

  ASSERT_TRUE(content::NavigateIframeToURL(
      GetActiveWebContents(), /*iframe_id=*/"test",
      embedded_test_server()->GetURL("example.com", "/title2.html")));
  EXPECT_EQ(2u, GetContentScriptContextCount());
}

}  // namespace extensions
