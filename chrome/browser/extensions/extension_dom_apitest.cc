// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <vector>

#include "chrome/browser/extensions/extension_apitest.h"
#include "chrome/browser/profiles/profile.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/process_manager.h"
#include "extensions/browser/service_worker/worker_id.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/test/extension_test_message_listener.h"
#include "extensions/test/result_catcher.h"
#include "extensions/test/test_extension_dir.h"

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

namespace extensions {

// Test that a content script allows access of the closed shadow root in
// content.
IN_PROC_BROWSER_TEST_F(ExtensionApiTest,
                       OpenOrClosedShadowRootInContentScript) {
  ASSERT_TRUE(StartEmbeddedTestServer());

  const GURL url = embedded_test_server()->GetURL(
      "/extensions/test_file_with_closed_shadow_root.html");

  ASSERT_TRUE(LoadExtension(test_data_dir_.AppendASCII(
      "dom/closed_shadow_root_from_content_script")));

  ResultCatcher catcher;
  auto* web_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(web_contents, url));
  ASSERT_TRUE(content::WaitForLoadStop(web_contents));
  EXPECT_TRUE(catcher.GetNextResult());
}

// Test that a background script allows access of the closed shadow root in
// background page.
IN_PROC_BROWSER_TEST_F(ExtensionApiTest,
                       OpenOrClosedShadowRootInBackgroundPage) {
  ASSERT_TRUE(StartEmbeddedTestServer());
  ASSERT_TRUE(RunExtensionTest("dom/closed_shadow_root_from_background_page"))
      << message_;
}

// Ensures that calling `chrome.dom.openOrClosedShadowRoot()` from an MV3
// service worker does not access the main-thread `ScriptContextSet` (protected
// by `CHECK`s) while an extension page is loaded in the same renderer process,
// and returns `null`. Regression test for crbug.com/587321936.
IN_PROC_BROWSER_TEST_F(ExtensionApiTest,
                       OpenOrClosedShadowRootInServiceWorker) {
  static constexpr char kManifest[] =
      R"({
           "name": "MV3 DOM API Service Worker",
           "version": "0.1",
           "manifest_version": 3,
           "background": {"service_worker": "background.js"}
         })";
  static constexpr char kBackgroundJs[] =
      R"(
         chrome.test.sendMessage('ready', () => {
           const result = chrome.dom.openOrClosedShadowRoot(
               new (class HTMLElement {})());
           chrome.test.assertEq(null, result);
           chrome.test.notifyPass();
         });
       )";

  TestExtensionDir test_dir;
  test_dir.WriteManifest(kManifest);
  test_dir.WriteFile(FILE_PATH_LITERAL("background.js"), kBackgroundJs);
  test_dir.WriteFile(
      FILE_PATH_LITERAL("page.html"),
      "<!doctype html><html><body><script src=\"page.js\"></script>"
      "</body></html>");
  test_dir.WriteFile(FILE_PATH_LITERAL("page.js"), "window.loaded = true;");

  ExtensionTestMessageListener ready_listener("ready",
                                              ReplyBehavior::kWillReply);
  ResultCatcher catcher;

  const Extension* extension = LoadExtension(test_dir.UnpackedPath());
  ASSERT_TRUE(extension);
  ASSERT_TRUE(ready_listener.WaitUntilSatisfied());

  // Load an extension page with script so the main thread's `ScriptContextSet`
  // is populated in the same renderer process as the active service worker.
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(
      NavigateToURL(web_contents, extension->GetResourceURL("page.html")));
  ASSERT_EQ(true, content::EvalJs(web_contents, "window.loaded"));

  std::vector<WorkerId> service_workers =
      ProcessManager::Get(profile())->GetServiceWorkersForExtension(
          extension->id());
  ASSERT_EQ(1u, service_workers.size());
  ASSERT_EQ(
      content::RenderProcessHost::FromID(service_workers[0].render_process_id),
      web_contents->GetPrimaryMainFrame()->GetProcess());

  ready_listener.Reply("go");
  EXPECT_TRUE(catcher.GetNextResult()) << catcher.message();
}

// Ensures that `chrome.dom.openOrClosedShadowRoot()` handles context
// invalidation occurring synchronously during argument parsing. Regression test
// for crbug.com/587321936.
IN_PROC_BROWSER_TEST_F(ExtensionApiTest,
                       OpenOrClosedShadowRootContextInvalidated) {
  static constexpr char kManifest[] =
      R"({
           "name": "MV3 DOM API Context Invalidation",
           "version": "0.1",
           "manifest_version": 3
         })";
  static constexpr char kPageJs[] =
      R"(
         const iframe = document.createElement('iframe');
         iframe.src = 'frame.html';
         iframe.onload = () => {
           const openShadowRoot =
               iframe.contentWindow.chrome.dom.openOrClosedShadowRoot;
           class HTMLElement {}
           const fakeElement = new Proxy(new HTMLElement(), {
             ownKeys() {
               iframe.remove();
               return [];
             },
           });
           const result = openShadowRoot(fakeElement);
           chrome.test.assertEq(undefined, result);
           chrome.test.notifyPass();
         };
         document.body.appendChild(iframe);
       )";

  TestExtensionDir test_dir;
  test_dir.WriteManifest(kManifest);
  test_dir.WriteFile(
      FILE_PATH_LITERAL("page.html"),
      "<!doctype html><html><body><script src=\"page.js\"></script>"
      "</body></html>");
  test_dir.WriteFile(FILE_PATH_LITERAL("page.js"), kPageJs);
  test_dir.WriteFile(FILE_PATH_LITERAL("frame.html"),
                     "<!doctype html><html><body></body></html>");

  ResultCatcher catcher;
  const Extension* extension = LoadExtension(test_dir.UnpackedPath());
  ASSERT_TRUE(extension);

  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(),
                            extension->GetResourceURL("page.html")));
  EXPECT_TRUE(catcher.GetNextResult()) << catcher.message();
}

}  // namespace extensions
