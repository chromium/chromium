// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/script_injection_tracker.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/trace_event/trace_log.h"
#include "base/values.h"
#include "build/buildflag.h"
#include "chrome/browser/apps/platform_apps/app_browsertest_util.h"
#include "chrome/browser/extensions/blocked_action_waiter.h"
#include "chrome/browser/extensions/extension_action_runner.h"
#include "chrome/browser/extensions/extension_browsertest.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/extensions/extension_util.h"
#include "chrome/browser/extensions/user_scripts_test_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/guest_view/browser/guest_view_base.h"
#include "components/guest_view/browser/guest_view_manager_delegate.h"
#include "components/guest_view/browser/test_guest_view_manager.h"
#include "components/guest_view/buildflags/buildflags.h"
#include "components/version_info/channel.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/site_isolation_policy.h"
#include "content/public/browser/tracing_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/commit_message_delayer.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "extensions/browser/api/extensions_api_client.h"
#include "extensions/browser/background_script_executor.h"
#include "extensions/browser/browsertest_util.h"
#include "extensions/browser/extension_api_frame_id_map.h"
#include "extensions/browser/extension_host.h"
#include "extensions/browser/extension_system.h"
#include "extensions/browser/permissions/active_tab_permission_granter.h"
#include "extensions/browser/permissions/permissions_test_util.h"
#include "extensions/browser/permissions/permissions_updater.h"
#include "extensions/browser/permissions/scripting_permissions_modifier.h"
#include "extensions/browser/permissions_manager.h"
#include "extensions/browser/process_manager.h"
#include "extensions/browser/script_executor.h"
#include "extensions/browser/user_script_manager.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/features/feature_channel.h"
#include "extensions/common/manifest_handlers/permissions_parser.h"
#include "extensions/common/mojom/code_injection.mojom.h"
#include "extensions/common/mojom/execution_world.mojom-shared.h"
#include "extensions/common/mojom/host_id.mojom.h"
#include "extensions/common/mojom/match_origin_as_fallback.mojom-shared.h"
#include "extensions/common/mojom/run_location.mojom-shared.h"
#include "extensions/common/url_pattern.h"
#include "extensions/common/url_pattern_set.h"
#include "extensions/test/extension_test_message_listener.h"
#include "extensions/test/permissions_manager_waiter.h"
#include "extensions/test/result_catcher.h"
#include "extensions/test/test_content_script_load_waiter.h"
#include "extensions/test/test_extension_dir.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/controllable_http_response.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/script/script_evaluation_params.mojom-shared.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(ENABLE_GUEST_VIEW)
#include "base/strings/strcat.h"
#include "components/guest_view/browser/guest_view_manager.h"
#include "components/guest_view/common/guest_view_constants.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/common/content_client.h"
#include "content/public/test/test_frame_navigation_observer.h"
#include "extensions/browser/api/guest_view/web_view/web_view_internal_api.h"
#include "extensions/browser/api_test_utils.h"
#include "extensions/browser/extension_util.h"
#include "extensions/browser/guest_view/extensions_guest_view_manager_delegate.h"
#include "extensions/browser/guest_view/web_view/web_view_content_script_manager.h"
#include "extensions/browser/guest_view/web_view/web_view_guest.h"
#include "extensions/browser/process_map.h"
#include "extensions/common/mojom/context_type.mojom-shared.h"
#endif  // BUILDFLAG(ENABLE_GUEST_VIEW)

namespace extensions {

namespace {

// Asks the |extension_id| to inject |content_script| into |web_contents|.
void ExecuteProgrammaticContentScriptNoWait(content::WebContents* web_contents,
                                            const ExtensionId& extension_id,
                                            const std::string& content_script,
                                            const char* message) {
  // Build a script that executes the original `content_script` and then sends
  // an ack via `domAutomationController.send`.
  const char kAckingScriptTemplate[] = R"(
      %s;
      domAutomationController.send("%s");
  )";
  std::string acking_script = base::StringPrintf(
      kAckingScriptTemplate, content_script.c_str(), message);

  // Build a script to execute in the extension's background page.
  int tab_id = ExtensionTabUtil::GetTabId(web_contents);
  std::string background_script = content::JsReplace(
      "chrome.tabs.executeScript($1, { code: $2 });", tab_id, acking_script);

  // Inject the script and wait for the ack.
  //
  // Note that using ExtensionTestMessageListener / `chrome.test.sendMessage`
  // (instead of DOMMessageQueue / `domAutomationController.send`) would have
  // hung in the ProgrammaticInjectionRacingWithDidCommit testcase.  The root
  // cause is not 100% understood, but it might be because the IPC related to
  // `chrome.test.sendMessage` can't be dispatched while running a nested
  // message loop while handling a DidCommit IPC.
  ASSERT_TRUE(browsertest_util::ExecuteScriptInBackgroundPageNoWait(
      web_contents->GetBrowserContext(), extension_id, background_script));
}

// Asks the |extension_id| to inject |content_script| into |web_contents| and
// waits until the script reports that it has finished executing.
void ExecuteProgrammaticContentScript(content::WebContents* web_contents,
                                      const ExtensionId& extension_id,
                                      const std::string& content_script) {
  content::DOMMessageQueue message_queue(web_contents);
  ExecuteProgrammaticContentScriptNoWait(
      web_contents, extension_id, content_script, "Hello from acking script!");
  std::string msg;
  EXPECT_TRUE(message_queue.WaitForMessage(&msg));
  EXPECT_EQ("\"Hello from acking script!\"", msg);
}

}  // namespace

// Test suite covering `extensions::ScriptInjectionTracker` from
// //extensions/browser/script_injection_tracker.h.
//
// See also ContentScriptMatchingBrowserTest in
// //extensions/browser/content_script_matching_browsertest.cc.
class ScriptInjectionTrackerBrowserTest : public ExtensionBrowserTest {
 public:
  ScriptInjectionTrackerBrowserTest() = default;

  void SetUpOnMainThread() override {
    ExtensionBrowserTest::SetUpOnMainThread();

    host_resolver()->AddRule("*", "127.0.0.1");
    content::SetupCrossSiteRedirector(embedded_test_server());
  }

  // Navigates to url for given `hostname` and `relative_url`. Returns whether
  // the navigation is in a new process compared to the currently active tab.
  [[nodiscard]] bool NavigateToURLInNewProcess(std::string_view hostname,
                                               std::string_view relative_url) {
    content::WebContents* original_web_contents = GetActiveWebContents();

    // Opening the URL in a new tab should force it into a new process.
    GURL url = embedded_test_server()->GetURL(hostname, relative_url);
    NavigateToURLInNewTab(url);

    content::WebContents* new_web_contents = GetActiveWebContents();
    return original_web_contents->GetPrimaryMainFrame()->GetProcess() !=
           new_web_contents->GetPrimaryMainFrame()->GetProcess();
  }

  // Opens a new tab to `parent_url` and adds a subframe, which will point to
  // `child_url` -- but ensures the child frame fails to load and instead is an
  // error page. `response` is a controllable response for the `parent_url`
  // (sadly, this must be passed in, because these need to be instantiated
  // before the test server starts).
  // Returns the child frame.
  content::RenderFrameHost* OpenPageWithErrorSubFrame(
      net::test_server::ControllableHttpResponse& response,
      const GURL& parent_url,
      const GURL& child_url) {
    // Navigate to the parent URL.
    content::TestNavigationObserver nav_observer(parent_url);
    nav_observer.StartWatchingNewWebContents();
    ui_test_utils::NavigateToURLWithDisposition(
        browser(), parent_url,
        ui::mojom::WindowOpenDisposition::kNewForegroundTab,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_TAB);
    response.WaitForRequest();

    // Respond with a CSP that will block an iframe loading the child URL.
    static constexpr char kHtmlTemplate[] =
        R"(<html>
             <body>
               <iframe src="%s"></iframe>
             </body>
           </html>)";
    std::string response_body =
        base::StringPrintf(kHtmlTemplate, child_url.spec().c_str());
    std::vector<std::string> headers = {
        "Content-Security-Policy: frame-src 'none'"};
    response.Send(net::HTTP_OK, "text/html", response_body, {}, headers);
    response.Done();
    nav_observer.WaitForNavigationFinished();

    content::WebContents* tab = GetActiveWebContents();
    content::WaitForLoadStop(tab);
    content::RenderFrameHost* main_frame = tab->GetPrimaryMainFrame();

    // Find the child frame.
    content::RenderFrameHost* child_frame =
        content::ChildFrameAt(main_frame, 0);
    if (!child_frame) {
      ADD_FAILURE() << "Failed to navigate to child: " << child_url;
      return nullptr;
    }

    // The child frame should have failed to navigate to victim.com and
    // committed an error page instead.
    EXPECT_TRUE(child_frame->IsErrorDocument());
    EXPECT_EQ(child_url, child_frame->GetLastCommittedURL());

    // The child frame's process depends on whether error page isolation is
    // enabled.
    if (content::SiteIsolationPolicy::IsErrorPageIsolationEnabled(
            /*in_main_frame=*/false)) {
      EXPECT_NE(main_frame->GetProcess(), child_frame->GetProcess());
    } else {
      EXPECT_EQ(main_frame->GetProcess(), child_frame->GetProcess());
    }

    return child_frame;
  }
};

// Helper class for executing a content script right before handling a DidCommit
// IPC.
class ContentScriptExecuterBeforeDidCommit {
 public:
  ContentScriptExecuterBeforeDidCommit(const GURL& postponed_commit_url,
                                       content::WebContents* web_contents,
                                       const ExtensionId& extension_id,
                                       const std::string& content_script)
      : message_queue_(web_contents),
        commit_delayer_(
            web_contents,
            postponed_commit_url,
            base::BindOnce(
                &ContentScriptExecuterBeforeDidCommit::ExecuteContentScript,
                base::Unretained(web_contents),
                extension_id,
                content_script)) {}

  void WaitForMessage() {
    std::string msg;
    EXPECT_TRUE(message_queue_.WaitForMessage(&msg));
    EXPECT_EQ("\"Hello from acking script!\"", msg);
  }

 private:
  static void ExecuteContentScript(content::WebContents* web_contents,
                                   const ExtensionId& extension_id,
                                   const std::string& content_script,
                                   content::RenderFrameHost* ignored) {
    ExecuteProgrammaticContentScriptNoWait(web_contents, extension_id,
                                           content_script,
                                           "Hello from acking script!");
  }

  content::DOMMessageQueue message_queue_;
  content::CommitMessageDelayer commit_delayer_;
};

// Tests tracking of content scripts injected/declared via
// `chrome.scripting.executeScript` API.  See also:
// https://developer.chrome.com/docs/extensions/mv3/content_scripts/#programmatic
IN_PROC_BROWSER_TEST_F(ScriptInjectionTrackerBrowserTest,
                       ProgrammaticContentScript) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // Install a test extension.
  TestExtensionDir dir;
  const char kManifestTemplate[] = R"(
      {
        "name": "ScriptInjectionTrackerBrowserTest - Programmatic",
        "version": "1.0",
        "manifest_version": 2,
        "permissions": [ "tabs", "<all_urls>" ],
        "background": {"scripts": ["background_script.js"]}
      } )";
  dir.WriteManifest(kManifestTemplate);
  dir.WriteFile(FILE_PATH_LITERAL("background_script.js"), "");
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  // Navigate to an arbitrary, mostly-empty test page.
  GURL page_url = embedded_test_server()->GetURL("foo.com", "/title1.html");
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(web_contents, page_url));

  // Verify that initially no processes show up as having been injected with
  // content scripts.
  content::RenderFrameHost* background_frame =
      ProcessManager::Get(profile())
          ->GetBackgroundHostForExtension(extension->id())
          ->main_frame_host();
  EXPECT_EQ("This page has no title.",
            content::EvalJs(web_contents, "document.body.innerText"));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *web_contents->GetPrimaryMainFrame()->GetProcess(), extension->id()));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *background_frame->GetProcess(), extension->id()));

  // Programmatically inject a content script.
  const char kContentScript[] = R"(
      document.body.innerText = 'content script has run';
  )";
  ExecuteProgrammaticContentScript(web_contents, extension->id(),
                                   kContentScript);

  // Verify that the right processes show up as having been injected with
  // content scripts.
  EXPECT_EQ("content script has run",
            content::EvalJs(web_contents, "document.body.innerText"));
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *web_contents->GetPrimaryMainFrame()->GetProcess(), extension->id()));
  // Sanity check: injecting a content script should not count as injecting a
  // user script.
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunUserScriptFromExtension(
      *web_contents->GetPrimaryMainFrame()->GetProcess(), extension->id()));
  // And the extension page should never be considered as a content script
  // target.
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *background_frame->GetProcess(), extension->id()));

  // Navigate to a different same-site document and verify if
  // ScriptInjectionTracker still thinks that content scripts have been
  // injected.
  //
  // DidProcessRunContentScriptFromExtension is expected to return true, because
  // content scripts have been injected into the renderer process in the *past*,
  // even though the *current* set of documents hosted in the renderer process
  // have not run a content script.
  GURL new_url = embedded_test_server()->GetURL("foo.com", "/title2.html");
  ASSERT_TRUE(NavigateToURL(web_contents, new_url));
  EXPECT_EQ("This page has a title.",
            content::EvalJs(web_contents, "document.body.innerText"));
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *web_contents->GetPrimaryMainFrame()->GetProcess(), extension->id()));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *background_frame->GetProcess(), extension->id()));
}

// Tests that a `chrome.scripting.executeScript` call which is deferred because
// the extension's host permission is withheld is only recorded by
// ScriptInjectionTracker once the user grants access and the script actually
// runs.
IN_PROC_BROWSER_TEST_F(ScriptInjectionTrackerBrowserTest,
                       ProgrammaticContentScript_WithheldHostPermission) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // Install a test extension with a host permission and the scripting
  // permission, but no manifest content scripts.
  TestExtensionDir dir;
  const char kManifest[] = R"(
      {
        "name": "ProgrammaticContentScript_WithheldHostPermission",
        "version": "1.0",
        "manifest_version": 3,
        "permissions": ["scripting", "tabs"],
        "host_permissions": ["http://foo.com/*"],
        "background": {"service_worker": "worker.js"}
      } )";
  dir.WriteManifest(kManifest);
  dir.WriteFile(FILE_PATH_LITERAL("worker.js"), "");
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  // Withhold the extension's host permissions (equivalent to the user choosing
  // "On click" site access).
  ScriptingPermissionsModifier(profile(), extension)
      .SetWithholdHostPermissions(true);

  // Navigate to a page that matches the (withheld) host permission.
  GURL page_url = embedded_test_server()->GetURL("foo.com", "/title1.html");
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(web_contents, page_url));

  content::RenderProcessHost* page_process =
      web_contents->GetPrimaryMainFrame()->GetProcess();
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *page_process, extension->id()));

  ExtensionActionRunner* runner =
      ExtensionActionRunner::GetForWebContents(web_contents);
  ASSERT_TRUE(runner);

  // Ask the extension to inject a programmatic content script. Because the host
  // permission is withheld the renderer will defer execution and request
  // permission from the browser; wait for that request to be queued.
  const char kInjected[] = "injected";
  ExtensionTestMessageListener inject_listener(kInjected);
  {
    BlockedActionWaiter blocked_action_waiter(runner);
    int tab_id = ExtensionTabUtil::GetTabId(web_contents);
    std::string background_script = content::JsReplace(
        R"(chrome.scripting.executeScript({
             target: {tabId: $1},
             func: () => {
               document.body.innerText = 'content script has run';
               chrome.test.sendMessage('injected');
             }
           }).catch(() => {});)",
        tab_id);
    ASSERT_TRUE(BackgroundScriptExecutor::ExecuteScriptAsync(
        profile(), extension->id(), background_script));
    blocked_action_waiter.Wait();
  }

  // The injection was deferred pending user action, so the script has not run
  // and the tracker should not yet associate the extension with the page's
  // process.
  EXPECT_TRUE(runner->WantsToRun(extension));
  EXPECT_FALSE(inject_listener.was_satisfied());
  EXPECT_EQ("This page has no title.",
            content::EvalJs(web_contents, "document.body.innerText"));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *page_process, extension->id()));

  // Grant the extension access to the page (as if the user clicked the action)
  // and wait for the deferred script to run.
  runner->RunAction(extension, /*grant_tab_permissions=*/true);
  ASSERT_TRUE(inject_listener.WaitUntilSatisfied());

  EXPECT_FALSE(runner->WantsToRun(extension));
  EXPECT_EQ("content script has run",
            content::EvalJs(web_contents, "document.body.innerText"));
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *page_process, extension->id()));
}

// Tests that a `chrome.scripting.executeScript` call with `allFrames: true`
// on a page where host permissions are withheld correctly defers injection and
// once permission is granted, updates ScriptInjectionTracker for both the main
// frame and subframe processes.
IN_PROC_BROWSER_TEST_F(
    ScriptInjectionTrackerBrowserTest,
    ProgrammaticContentScript_WithheldHostPermission_Subframe) {
  ASSERT_TRUE(embedded_test_server()->Start());

  TestExtensionDir dir;
  const char kManifest[] = R"(
      {
        "name": "ProgrammaticContentScript_WithheldHostPermission_Subframe",
        "version": "1.0",
        "manifest_version": 3,
        "permissions": ["scripting", "tabs"],
        "host_permissions": ["http://foo.com/*"],
        "background": {"service_worker": "worker.js"}
      } )";
  dir.WriteManifest(kManifest);
  dir.WriteFile(FILE_PATH_LITERAL("worker.js"), "");
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  ScriptingPermissionsModifier(profile(), extension)
      .SetWithholdHostPermissions(true);

  GURL page_url = embedded_test_server()->GetURL("foo.com", "/title1.html");
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(web_contents, page_url));

  GURL iframe_url = embedded_test_server()->GetURL("foo.com", "/title2.html");
  const char kScript[] = R"(
      let iframe = document.createElement('iframe');
      iframe.src = $1;
      document.body.appendChild(iframe);
  )";
  ASSERT_TRUE(ExecJs(web_contents, content::JsReplace(kScript, iframe_url)));
  content::WaitForLoadStop(web_contents);

  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();
  content::RenderFrameHost* subframe = content::ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(subframe);

  content::RenderProcessHost* main_process = main_frame->GetProcess();
  content::RenderProcessHost* subframe_process = subframe->GetProcess();
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *main_process, extension->id()));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *subframe_process, extension->id()));

  ExtensionActionRunner* runner =
      ExtensionActionRunner::GetForWebContents(web_contents);
  ASSERT_TRUE(runner);

  const char kMainFrameInjected[] = "mainframe_injected";
  ExtensionTestMessageListener main_frame_listener(kMainFrameInjected);

  // Ask the extension to inject into all frames. Because host permissions
  // are withheld on the page, the main frame injection is deferred pending
  // user permission. The subframe is not allowed to run either.
  {
    BlockedActionWaiter blocked_action_waiter(runner);
    int tab_id = ExtensionTabUtil::GetTabId(web_contents);
    std::string background_script = content::JsReplace(
        R"(chrome.scripting.executeScript({
             target: {tabId: $1, allFrames: true},
             func: () => {
               if (window === window.top) {
                 chrome.test.sendMessage('mainframe_injected');
               }
             }
           }).catch(() => {});)",
        tab_id);
    ASSERT_TRUE(BackgroundScriptExecutor::ExecuteScriptAsync(
        profile(), extension->id(), background_script));
    blocked_action_waiter.Wait();
  }

  EXPECT_TRUE(runner->WantsToRun(extension));
  EXPECT_FALSE(main_frame_listener.was_satisfied());
  // While withheld, neither main frame nor subframe process should be tracked.
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *main_process, extension->id()));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *subframe_process, extension->id()));

  // Grant the extension access to the tab and run the blocked action.
  runner->RunAction(extension, /*grant_tab_permissions=*/true);
  ASSERT_TRUE(main_frame_listener.WaitUntilSatisfied());
  EXPECT_FALSE(runner->WantsToRun(extension));

  // The main frame injection was resumed.
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *main_process, extension->id()));

  // Now inject into the subframe now that tab permissions are granted.
  const char kInjected[] = "subframe_injected";
  ExtensionTestMessageListener inject_listener(kInjected);
  int tab_id = ExtensionTabUtil::GetTabId(web_contents);
  std::string inject_subframe_script = content::JsReplace(
      R"(chrome.scripting.executeScript({
           target: {tabId: $1, allFrames: true},
           func: () => {
             if (window !== window.top) {
               chrome.test.sendMessage('subframe_injected');
             }
           }
         });)",
      tab_id);
  ASSERT_TRUE(BackgroundScriptExecutor::ExecuteScriptAsync(
      profile(), extension->id(), inject_subframe_script));
  ASSERT_TRUE(inject_listener.WaitUntilSatisfied());

  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *subframe_process, extension->id()));
}

// Tests that `OnRequestScriptInjectionPermission` does not mark a renderer
// process as having executed a script from an extension when the extension has
// host permissions for the page, but has no matching content scripts and has
// not initiated a programmatic or declarative script injection.
IN_PROC_BROWSER_TEST_F(ScriptInjectionTrackerBrowserTest,
                       UnrequestedScriptPermissionDoesNotUpdateTracker) {
  ASSERT_TRUE(embedded_test_server()->Start());

  TestExtensionDir dir;
  const char kManifest[] = R"(
      {
        "name": "UnrequestedScriptPermissionDoesNotUpdateTracker",
        "version": "1.0",
        "manifest_version": 3,
        "permissions": ["storage"],
        "host_permissions": ["http://foo.com/*"]
      } )";
  dir.WriteManifest(kManifest);
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  GURL page_url = embedded_test_server()->GetURL("foo.com", "/title1.html");
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(web_contents, page_url));

  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();
  content::RenderProcessHost* page_process = main_frame->GetProcess();
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *page_process, extension->id()));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunUserScriptFromExtension(
      *page_process, extension->id()));

  ExtensionActionRunner* runner =
      ExtensionActionRunner::GetForWebContents(web_contents);
  ASSERT_TRUE(runner);

  for (mojom::InjectionType type : {mojom::InjectionType::kContentScript,
                                    mojom::InjectionType::kProgrammaticScript,
                                    mojom::InjectionType::kDeclarativeScript}) {
    runner->OnRequestScriptInjectionPermission(
        main_frame, extension->id(), type, mojom::RunLocation::kDocumentIdle,
        base::DoNothing());
    EXPECT_FALSE(
        ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
            *page_process, extension->id()));
    EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunUserScriptFromExtension(
        *page_process, extension->id()));
  }

  // Withhold host permissions and verify that queued permission requests also
  // do not update the tracker when no script injection was dispatched by the
  // browser.
  {
    PermissionsManagerWaiter waiter(PermissionsManager::Get(profile()));
    ScriptingPermissionsModifier(profile(), extension)
        .SetWithholdHostPermissions(true);
    waiter.WaitForExtensionPermissionsUpdate();
  }

  runner->OnRequestScriptInjectionPermission(
      main_frame, extension->id(), mojom::InjectionType::kProgrammaticScript,
      mojom::RunLocation::kDocumentIdle, base::DoNothing());
  runner->OnRequestScriptInjectionPermission(
      main_frame, extension->id(), mojom::InjectionType::kDeclarativeScript,
      mojom::RunLocation::kBrowserDriven, base::DoNothing());
  EXPECT_TRUE(runner->WantsToRun(extension));

  runner->RunAction(extension, /*grant_tab_permissions=*/true);
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *page_process, extension->id()));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunUserScriptFromExtension(
      *page_process, extension->id()));
}

// Tests tracking of user scripts through the ScriptExecutor.
// The vast majority of implementation is the same for content script and user
// script tracking, so this is the main spot we explicitly test user script
// specific tracking.
IN_PROC_BROWSER_TEST_F(ScriptInjectionTrackerBrowserTest,
                       ProgrammaticUserScript) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // Install a test extension.
  // TODO(crbug.com/40262660): There's currently no way for extensions
  // to trigger user script injections, so this extension is really just to
  // have one we force to be associated with the injection. When the userScripts
  // API is fully developed, we should update this to use the developer-facing
  // API.
  TestExtensionDir dir;
  const char kManifestTemplate[] = R"(
      {
        "name": "ScriptInjectionTrackerBrowserTest - Programmatic",
        "version": "1.0",
        "manifest_version": 3,
        "host_permissions": ["<all_urls>"]
      } )";
  dir.WriteManifest(kManifestTemplate);
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  // Navigate to an arbitrary, mostly-empty test page.
  GURL page_url = embedded_test_server()->GetURL("foo.com", "/title1.html");
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(web_contents, page_url));

  // Verify that initially no processes show up as having been injected with
  // user scripts.
  EXPECT_EQ("This page has no title.",
            content::EvalJs(web_contents, "document.body.innerText"));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunUserScriptFromExtension(
      *web_contents->GetPrimaryMainFrame()->GetProcess(), extension->id()));

  // Programmatically inject a user script.
  static constexpr char kUserScript[] =
      "document.body.innerText = 'user script has run';";
  browsertest_util::ExecuteUserScript(web_contents, extension->id(),
                                      kUserScript);

  // Verify that the right processes show up as having been injected with
  // content scripts.
  EXPECT_EQ("user script has run",
            content::EvalJs(web_contents, "document.body.innerText"));
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunUserScriptFromExtension(
      *web_contents->GetPrimaryMainFrame()->GetProcess(), extension->id()));
  // Sanity check: injecting a user script should not count as injecting a
  // content script.
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *web_contents->GetPrimaryMainFrame()->GetProcess(), extension->id()));

  // Navigate to a different same-site document and verify if
  // ScriptInjectionTracker still thinks that user scripts have been injected.
  //
  // DidProcessRunUserScriptFromExtension is expected to return true, because
  // user scripts have been injected into the renderer process in the *past*,
  // even though the *current* set of documents hosted in the renderer process
  // have not run a user script.
  GURL new_url = embedded_test_server()->GetURL("foo.com", "/title2.html");
  ASSERT_TRUE(NavigateToURL(web_contents, new_url));
  EXPECT_EQ("This page has a title.",
            content::EvalJs(web_contents, "document.body.innerText"));
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunUserScriptFromExtension(
      *web_contents->GetPrimaryMainFrame()->GetProcess(), extension->id()));
}

// Tests that a programmatic user script injection deferred because host
// permissions are withheld is recorded as `kUserScript` (and not
// `kContentScript`) once the user grants access.
IN_PROC_BROWSER_TEST_F(ScriptInjectionTrackerBrowserTest,
                       ProgrammaticUserScript_WithheldHostPermission) {
  ASSERT_TRUE(embedded_test_server()->Start());

  TestExtensionDir dir;
  const char kManifest[] = R"(
      {
        "name": "ProgrammaticUserScript_WithheldHostPermission",
        "version": "1.0",
        "manifest_version": 3,
        "host_permissions": ["http://foo.com/*"]
      } )";
  dir.WriteManifest(kManifest);
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  ScriptingPermissionsModifier(profile(), extension)
      .SetWithholdHostPermissions(true);

  GURL page_url = embedded_test_server()->GetURL("foo.com", "/title1.html");
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(web_contents, page_url));

  content::RenderProcessHost* page_process =
      web_contents->GetPrimaryMainFrame()->GetProcess();
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunUserScriptFromExtension(
      *page_process, extension->id()));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *page_process, extension->id()));

  ExtensionActionRunner* runner =
      ExtensionActionRunner::GetForWebContents(web_contents);
  ASSERT_TRUE(runner);

  content::DOMMessageQueue message_queue(web_contents);
  {
    BlockedActionWaiter blocked_action_waiter(runner);
    static constexpr char kUserScript[] = R"(
        document.body.innerText = 'user script has run';
        domAutomationController.send('injected');
    )";
    browsertest_util::ExecuteUserScriptNoWait(web_contents, extension->id(),
                                              kUserScript);
    blocked_action_waiter.Wait();
  }

  EXPECT_TRUE(runner->WantsToRun(extension));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunUserScriptFromExtension(
      *page_process, extension->id()));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *page_process, extension->id()));

  runner->RunAction(extension, /*grant_tab_permissions=*/true);
  std::string msg;
  ASSERT_TRUE(message_queue.WaitForMessage(&msg));
  EXPECT_EQ("\"injected\"", msg);

  EXPECT_EQ("user script has run",
            content::EvalJs(web_contents, "document.body.innerText"));
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunUserScriptFromExtension(
      *page_process, extension->id()));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *page_process, extension->id()));
}

IN_PROC_BROWSER_TEST_F(
    ScriptInjectionTrackerBrowserTest,
    ProgrammaticContentScript_CrossOriginSubframe_NoPermission) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // Install a test extension with permission for foo.com but not
  // bar.com.
  TestExtensionDir dir;
  const char kManifestTemplate[] = R"(
      {
        "name": "CrossOriginNoPermission",
        "version": "1.0",
        "manifest_version": 3,
        "host_permissions": ["http://foo.com/*"],
        "permissions": ["scripting", "tabs"],
        "background": {"service_worker": "background_script.js"}
      } )";
  dir.WriteManifest(kManifestTemplate);
  dir.WriteFile(FILE_PATH_LITERAL("background_script.js"), "");
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  // Navigate to a page on foo.com.
  GURL page_url = embedded_test_server()->GetURL("foo.com", "/title1.html");
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(web_contents, page_url));

  // Add a cross-origin iframe pointing to bar.com.
  GURL iframe_url = embedded_test_server()->GetURL("bar.com", "/title1.html");
  const char kScript[] = R"(
      let iframe = document.createElement('iframe');
      iframe.src = $1;
      document.body.appendChild(iframe);
  )";
  ASSERT_TRUE(ExecJs(web_contents, content::JsReplace(kScript, iframe_url)));
  content::WaitForLoadStop(web_contents);

  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();
  content::RenderFrameHost* child_frame = content::ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(child_frame);
  EXPECT_NE(main_frame->GetProcess(), child_frame->GetProcess());

  // Verify that initially no processes show up as having been injected.
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *main_frame->GetProcess(), extension->id()));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *child_frame->GetProcess(), extension->id()));

  // Programmatically inject a content script with allFrames: true.
  int tab_id = ExtensionTabUtil::GetTabId(web_contents);
  const char kBackgroundScript[] = R"(
      chrome.scripting.executeScript({
          target: {tabId: $1, allFrames: true},
          func: () => { window.executed = true; }
      }, (results) => {
          chrome.test.sendScriptResult(true);
      });
  )";

  std::string background_script = content::JsReplace(kBackgroundScript, tab_id);
  BackgroundScriptExecutor::ExecuteScript(
      profile(), extension->id(), background_script,
      BackgroundScriptExecutor::ResultCapture::kSendScriptResult);

  // Verify that the main frame's process is authorized (since it has
  // permission).
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *main_frame->GetProcess(), extension->id()));

  // Verify that the child frame's process is NOT authorized (since it lacks
  // permission).
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *child_frame->GetProcess(), extension->id()));
}

// Tests what happens when the ExtensionMsg_ExecuteCode is sent *after* sending
// a Commit IPC to the renderer (i.e. after ReadyToCommit) but *before* a
// corresponding DidCommit IPC has been received by the browser process.  See
// also the "DocumentUserData race w/ Commit IPC" section in the
// document here:
// https://docs.google.com/document/d/1MFprp2ss2r9RNamJ7Jxva1bvRZvec3rzGceDGoJ6vW0/edit#heading=h.n2ppjzx4jpzt
// TODO(crbug.com/40615943): Remove the test after RenderDocument is shipped.
IN_PROC_BROWSER_TEST_F(ScriptInjectionTrackerBrowserTest,
                       ProgrammaticInjectionRacingWithDidCommit) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // The test assumes the RenderFrame stays the same after navigation. Disable
  // back/forward cache to ensure that RenderFrame swap won't happen.
  content::WebContents* web_contents = GetActiveWebContents();
  content::DisableBackForwardCacheForTesting(
      web_contents,
      content::BackForwardCache::TEST_ASSUMES_NO_RENDER_FRAME_CHANGE);
  // Install a test extension.
  TestExtensionDir dir;
  const char kManifestTemplate[] = R"(
      {
        "name": "ScriptInjectionTrackerBrowserTest - DidCommit race",
        "version": "1.0",
        "manifest_version": 2,
        "permissions": [ "tabs", "<all_urls>" ],
        "background": {"scripts": ["background_script.js"]}
      } )";
  dir.WriteManifest(kManifestTemplate);
  dir.WriteFile(FILE_PATH_LITERAL("background_script.js"), "");
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  // Navigate to an arbitrary, mostly-empty test page.
  GURL page_url = embedded_test_server()->GetURL("foo.com", "/title1.html");
  ASSERT_TRUE(NavigateToURL(web_contents, page_url));

  // Programmatically inject a content script between ReadyToCommit and
  // DidCommit events.
  {
    GURL new_url = embedded_test_server()->GetURL("foo.com", "/title2.html");
    ContentScriptExecuterBeforeDidCommit content_script_executer(
        new_url, web_contents, extension->id(),
        "document.body.innerText = 'content script has run'");
    ASSERT_TRUE(NavigateToURL(web_contents, new_url));
    content_script_executer.WaitForMessage();
  }

  // Verify that the process shows up as having been injected with content
  // scripts.
  EXPECT_EQ("content script has run",
            content::EvalJs(web_contents, "document.body.innerText"));
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *web_contents->GetPrimaryMainFrame()->GetProcess(), extension->id()));
}

// Tests that `ScriptInjectionTracker` records a programmatic content script
// that the browser sends to a subframe while the subframe's first navigation
// commit is in flight. The browser still sees the subframe's initial empty
// document, but the renderer runs the script in the new document, where the
// extension has host access. The injection uses
// `mojom::MatchOriginAsFallbackBehavior::kNever`, which is what
// `chrome.tabs.executeScript({frameId, matchAboutBlank: false})` sends.
// Expected behavior:
// - The script runs in the new document.
// - The subframe's process is recorded as having run a content script from
//   the extension.
// - A message from the script reaches the extension, and the renderer is not
//   killed.
IN_PROC_BROWSER_TEST_F(ScriptInjectionTrackerBrowserTest,
                       ProgrammaticScriptRacingWithSubframeCommit) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // Load an extension that has host access to foo.com, has no content scripts,
  // and forwards messages from content scripts to the test.
  TestExtensionDir dir;
  dir.WriteManifest(R"(
      {
        "name": "ScriptInjectionTrackerBrowserTest - subframe commit race",
        "version": "1.0",
        "manifest_version": 3,
        "host_permissions": ["http://foo.com/*"],
        "background": {"service_worker": "background.js"}
      } )");
  dir.WriteFile(FILE_PATH_LITERAL("background.js"), R"(
      chrome.runtime.onMessage.addListener((message) => {
        chrome.test.sendMessage(message);
      });
  )");
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  // Open a foo.com page with a same-origin subframe that only has its initial
  // empty document.
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(
      web_contents, embedded_test_server()->GetURL("foo.com", "/title1.html")));
  ASSERT_TRUE(content::ExecJs(web_contents, R"(
      const iframe = document.createElement('iframe');
      iframe.id = 'child';
      document.body.appendChild(iframe);
  )"));
  content::RenderFrameHost* child_frame =
      content::ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(child_frame);
  content::RenderProcessHost* process = child_frame->GetProcess();
  ASSERT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *process, extension->id()));

  // Navigate the subframe. Just before the browser handles the subframe's
  // `DidCommitNavigation` (the renderer has already committed the new
  // document), send the script to the subframe.
  GURL child_url = embedded_test_server()->GetURL("foo.com", "/title2.html");
  const int child_frame_id = ExtensionApiFrameIdMap::GetFrameId(child_frame);
  ScriptExecutor script_executor(web_contents);
  base::test::TestFuture<std::vector<ScriptExecutor::FrameResult>>
      script_future;
  content::CommitMessageDelayer commit_delayer(
      web_contents, child_url,
      base::BindLambdaForTesting([&](content::RenderFrameHost* frame) {
        // The first navigation reuses the initial empty document's frame
        // host, and the browser has not seen the new URL yet.
        EXPECT_EQ(child_frame, frame);
        EXPECT_TRUE(frame->GetLastCommittedURL().is_empty() ||
                    frame->GetLastCommittedURL().IsAboutBlank())
            << frame->GetLastCommittedURL();
        std::vector<mojom::JSSourcePtr> sources;
        sources.push_back(mojom::JSSource::New(R"(
            window.addEventListener('message', (event) => {
              if (event.data === 'send-ping') {
                chrome.runtime.sendMessage('ping');
              }
            });
        )",
                                               GURL()));
        script_executor.ExecuteScript(
            mojom::HostID(mojom::HostID::HostType::kExtensions,
                          extension->id()),
            mojom::CodeInjection::NewJs(mojom::JSInjection::New(
                std::move(sources), mojom::ExecutionWorld::kIsolated,
                /*world_id=*/std::nullopt,
                blink::mojom::WantResultOption::kWantResult,
                blink::mojom::UserActivationOption::kDoNotActivate,
                blink::mojom::PromiseResultOption::kDoNotWait)),
            ScriptExecutor::SPECIFIED_FRAMES, {child_frame_id},
            mojom::MatchOriginAsFallbackBehavior::kNever,
            mojom::RunLocation::kDocumentIdle, ScriptExecutor::DEFAULT_PROCESS,
            /*webview_src=*/GURL(), script_future.GetCallback());
      }));
  content::ExecuteScriptAsync(
      web_contents,
      content::JsReplace("document.getElementById('child').src = $1;",
                         child_url));
  {
    SCOPED_TRACE("Waiting for the subframe commit");
    commit_delayer.Wait();
  }

  // The script ran in the new document.
  {
    SCOPED_TRACE("Waiting for the script result");
    ASSERT_TRUE(script_future.Wait());
  }
  const std::vector<ScriptExecutor::FrameResult>& results = script_future.Get();
  ASSERT_EQ(1u, results.size());
  ASSERT_EQ("", results[0].error);
  ASSERT_EQ(child_url, results[0].url);

  // The process that ran the script is recorded as having run a content script
  // from the extension.
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *process, extension->id()));

  // Ask the script to message the extension. Wait until the message arrives or
  // the renderer is killed.
  base::HistogramTester histograms;
  ExtensionTestMessageListener ping_listener("ping");
  content::ExecuteScriptAsync(
      content::ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0),
      "window.postMessage('send-ping', '*');");
  {
    SCOPED_TRACE("Waiting for the message or a renderer kill");
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return ping_listener.was_satisfied() ||
             !process->IsInitializedAndNotDead();
    }));
  }
  EXPECT_TRUE(ping_listener.was_satisfied());
  histograms.ExpectTotalCount("Stability.BadMessageTerminated.Extensions", 0);
}

// Tests tracking of content scripts injected/declared via `content_scripts`
// entry in the extension manifest.  See also:
// https://developer.chrome.com/docs/extensions/mv3/content_scripts/#static-declarative
IN_PROC_BROWSER_TEST_F(ScriptInjectionTrackerBrowserTest,
                       ContentScriptDeclarationInExtensionManifest) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // Install a test extension.
  TestExtensionDir dir;
  const char kManifestTemplate[] = R"(
      {
        "name": "ScriptInjectionTrackerBrowserTest - Declarative",
        "version": "1.0",
        "manifest_version": 2,
        "permissions": [ "tabs", "<all_urls>" ],
        "content_scripts": [{
          "all_frames": true,
          "matches": ["*://bar.com/*"],
          "js": ["content_script.js"]
        }]
      } )";
  dir.WriteManifest(kManifestTemplate);
  dir.WriteFile(FILE_PATH_LITERAL("content_script.js"), R"(
          document.body.innerText = 'content script has run';
          chrome.test.sendMessage('Hello from content script!');
      )");
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  // Navigate to a test page that is *not* covered by `content_scripts.matches`
  // manifest entry above.
  GURL ignored_url = embedded_test_server()->GetURL("foo.com", "/title1.html");
  content::WebContents* first_tab = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(first_tab, ignored_url));

  // Verify that initially no processes show up as having been injected with
  // content scripts.
  EXPECT_EQ("This page has no title.",
            content::EvalJs(first_tab, "document.body.innerText"));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *first_tab->GetPrimaryMainFrame()->GetProcess(), extension->id()));

  // Navigate to a test page that *is* covered by `content_scripts.matches`
  // manifest entry above.
  {
    ExtensionTestMessageListener listener("Hello from content script!");
    ASSERT_TRUE(NavigateToURLInNewProcess("bar.com", "/title1.html"));
    ASSERT_TRUE(listener.WaitUntilSatisfied());

    // Verify that content script has been injected.
    content::WebContents* second_tab = GetActiveWebContents();
    EXPECT_EQ("content script has run",
              content::EvalJs(second_tab, "document.body.innerText"));

    // Verify that ScriptInjectionTracker detected the injection.
    EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
        *second_tab->GetPrimaryMainFrame()->GetProcess(), extension->id()));
  }

  // Verify that the initial tab still is still correctly absent from
  // ScriptInjectionTracker.
  EXPECT_EQ("This page has no title.",
            content::EvalJs(first_tab, "document.body.innerText"));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *first_tab->GetPrimaryMainFrame()->GetProcess(), extension->id()));
}

// Tests that a static content script is not considered as injectable when the
// user has withheld the extension's host permissions (i.e. configured the
// extension to only run on click) and that granting the withheld permission
// back makes the script considered as injectable again.
IN_PROC_BROWSER_TEST_F(ScriptInjectionTrackerBrowserTest,
                       ContentScriptWithWithheldHostPermissions) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // Install a test extension with a static content script and withhold its
  // host permissions.
  TestExtensionDir dir;
  const char kManifest[] = R"(
      {
        "name": "ScriptInjectionTrackerBrowserTest - Withheld",
        "version": "1.0",
        "manifest_version": 3,
        "content_scripts": [{
          "all_frames": true,
          "matches": ["*://a.com/*", "*://b.com/*"],
          "js": ["content_script.js"],
          "run_at": "document_end"
        }]
      } )";
  dir.WriteManifest(kManifest);
  dir.WriteFile(FILE_PATH_LITERAL("content_script.js"),
                "document.body.title = 'Content script has run';");
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  {
    PermissionsManagerWaiter waiter(PermissionsManager::Get(profile()));
    ScriptingPermissionsModifier(profile(), extension)
        .SetWithholdHostPermissions(true);
    waiter.WaitForExtensionPermissionsUpdate();
  }

  // Navigate to a page covered by `content_scripts.matches`. The extension's
  // access to the page is withheld, so the content script should not run and
  // the process should not be reported as having run a content script.
  GURL url = embedded_test_server()->GetURL("a.com", "/title1.html");
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(web_contents, url));
  EXPECT_EQ("", content::EvalJs(web_contents, "document.body.title"));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *web_contents->GetPrimaryMainFrame()->GetProcess(), extension->id()));

  // Grant the extension access to a.com and verify the tracker notices the
  // now-injectable content script.
  {
    PermissionsManagerWaiter waiter(PermissionsManager::Get(profile()));
    ScriptingPermissionsModifier(profile(), extension).GrantHostPermission(url);
    waiter.WaitForExtensionPermissionsUpdate();
  }
  // No script has run in the loaded document, but the tracker conservatively
  // records the process on permission changes (see
  // ScriptInjectionTrackerRestrictedHostBrowserTest).
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *web_contents->GetPrimaryMainFrame()->GetProcess(), extension->id()));

  // After a navigation the content script should actually inject.
  ASSERT_TRUE(NavigateToURL(web_contents, url));
  EXPECT_EQ("Content script has run",
            content::EvalJs(web_contents, "document.body.title"));
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *web_contents->GetPrimaryMainFrame()->GetProcess(), extension->id()));

  // b.com is covered by `content_scripts.matches`, but the user only granted
  // access to a.com - a process hosting b.com should not be reported as
  // having run a content script.
  ASSERT_TRUE(NavigateToURLInNewProcess("b.com", "/title1.html"));
  web_contents = GetActiveWebContents();
  EXPECT_EQ("", content::EvalJs(web_contents, "document.body.title"));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *web_contents->GetPrimaryMainFrame()->GetProcess(), extension->id()));
}

// Test suite covering static content scripts whose access to a host is
// restricted (withheld, or blocked by policy or by the user).
//
// When host access is restored, ScriptInjectionTracker conservatively records
// any process with a matching frame, since it can't tell whether a document
// has yet to reach the script's run location (a false negative would kill the
// renderer).
class ScriptInjectionTrackerRestrictedHostBrowserTest
    : public ScriptInjectionTrackerBrowserTest {
 public:
  void SetUpOnMainThread() override {
    ScriptInjectionTrackerBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
  }

 protected:
  // Loads an extension with `activeTab` and a static content script matching
  // a.com.
  const Extension* LoadExtensionWithAComContentScript() {
    static constexpr char kManifest[] = R"(
        {
          "name": "ScriptInjectionTrackerBrowserTest - Restricted host",
          "version": "1.0",
          "manifest_version": 3,
          "permissions": ["activeTab"],
          "content_scripts": [{
            "matches": ["*://a.com/*"],
            "js": ["content_script.js"],
            "run_at": "document_end"
          }]
        } )";
    extension_dir_.WriteManifest(kManifest);
    extension_dir_.WriteFile(FILE_PATH_LITERAL("content_script.js"),
                             "document.body.title = 'Content script has run';");
    return LoadExtension(extension_dir_.UnpackedPath());
  }

  // Grants `extension` activeTab on the active tab.
  void GrantActiveTab(const Extension& extension) {
    PermissionsManagerWaiter waiter(PermissionsManager::Get(profile()));
    ActiveTabPermissionGranter::FromWebContents(GetActiveWebContents())
        ->GrantIfRequested(&extension, base::DoNothing());
    waiter.WaitForActiveTabPermissionGranted(extension.id());
  }

  // Sets the policy blocked hosts of `extension` to `blocked_hosts`.
  void SetPolicyBlockedHosts(const Extension& extension,
                             const URLPatternSet& blocked_hosts) {
    PermissionsManagerWaiter waiter(PermissionsManager::Get(profile()));
    PermissionsUpdater(profile()).SetPolicyHostRestrictions(
        &extension, blocked_hosts, URLPatternSet());
    waiter.WaitForExtensionPermissionsUpdate();
  }

  // Returns whether ScriptInjectionTracker reports that the process of the
  // active tab ran a content script from `extension`.
  bool DidActiveTabProcessRunContentScript(const Extension& extension) {
    return ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
        *GetActiveWebContents()->GetPrimaryMainFrame()->GetProcess(),
        extension.id());
  }

  // Returns host patterns matching a.com.
  static URLPatternSet GetAComPatterns() {
    URLPatternSet patterns;
    patterns.AddPattern(
        URLPattern(Extension::kValidHostPermissionSchemes, "*://a.com/*"));
    return patterns;
  }

 private:
  TestExtensionDir extension_dir_;
};

// Tests that a static content script with withheld host permissions is
// considered as injectable once the user grants the extension activeTab, but
// only if the page matches the script's URL patterns.
IN_PROC_BROWSER_TEST_F(ScriptInjectionTrackerRestrictedHostBrowserTest,
                       ContentScriptWithWithheldHostPermissionsActiveTab) {
  const Extension* extension = LoadExtensionWithAComContentScript();
  ASSERT_TRUE(extension);
  {
    PermissionsManagerWaiter waiter(PermissionsManager::Get(profile()));
    ScriptingPermissionsModifier(profile(), extension)
        .SetWithholdHostPermissions(true);
    waiter.WaitForExtensionPermissionsUpdate();
  }

  // Grant activeTab on b.com. The content script only matches a.com, so
  // b.com's process must not be recorded as having run a content script.
  ASSERT_TRUE(
      NavigateToURL(GetActiveWebContents(),
                    embedded_test_server()->GetURL("b.com", "/title1.html")));
  GrantActiveTab(*extension);
  EXPECT_FALSE(DidActiveTabProcessRunContentScript(*extension));

  // Navigate to a.com in a new tab, where the extension's access is withheld.
  ASSERT_TRUE(NavigateToURLInNewProcess("a.com", "/title1.html"));
  content::WebContents* web_contents = GetActiveWebContents();
  EXPECT_EQ("", content::EvalJs(web_contents, "document.body.title"));
  EXPECT_FALSE(DidActiveTabProcessRunContentScript(*extension));

  // Granting activeTab makes the content script injectable.
  GrantActiveTab(*extension);
  EXPECT_TRUE(DidActiveTabProcessRunContentScript(*extension));
  ASSERT_TRUE(NavigateToURL(
      web_contents, embedded_test_server()->GetURL("a.com", "/title1.html")));
  EXPECT_EQ("Content script has run",
            content::EvalJs(web_contents, "document.body.title"));
  EXPECT_TRUE(DidActiveTabProcessRunContentScript(*extension));
}

// Tests that a static content script is not considered as injectable on a host
// blocked by the extension's policy (even with activeTab), and that unblocking
// the host makes it injectable without needing a new navigation.
IN_PROC_BROWSER_TEST_F(ScriptInjectionTrackerRestrictedHostBrowserTest,
                       ContentScriptOnPolicyUnblockedHost) {
  const Extension* extension = LoadExtensionWithAComContentScript();
  ASSERT_TRUE(extension);
  SetPolicyBlockedHosts(*extension, GetAComPatterns());

  ASSERT_TRUE(NavigateToURLInNewProcess("a.com", "/title1.html"));
  EXPECT_EQ("", content::EvalJs(GetActiveWebContents(), "document.body.title"));
  EXPECT_FALSE(DidActiveTabProcessRunContentScript(*extension));
  GrantActiveTab(*extension);
  EXPECT_FALSE(DidActiveTabProcessRunContentScript(*extension));

  SetPolicyBlockedHosts(*extension, URLPatternSet());
  EXPECT_TRUE(DidActiveTabProcessRunContentScript(*extension));
}

// Same as above, but for the default policy host restrictions.
IN_PROC_BROWSER_TEST_F(ScriptInjectionTrackerRestrictedHostBrowserTest,
                       ContentScriptOnDefaultPolicyUnblockedHost) {
  const Extension* extension = LoadExtensionWithAComContentScript();
  ASSERT_TRUE(extension);
  PermissionsUpdater(profile()).SetDefaultPolicyHostRestrictions(
      GetAComPatterns(), URLPatternSet());

  ASSERT_TRUE(NavigateToURLInNewProcess("a.com", "/title1.html"));
  EXPECT_EQ("", content::EvalJs(GetActiveWebContents(), "document.body.title"));
  EXPECT_FALSE(DidActiveTabProcessRunContentScript(*extension));

  // There is no observer for default policy updates, so wait for the tracker.
  PermissionsUpdater(profile()).SetDefaultPolicyHostRestrictions(
      URLPatternSet(), URLPatternSet());
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return DidActiveTabProcessRunContentScript(*extension); }));
}

class ScriptInjectionTrackerUserRestrictedHostBrowserTest
    : public ScriptInjectionTrackerRestrictedHostBrowserTest {
 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      extensions_features::kExtensionsMenuAccessControl};
};

// Tests that a static content script is not considered as injectable on a site
// restricted by the user, and that unrestricting the site makes it injectable
// without needing a new navigation.
IN_PROC_BROWSER_TEST_F(ScriptInjectionTrackerUserRestrictedHostBrowserTest,
                       ContentScriptOnUserUnrestrictedSite) {
  const Extension* extension = LoadExtensionWithAComContentScript();
  ASSERT_TRUE(extension);
  PermissionsManager* permissions_manager = PermissionsManager::Get(profile());
  const url::Origin origin = url::Origin::Create(
      embedded_test_server()->GetURL("a.com", "/title1.html"));
  {
    PermissionsManagerWaiter waiter(permissions_manager);
    permissions_manager->AddUserRestrictedSite(origin);
    waiter.WaitForUserPermissionsSettingsChange();
  }

  ASSERT_TRUE(NavigateToURLInNewProcess("a.com", "/title1.html"));
  EXPECT_EQ("", content::EvalJs(GetActiveWebContents(), "document.body.title"));
  EXPECT_FALSE(DidActiveTabProcessRunContentScript(*extension));

  {
    PermissionsManagerWaiter waiter(permissions_manager);
    permissions_manager->RemoveUserRestrictedSite(origin);
    waiter.WaitForUserPermissionsSettingsChange();
  }
  EXPECT_TRUE(DidActiveTabProcessRunContentScript(*extension));
}

// Ensure ScriptInjectionTracker correctly tracks script injections in frames
// which undergo non-network (i.e. no ReadyToCommitNavigation notification)
// navigations after an extension is loaded.  For more details about the
// particular race condition covered by this test please see
// https://docs.google.com/document/d/1Z0-C3Bstva_-NK_bKhcyj4f2kdWjXv8pscuHre7UlSk/edit?usp=sharing
IN_PROC_BROWSER_TEST_F(
    ScriptInjectionTrackerBrowserTest,
    AboutBlankNavigationAfterLoadingExtensionMidwayThroughTest) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // Navigate to a test page that *is* covered by `content_scripts.matches`
  // manifest entry below (the extension is *not* installed at this point yet).
  GURL injected_url =
      embedded_test_server()->GetURL("example.com", "/title1.html");
  content::WebContents* first_tab = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(first_tab, injected_url));

  // Create the test extension.
  TestExtensionDir dir;
  const char kManifestTemplate[] = R"(
      {
        "name": "ScriptInjectionTrackerBrowserTest - Declarative",
        "version": "1.0",
        "manifest_version": 2,
        "permissions": [ "tabs", "<all_urls>" ],
        "content_scripts": [{
          "all_frames": true,
          "match_about_blank": true,
          "matches": ["*://example.com/*"],
          "js": ["content_script.js"],
          "run_at": "document_end"
        }],
        "background": {"scripts": ["background_script.js"]}
      } )";
  dir.WriteManifest(kManifestTemplate);
  dir.WriteFile(FILE_PATH_LITERAL("background_script.js"), "");
  dir.WriteFile(FILE_PATH_LITERAL("content_script.js"), R"(
          document.body.innerText = 'content script has run';
          chrome.test.sendMessage('Hello from content script!');
      )");

  // Load the test extension.  Note that the LoadExtension call below will
  // internally wait for content scripts to be sent to the renderer processes
  // (see ContentScriptLoadWaiter usage in the WaitForExtensionReady method).
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);
  std::string extension_id = extension->id();

  // Open a new tab with 'about:blank'.  This may be tricky, because 1) the
  // initial empty document commits synchronously, without going through
  // ReadyToCommit step and 2) when this test was being written, the initial
  // 'about:blank' did not send a DidCommit IPC to the Browser process.
  ExtensionTestMessageListener listener("Hello from content script!");
  content::WebContentsAddedObserver popup_observer;
  ExecuteScriptAsync(first_tab, "window.open('about:blank', '_blank')");

  // Verify that the content script has been run.
  ASSERT_TRUE(listener.WaitUntilSatisfied());
  content::WebContents* popup = popup_observer.GetWebContents();
  EXPECT_EQ("content script has run",
            content::EvalJs(popup, "document.body.innerText"));

  // Verify that content script didn't run in the opener.  This mostly verifies
  // the test setup/steps.
  EXPECT_NE("content script has run",
            content::EvalJs(first_tab, "document.body.innerText"));

  // Verify that ScriptInjectionTracker correctly says that a content script has
  // been run in the `popup`.  This verifies product code - this is the main
  // verification in this test.
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *popup->GetPrimaryMainFrame()->GetProcess(), extension_id));
}

// Covers detecting content script injection into a 'data:...' URL.
IN_PROC_BROWSER_TEST_F(
    ScriptInjectionTrackerBrowserTest,
    ContentScriptDeclarationInExtensionManifest_DataUrlIframe) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // Install a test extension.
  TestExtensionDir dir;
  const char kManifestTemplate[] = R"(
      {
        "name": "ScriptInjectionTrackerBrowserTest - Declarative",
        "version": "1.0",
        "manifest_version": 3,
        "content_scripts": [{
          "all_frames": true,
          "match_about_blank": true,
          "match_origin_as_fallback": true,
          "matches": ["*://bar.com/*"],
          "js": ["content_script.js"]
        }]
      } )";
  dir.WriteManifest(kManifestTemplate);
  dir.WriteFile(FILE_PATH_LITERAL("content_script.js"), R"(
                document.body.innerText = 'content script has run';
                chrome.test.sendMessage('Hello from content script!'); )");
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  // Navigate to a test page that *is* covered by `content_scripts.matches`
  // manifest entry above.
  content::WebContents* first_tab = nullptr;
  {
    GURL injected_url =
        embedded_test_server()->GetURL("bar.com", "/title1.html");
    ExtensionTestMessageListener listener("Hello from content script!");
    first_tab = GetActiveWebContents();
    ASSERT_TRUE(NavigateToURL(first_tab, injected_url));

    // Verify that content script has been injected.
    ASSERT_TRUE(listener.WaitUntilSatisfied());
    EXPECT_EQ("content script has run",
              content::EvalJs(first_tab, "document.body.innerText"));

    // Verify that ScriptInjectionTracker detected the injection.
    EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
        *first_tab->GetPrimaryMainFrame()->GetProcess(), extension->id()));
  }

  // Add a new subframe with a `data:...` URL.  This will verify that the
  // browser-side ScriptInjectionTracker correctly accounts for the
  // renderer-side support for injecting contents scripts into data: URLs (see
  // r793302).
  {
    ExtensionTestMessageListener listener("Hello from content script!");
    const char kScript[] = R"(
        let iframe = document.createElement('iframe');
        iframe.src = 'data:text/html,contents';
        document.body.appendChild(iframe);
    )";
    ExecuteScriptAsync(first_tab, kScript);

    // Verify that content script has been injected.
    ASSERT_TRUE(listener.WaitUntilSatisfied());
    content::RenderFrameHost* main_frame = first_tab->GetPrimaryMainFrame();
    content::RenderFrameHost* child_frame =
        content::ChildFrameAt(main_frame, 0);
    ASSERT_TRUE(child_frame);
    EXPECT_EQ("content script has run",
              content::EvalJs(main_frame, "document.body.innerText"));
    EXPECT_EQ("content script has run",
              content::EvalJs(child_frame, "document.body.innerText"));

    // Verify that ScriptInjectionTracker properly covered the new child frame
    // (and continues to correctly cover the initial frame).
    //
    // The verification below is a bit redundant, because `main_frame` and
    // `child_frame` are currently hosted in the same process, but this kind of
    // verification is important if 1( we ever consider going back to per-frame
    // tracking or 2) we start isolating opaque-origin/sandboxed frames into a
    // separate process (tracked in https://crbug.com/40082497).
    EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
        *main_frame->GetProcess(), extension->id()));
    EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
        *child_frame->GetProcess(), extension->id()));
  }
}

// Covers detecting content script injection into 'about:blank'.
IN_PROC_BROWSER_TEST_F(
    ScriptInjectionTrackerBrowserTest,
    ContentScriptDeclarationInExtensionManifest_AboutBlankPopup) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // Install a test extension.
  TestExtensionDir dir;
  const char kManifestTemplate[] = R"(
      {
        "name": "ScriptInjectionTrackerBrowserTest - Declarative",
        "version": "1.0",
        "manifest_version": 2,
        "permissions": [ "tabs", "<all_urls>" ],
        "content_scripts": [{
          "all_frames": true,
          "match_about_blank": true,
          "matches": ["*://bar.com/*"],
          "js": ["content_script.js"]
        }]
      } )";
  dir.WriteManifest(kManifestTemplate);
  dir.WriteFile(FILE_PATH_LITERAL("content_script.js"), R"(
                document.body.innerText = 'content script has run';
                chrome.test.sendMessage('Hello from content script!'); )");
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  // Navigate to a test page that *is* covered by `content_scripts.matches`
  // manifest entry above.
  content::WebContents* first_tab = nullptr;
  {
    GURL injected_url =
        embedded_test_server()->GetURL("bar.com", "/title1.html");
    ExtensionTestMessageListener listener("Hello from content script!");
    first_tab = GetActiveWebContents();
    ASSERT_TRUE(NavigateToURL(first_tab, injected_url));

    // Verify that content script has been injected.
    ASSERT_TRUE(listener.WaitUntilSatisfied());
    EXPECT_EQ("content script has run",
              content::EvalJs(first_tab, "document.body.innerText"));

    // Verify that ScriptInjectionTracker properly covered the initial frame.
    EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
        *first_tab->GetPrimaryMainFrame()->GetProcess(), extension->id()));
  }

  // Open a new tab with 'about:blank'.  This may be tricky, because the initial
  // 'about:blank' navigation will not go through ReadyToCommit state.
  {
    ExtensionTestMessageListener listener("Hello from content script!");
    content::WebContentsAddedObserver popup_observer;
    ASSERT_TRUE(ExecJs(first_tab, "window.open('about:blank', '_blank')"));
    content::WebContents* popup = popup_observer.GetWebContents();
    WaitForLoadStop(popup);

    // Verify that content script has been injected.
    ASSERT_TRUE(listener.WaitUntilSatisfied());
    EXPECT_EQ("content script has run",
              content::EvalJs(first_tab, "document.body.innerText"));
    EXPECT_EQ("content script has run",
              content::EvalJs(popup, "document.body.innerText"));

    // Verify that ScriptInjectionTracker properly covered the popup (and
    // continues to correctly cover the initial frame).  The verification below
    // is a bit redundant, because `first_tab` and `popup` are hosted in the
    // same process, but this kind of verification is important if we ever
    // consider going back to per-frame tracking.
    EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
        *first_tab->GetPrimaryMainFrame()->GetProcess(), extension->id()));
    EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
        *popup->GetPrimaryMainFrame()->GetProcess(), extension->id()));
  }
}

// Covers detecting content script injection into an initial empty document.
//
// The code below exercises the test steps from "scenario #3" from the "Tracking
// injections in an initial empty document" section of a @chromium.org document
// here:
// https://docs.google.com/document/d/1MFprp2ss2r9RNamJ7Jxva1bvRZvec3rzGceDGoJ6vW0/edit?usp=sharing
IN_PROC_BROWSER_TEST_F(
    ScriptInjectionTrackerBrowserTest,
    ContentScriptDeclarationInExtensionManifest_SubframeWithInitialEmptyDoc) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // Install a test extension.
  TestExtensionDir dir;
  const char kManifestTemplate[] = R"(
      {
        "name": "ScriptInjectionTrackerBrowserTest - Declarative",
        "version": "1.0",
        "manifest_version": 2,
        "permissions": [ "tabs", "<all_urls>" ],
        "content_scripts": [{
          "all_frames": true,
          "match_about_blank": true,
          "matches": ["*://bar.com/title1.html"],
          "js": ["content_script.js"]
        }]
      } )";
  dir.WriteManifest(kManifestTemplate);
  dir.WriteFile(FILE_PATH_LITERAL("content_script.js"), R"(
      var counter = 0;
      function leaveContentScriptMarker() {
          const kExpectedText = 'content script has run: ';
          if (document.body.innerText.startsWith(kExpectedText))
            return;

          counter += 1;
          document.body.innerText = kExpectedText + counter;
          chrome.test.sendMessage('Hello from content script!');
      }

      // Leave a content script mark *now*.
      leaveContentScriptMarker();

      // Periodically check if the mark needs to be reinserted (with a new value
      // of `counter`).  This helps to demonstrate (in a test step somewhere
      // below) that the content script "survives" a `document.open` operation.
      setInterval(leaveContentScriptMarker, 100);  )");
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  // Navigate to a test page that *is* covered by `content_scripts.matches`
  // manifest entry above.
  content::WebContents* first_tab = nullptr;
  {
    GURL injected_url =
        embedded_test_server()->GetURL("bar.com", "/title1.html");
    ExtensionTestMessageListener listener("Hello from content script!");
    first_tab = GetActiveWebContents();
    ASSERT_TRUE(NavigateToURL(first_tab, injected_url));

    // Verify that content script has been injected.
    ASSERT_TRUE(listener.WaitUntilSatisfied());
    EXPECT_EQ("content script has run: 1",
              content::EvalJs(first_tab, "document.body.innerText"));

    // Verify that ScriptInjectionTracker properly covered the initial frame.
    EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
        *first_tab->GetPrimaryMainFrame()->GetProcess(), extension->id()));
  }

  // Add a new subframe with `src=javascript:...` attribute.  This will leave
  // the subframe at the initial empty document (no navigation / no
  // ReadyToCommit), but still end up injecting the content script.
  //
  // (This is "Step 1" from the doc linked in the comment right above
  // IN_PROC_BROWSER_TEST_F.)
  {
    ExtensionTestMessageListener listener("Hello from content script!");
    const char kScript[] = R"(
        let iframe = document.createElement('iframe');
        iframe.name = 'test-child-frame';
        iframe.src = 'javascript:"something"';
        document.body.appendChild(iframe);
    )";
    ExecuteScriptAsync(first_tab, kScript);
    ASSERT_TRUE(listener.WaitUntilSatisfied());
  }

  // Verify expected properties of the test scenario - the `child_frame` should
  // have stayed at the initial empty document.
  content::RenderFrameHost* main_frame = first_tab->GetPrimaryMainFrame();
  content::RenderFrameHost* child_frame = content::ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(child_frame);
  EXPECT_EQ(main_frame->GetLastCommittedOrigin().Serialize(),
            content::EvalJs(child_frame, "origin"));
  // Renderer-side and browser-side do not exactly agree on the URL of the child
  // frame...
  EXPECT_EQ("about:blank", content::EvalJs(child_frame, "location.href"));
  EXPECT_EQ(GURL(), child_frame->GetLastCommittedURL());

  // Verify that ScriptInjectionTracker properly covered the new child frame
  // (and continues to correctly cover the initial frame).  The verification
  // below is a bit redundant, because `main_frame` and `child_frame` are hosted
  // in the same process, but this kind of verification is important if we ever
  // consider going back to per-frame tracking.
  EXPECT_EQ("content script has run: 1",
            content::EvalJs(main_frame, "document.body.innerText"));
  EXPECT_EQ("content script has run: 1",
            content::EvalJs(child_frame, "document.body.innerText"));
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *main_frame->GetProcess(), extension->id()));
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *child_frame->GetProcess(), extension->id()));

  // Execute `document.open()` on the initial empty document child frame.  The
  // content script injected previously will survive this (event listeners are
  // reset but the `setInterval` callback keeps executing).
  //
  // This step changes the URL of the `child_frame` (in a same-document
  // navigation) from "about:blank" to a URL that (unlike the parent) is no
  // longer covered by the `matches` patterns from the extension manifest.
  {
    // Inject a new frame to execute `document.open` from.
    //
    // (This is "Step 2" from the doc linked in the comment right above
    // IN_PROC_BROWSER_TEST_F.)
    content::TestNavigationObserver nav_observer(first_tab, 1);
    const char kFrameInsertingScriptTemplate[] = R"(
        var f = document.createElement('iframe');
        f.src = $1;
        document.body.appendChild(f);
    )";
    GURL non_injected_url =
        embedded_test_server()->GetURL("bar.com", "/title2.html");
    ASSERT_TRUE(content::ExecJs(
        main_frame,
        content::JsReplace(kFrameInsertingScriptTemplate, non_injected_url)));
    nav_observer.Wait();
  }
  content::RenderFrameHost* another_frame =
      content::ChildFrameAt(main_frame, 1);
  ASSERT_TRUE(another_frame);
  {
    // Execute `document.open`.
    //
    // (This is "Step 3" from the doc linked in the comment right above
    // IN_PROC_BROWSER_TEST_F.)
    ExtensionTestMessageListener listener("Hello from content script!");
    const char kDocumentWritingScript[] = R"(
        var win = window.open('', 'test-child-frame');
        win.document.open();
        win.document.close();
    )";
    ASSERT_TRUE(content::ExecJs(another_frame, kDocumentWritingScript));

    // Demonstrate that the original content script has survived "resetting" of
    // the document.  (document.open/write/close triggers a same-document
    // navigation - it keeps the document/window/RenderFrame[Host];  OTOH we use
    // setInterval because it is one of few things that survive across such
    // boundary - in particular all event listeners will be reset.)
    ASSERT_TRUE(listener.WaitUntilSatisfied());
    EXPECT_EQ("content script has run: 2",
              content::EvalJs(child_frame, "document.body.innerText"));

    // Demonstrate that `document.open` didn't change the URL of the
    // `child_frame`.
    EXPECT_EQ(another_frame->GetLastCommittedURL(),
              content::EvalJs(child_frame, "location.href"));
    EXPECT_EQ(GURL(), child_frame->GetLastCommittedURL());
  }

  // Verify that ScriptInjectionTracker still properly covers both frames.  The
  // verification below is a bit redundant, because `main_frame` and
  // `child_frame` are hosted in the same process, but this kind of verification
  // is important if we ever consider going back to per-frame tracking.
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *main_frame->GetProcess(), extension->id()));
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *child_frame->GetProcess(), extension->id()));
}

// This is a regression test for https://crbug.com/40059263 - it simulates a
// race where an extension is loaded during or before a navigation, resulting in
// ScriptInjectionTracker::DidUpdateContentScriptsInRenderer getting called
// between ReadyToCommit and DidCommit of a navigation from a page where content
// scripts are not injected, to a page where content scripts are injected.
IN_PROC_BROWSER_TEST_F(
    ScriptInjectionTrackerBrowserTest,
    ContentScriptDeclarationInExtensionManifest_ScriptLoadRacesWithDidCommit) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // Navigate to a test page that is *not* covered by `content_scripts.matches`
  // manifest entry used in this test (see `kManifestTemplate` below).
  GURL ignored_url =
      embedded_test_server()->GetURL("foo.test.com", "/title1.html");
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(web_contents, ignored_url));

  // The test uses a long-running `pagehide` handler to postpone DidCommit in a
  // same-process, cross-origin navigation that happens in the next test steps:
  // - "cross-origin" aspect is needed because we need to navigate from a page
  //   not covered by content scripts, into a page covered by content scripts +
  //   because ScriptInjectionTracker ignores the path part of URL patterns
  //   (e.g. calling `MatchesSecurityOrigin()`).
  // - "same-process" aspect is needed because we need a same-process navigation
  //   in order to postpone DidCommit IPC (by having an long-running pagehide
  //   handler).  In a typical desktop setting same-site navigations should be
  //   same-process.
  const char kPagehideHandlerInstallationScript[] = R"(
      window.addEventListener('pagehide', function(event) {
          // BAD CODE - please don't copy&paste.  See below for an explanation
          // why there doesn't seem to a better approach *here* (i.e. see the
          // comment in a section titled "Orchestrate the race condition").
          const sleep_duration = 3000;  // milliseconds
          const start = new Date().getTime();
          do {
            var now = new Date().getTime();
          } while (now < (start + sleep_duration));
      });
  )";
  ASSERT_TRUE(
      content::ExecJs(web_contents, kPagehideHandlerInstallationScript));

  // Prepare a test directory, but don't install an extension just yet.
  TestExtensionDir dir;
  const char kManifestTemplate[] = R"(
      {
        "name": "ScriptInjectionTrackerBrowserTest - Declarative",
        "version": "1.0",
        "manifest_version": 2,
        "permissions": [ "tabs", "<all_urls>" ],
        "content_scripts": [{
          "all_frames": true,
          "match_about_blank": true,
          "matches": ["*://bar.test.com/*"],
          "js": ["content_script.js"]
        }]
      } )";
  dir.WriteManifest(kManifestTemplate);
  dir.WriteFile(FILE_PATH_LITERAL("content_script.js"), R"(
          document.body.innerText = 'content script has run';
          chrome.test.sendMessage('Hello from content script!');
      )");
  base::FilePath unpacked_path = dir.UnpackedPath();

  // *Initiate* navigation to a test page that *is* covered by
  // `content_scripts.matches` manifest entry above and use `navigation_manager`
  // to wait until ReadyToCommit happens,
  GURL injected_url =
      embedded_test_server()->GetURL("bar.test.com", "/title1.html");
  content::TestNavigationManager navigation_manager(web_contents, injected_url);
  bool did_commit_has_happened = false;
  content::CommitMessageDelayer commit_delayer(
      web_contents, injected_url,
      base::BindLambdaForTesting([&](content::RenderFrameHost* frame) {
        // Race step UI.3b (see below).
        did_commit_has_happened = true;
      }));
  ExtensionTestMessageListener listener("Hello from content script!");
  ASSERT_TRUE(
      content::BeginNavigateToURLFromRenderer(web_contents, injected_url));

  // Orchestrate the race condition:
  // *) Race step UI.1: UI thread:
  //      *) UI.1.1: NavigationThrottle pauses the navigation just *before*
  //         ReadyToCommit notifications (when test calls
  //         TestNavigationManager::WaitForResponse).
  //      *) UI.1.2: UI thread: Navigation resumes (when test calls
  //         TestNavigationManager::ResumeNavigation) and
  //         ScriptInjectionTracker::ReadyToCommitNavigation gets called.
  //      *) UI.1.3: UI thread: Loading of the Chrome Extension starts (when
  //         test calls LoadExtension).
  // *) Parallel steps:
  //     *) Race step FILE.2: FILE thread: Extension and its content scripts
  //        continue loading (triggered by step UI.1.3 above; see for example
  //        LoadScriptsOnFileTaskRunner in e/b/extension_user_script_loader.cc).
  //        This is a simplification - loading of content scripts is just *one*
  //        of multiple potential thread hops involved in loading an extension.
  //     *) Race step RENDERER.2: Commit IPC is received and handled:
  //          *) RENDERER.2.1, `pagehide` handler runs
  //          *) RENDERER.2.???, Renderer is notified about newly loaded
  //             extension and its content scripts
  //          *) RENDERER.2.8, `DidCommit` is sent back to the Browser
  //          *) RENDERER.2.9, Content script gets injected (hopefully,
  //             depending on whether step "RENDERER.2.???" happened before)
  // *) Racey steps where ordering matters for the repro, but where the test
  //    doesn't guarantee the ordering between UI.3a and UI.3b:
  //     *) Race step UI.3a: Task posted by FILE.2 gets run on UI thread.
  //        ScriptInjectionTracker::DidUpdateContentScriptsInRenderer get
  //        called.
  //     *) Race step UI.3b: Task posted by IO.2 gets run on UI thread.
  //        DidCommit happens.
  // *) Non-racey step UI.4: UI thread: IPC from the content script is
  //    processed.  The test simulates this by explicitly calling and checking
  //    ScriptInjectionTracker::DidProcessRunContentScriptFromExtension which in
  //    presence of https://crbug.com/40059263 could have incorrectly returned
  //    false.
  //
  // Triggering https://crbug.com/40059263 requires that UI.3a happens before
  // UI.3b - when this happens then ScriptInjectionTracker's
  // DidUpdateContentScriptsInRenderer won't see the newly committed URL and
  // won't realize that content script may be injected into the newly committed
  // document (the fix is to add ScriptInjectionTracker::DidFinishNavigation).
  // Additionally, the repro requires that RENDERER.2.??? happens before the
  // Renderer commits the page.
  //
  // The test doesn't guarantee the ordering of UI.3a and UI.3b, but the desired
  // ordering does happen in practice when running this test (the time from UI.1
  // to UI.3a is around 30 milliseconds which is much shorter than 3000
  // milliseconds used by the `pagehide` handler).  This is already sufficient
  // and helpful for verifying the fix for the product code.  This is not ideal,
  // but making the test more robust seems quite difficult - see the discussion
  // in
  // https://chromium-review.googlesource.com/c/chromium/src/+/3587823/8#message-b4f0abdcc2a6cedf681d33dbe1ddbccc381ad932
  ASSERT_TRUE(navigation_manager.WaitForResponse());          // Step UI.1.1
  navigation_manager.ResumeNavigation();                      // Step UI.1.2
  const Extension* extension = LoadExtension(unpacked_path);  // Step UI.1.3
  ASSERT_TRUE(extension);
  commit_delayer.Wait();                           // Step UI.3b - part1
  ASSERT_TRUE(
      navigation_manager.WaitForNavigationFinished());  // Step UI.3b - part2
  ASSERT_TRUE(listener.WaitUntilSatisfied());      // Step UI.4

  // Verify that content script has been injected.
  EXPECT_EQ("content script has run",
            content::EvalJs(web_contents, "document.body.innerText"));

  // MAIN VERIFICATION: Verify that ScriptInjectionTracker detected the
  // injection.
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *web_contents->GetPrimaryMainFrame()->GetProcess(), extension->id()));
}

// Tests tracking of content scripts injected/declared via
// `chrome.declarativeContent` API. See also:
// https://developer.chrome.com/docs/extensions/reference/declarativeContent/#type-RequestContentScript
IN_PROC_BROWSER_TEST_F(ScriptInjectionTrackerBrowserTest,
                       ContentScriptViaDeclarativeContentApi) {
#if BUILDFLAG(IS_MAC)
  GTEST_SKIP() << "Very flaky on Mac; https://crbug.com/40830799";
#else
  ASSERT_TRUE(embedded_test_server()->Start());

  // Install a test extension.
  TestExtensionDir dir;
  const char kManifestTemplate[] = R"(
      {
        "name": "ScriptInjectionTrackerBrowserTest - Declarative",
        "version": "1.0",
        "manifest_version": 2,
        "permissions": [ "tabs", "<all_urls>", "declarativeContent" ],
        "background": {"scripts": ["background_script.js"]}
      } )";
  const char kBackgroundScript[] = R"(
      var rule = {
        conditions: [
          new chrome.declarativeContent.PageStateMatcher({
            pageUrl: { hostEquals: 'bar.com', schemes: ['http', 'https'] }
          })
        ],
        actions: [ new chrome.declarativeContent.RequestContentScript({
          js: ["content_script.js"]
        }) ]
      };

      chrome.runtime.onInstalled.addListener(function(details) {
          chrome.declarativeContent.onPageChanged.addRules([rule]);
      }); )";
  dir.WriteManifest(kManifestTemplate);
  dir.WriteFile(FILE_PATH_LITERAL("background_script.js"), kBackgroundScript);
  const char kContentScript[] = R"(
      function sendResponse() {
          document.body.innerText = 'content script has run';
          chrome.test.sendMessage('Hello from content script!');
      }
      if (document.readyState === 'complete')
          sendResponse();
      else
          window.onload = sendResponse;
  )";
  dir.WriteFile(FILE_PATH_LITERAL("content_script.js"), kContentScript);
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  // Navigate to a test page that is *not* covered by the PageStateMatcher used
  // above.
  GURL ignored_url = embedded_test_server()->GetURL("foo.com", "/title1.html");
  content::WebContents* first_tab = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(first_tab, ignored_url));

  // Verify that initially no frames show up as having been injected with
  // content scripts.
  EXPECT_EQ("This page has no title.",
            content::EvalJs(first_tab, "document.body.innerText"));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *first_tab->GetPrimaryMainFrame()->GetProcess(), extension->id()));

  // Navigate to a test page that *is* covered by the PageStateMatcher above.
  {
    ExtensionTestMessageListener listener("Hello from content script!");
    ASSERT_TRUE(NavigateToURLInNewProcess("bar.com", "/title1.html"));
    ASSERT_TRUE(listener.WaitUntilSatisfied());

    // Verify that content script has been injected.
    content::WebContents* second_tab = GetActiveWebContents();
    EXPECT_EQ("content script has run",
              content::EvalJs(second_tab, "document.body.innerText"));

    // Verify that ScriptInjectionTracker detected the injection.
    EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
        *second_tab->GetPrimaryMainFrame()->GetProcess(), extension->id()));
  }

  // Verify that still no content script has been run in the `first_tab`.
  EXPECT_EQ("This page has no title.",
            content::EvalJs(first_tab, "document.body.innerText"));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *first_tab->GetPrimaryMainFrame()->GetProcess(), extension->id()));
#endif  // BUILDFLAG(IS_MAC)
}

IN_PROC_BROWSER_TEST_F(ScriptInjectionTrackerBrowserTest, HistoryPushState) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // Install a test extension.
  TestExtensionDir dir;
  const char kManifestTemplate[] = R"(
      {
        "name": "ScriptInjectionTrackerBrowserTest - Declarative",
        "version": "1.0",
        "manifest_version": 2,
        "permissions": [ "tabs", "<all_urls>" ],
        "content_scripts": [{
          "all_frames": true,
          "matches": ["*://bar.com/pushed_url.html"],
          "js": ["content_script.js"],
          "run_at": "document_end"
        }]
      } )";
  dir.WriteManifest(kManifestTemplate);
  dir.WriteFile(FILE_PATH_LITERAL("content_script.js"), R"(
                document.body.innerText = 'content script has run';
                chrome.test.sendMessage('Hello from content script!'); )");
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  // Navigate to a test page that is *not* covered by the URL patterns above,
  // but that immediately executes `history.pushState` that changes the URL
  // to one that *is* covered by the URL patterns above.
  GURL url =
      embedded_test_server()->GetURL("bar.com", "/History/push_state.html");
  ExtensionTestMessageListener listener("Hello from content script!");
  auto* web_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(web_contents, url));

  // Verify that content script has been injected.
  ASSERT_TRUE(listener.WaitUntilSatisfied());
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();
  EXPECT_EQ("content script has run",
            content::EvalJs(main_frame, "document.body.innerText"));

  // Verify that ScriptInjectionTracker detected the injection.
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *main_frame->GetProcess(), extension->id()));
}

// Tests extensions injecting scripts that would *potentially* run in a frame
// that hasn't finished its first initial load. Regression test for
// https://crbug.com/513177497.
IN_PROC_BROWSER_TEST_F(ScriptInjectionTrackerBrowserTest,
                       PendingInjectionsInUncommittedURLs) {
  std::string delayed_path = "/delayed";
  net::test_server::ControllableHttpResponse controllable_response(
      embedded_test_server(), delayed_path);

  ASSERT_TRUE(embedded_test_server()->Start());

  // Install a test extension with permission for a.com but not b.com.
  TestExtensionDir dir;
  const char kManifestTemplate[] = R"(
      {
        "name": "Test Extension",
        "version": "1.0",
        "manifest_version": 3,
        "host_permissions": ["http://a.com/*"],
        "permissions": ["scripting", "tabs"],
        "background": {"service_worker": "background_script.js"}
      } )";
  dir.WriteManifest(kManifestTemplate);
  dir.WriteFile(FILE_PATH_LITERAL("background_script.js"), "");
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  // Navigate to a page on a.com.
  GURL page_url = embedded_test_server()->GetURL("a.com", "/title1.html");
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(web_contents, page_url));

  // Add a cross-origin iframe pointing to b.com.
  GURL iframe_url = embedded_test_server()->GetURL("b.com", "/title1.html");
  const char kScript[] = R"(
      let iframe = document.createElement('iframe');
      iframe.src = $1;
      document.body.appendChild(iframe);
  )";
  ASSERT_TRUE(ExecJs(web_contents, content::JsReplace(kScript, iframe_url)));
  content::WaitForLoadStop(web_contents);

  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();
  content::RenderFrameHost* child_frame = content::ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(child_frame);
  EXPECT_NE(main_frame->GetProcess(), child_frame->GetProcess());

  // Verify that initially no processes show up as having been injected.
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *main_frame->GetProcess(), extension->id()));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *child_frame->GetProcess(), extension->id()));

  // From the child frame (b.com), add a grandchild frame pointing to
  // b.com/delayed.
  // It's important that this be in a child of b.com (and grandchild of a.com)
  // instead of just being a child of a.com so that the pending frame commits
  // in b.com's process (which should not be considered "injected into").
  GURL grandchild_url = embedded_test_server()->GetURL("b.com", delayed_path);
  const char kAddGrandchildScript[] = R"(
      let iframe = document.createElement('iframe');
      iframe.src = $1;
      document.body.appendChild(iframe);
  )";
  // ExecJs will start the navigation but we don't expect it to complete yet
  // (because of our controllable response).
  ASSERT_TRUE(ExecJs(child_frame,
                     content::JsReplace(kAddGrandchildScript, grandchild_url)));

  // Wait for the request to reach the controllable response.
  controllable_response.WaitForRequest();

  // Verify grandchild frame exists and is in the correct (b.com) process.
  content::RenderFrameHost* grandchild_frame =
      content::ChildFrameAt(child_frame, 0);
  ASSERT_TRUE(grandchild_frame);
  EXPECT_EQ(child_frame->GetProcess(), grandchild_frame->GetProcess());
  EXPECT_EQ(GURL(), grandchild_frame->GetLastCommittedURL());

  // Programmatically inject a script into all frames in the tab.
  int tab_id = ExtensionTabUtil::GetTabId(web_contents);
  ExtensionTestMessageListener complete_listener("injection complete");

  // The script below calls executeScript() to inject in all frames. When it
  // injects in the parent frame, it sends an "injection complete" message.
  // In each frame it injects into, it updates document.title to indicate the
  // injection. (Modifying document.title is perceptible across JS worlds.)
  const char kBackgroundScript[] = R"(
      chrome.scripting.executeScript({
          target: {tabId: $1, allFrames: true},
          func: () => {
            document.title = 'injected';
            const isSub = window.top !== window.self;
            if (!isSub) {
              chrome.test.sendMessage('injection complete');
            }
          }
      });
  )";

  std::string background_script = content::JsReplace(kBackgroundScript, tab_id);
  ASSERT_TRUE(BackgroundScriptExecutor::ExecuteScriptAsync(
      profile(), extension->id(), background_script));

  // Wait for the "injection complete" message. This indicates the script ran in
  // the main frame. We can't wait for the child frame injection, because it
  // should never happen. However, we dispatch the message at the same time to
  // all frames in a tab, so if the script were going to be sent to b.com's
  // frame, it would be by now (though it might not have run).
  ASSERT_TRUE(complete_listener.WaitUntilSatisfied());

  // The main frame's process is tracked.
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *main_frame->GetProcess(), extension->id()));

  // The child frame's process is NOT tracked.
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *child_frame->GetProcess(), extension->id()));

  // Allow the frame to finish loading, after which any script that was going
  // to inject, would have injected.
  controllable_response.Send(net::HTTP_OK, "text/html",
                             "<html>Response</html>");
  controllable_response.Done();

  // The child frame's process still should not be tracked.
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *child_frame->GetProcess(), extension->id()));

  // "Manually" verify that the scripts injected as expected (into the main
  // frame and not the child or grandchild).
  // Re-fetch the grandchild frame just in case it went through an RFH swap (we
  // don't expect it to, but this could change with a different architecture).
  grandchild_frame = content::ChildFrameAt(child_frame, 0);

  std::string get_document_title = "document.title";
  EXPECT_EQ("injected", content::EvalJs(main_frame, get_document_title));
  EXPECT_EQ("", content::EvalJs(child_frame, get_document_title));
  EXPECT_EQ("", content::EvalJs(grandchild_frame, get_document_title));
}

// Tests that extensions *can* inject a script into a frame with an
// uncommitted URL if they have access to the effective origin of that frame.
IN_PROC_BROWSER_TEST_F(ScriptInjectionTrackerBrowserTest,
                       PendingInjectionsInUncommittedURLs_SameOrigin) {
  std::string delayed_path = "/delayed";
  net::test_server::ControllableHttpResponse controllable_response(
      embedded_test_server(), delayed_path);

  ASSERT_TRUE(embedded_test_server()->Start());

  // Install a test extension with permission for a.com but not b.com.
  TestExtensionDir dir;
  const char kManifestTemplate[] = R"(
      {
        "name": "Test Extension",
        "version": "1.0",
        "manifest_version": 3,
        "host_permissions": ["http://a.com/*"],
        "permissions": ["scripting", "tabs"],
        "background": {"service_worker": "background_script.js"}
      } )";
  dir.WriteManifest(kManifestTemplate);
  dir.WriteFile(FILE_PATH_LITERAL("background_script.js"), "");
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  // Navigate to a page on a.com, to which the extension has access.
  GURL page_url = embedded_test_server()->GetURL("a.com", "/title1.html");
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(web_contents, page_url));

  // Add a child iframe to b.com/delayed.
  GURL iframe_url = embedded_test_server()->GetURL("b.com", delayed_path);
  const char kScript[] = R"(
      let iframe = document.createElement('iframe');
      iframe.src = $1;
      document.body.appendChild(iframe);
  )";
  ASSERT_TRUE(ExecJs(web_contents, content::JsReplace(kScript, iframe_url)));

  // Wait for the request to reach the controllable response.
  controllable_response.WaitForRequest();

  // Even though the child is loading b.com (a cross-origin frame), it's
  // currently in a.com's site instance and process, and will be until it
  // commits. Verify its state.
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();
  content::RenderFrameHost* child_frame = content::ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(child_frame);
  EXPECT_EQ(main_frame->GetProcess(), child_frame->GetProcess());

  // Initially no processes show up as having been injected.
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *main_frame->GetProcess(), extension->id()));

  // Programmatically inject a script into all frames in the tab.
  int tab_id = ExtensionTabUtil::GetTabId(web_contents);
  int child_frame_id = ExtensionApiFrameIdMap::GetFrameId(child_frame);
  ExtensionTestMessageListener complete_listener("injection complete");

  // The script below calls to execute a script specifically into the child
  // frame. We target the child frame so that the process is only tracked based
  // on that frame, and not on the parent frame (which the extension also has
  // access to). The script will call runtime.sendMessage(), which is waited for
  // by the background context.
  // This should succeed, since the child frame is still in a.com's process
  // (b.com hasn't committed).
  // For completeness, this also modifies document.title so we can confirm the
  // script injected in a frame.
  const char kBackgroundScript[] = R"(
      chrome.runtime.onMessage.addListener((msg) => {
        chrome.test.sendMessage('injection complete');
      });
      // Note: `injectImmediately` is needed so that we don't wait for the
      // frame to commit.
      chrome.scripting.executeScript({
          injectImmediately: true,
          target: {tabId: $1, frameIds: [$2]},
          func: () => {
            document.title = 'injected';
            chrome.runtime.sendMessage('hi');
          }
      });
      chrome.test.sendMessage('sent');
  )";

  std::string background_script =
      content::JsReplace(kBackgroundScript, tab_id, child_frame_id);
  ASSERT_TRUE(BackgroundScriptExecutor::ExecuteScriptAsync(
      profile(), extension->id(), background_script));

  // We can wait for the extension message to arrive.
  ASSERT_TRUE(complete_listener.WaitUntilSatisfied());

  // Verify that the child frame's process is tracked. This is technically a
  // bit superfluous, since otherwise we would have terminated the process when
  // the extension message arrived.
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *child_frame->GetProcess(), extension->id()));
  // The script should have ran in the child, but not the parent.
  std::string get_document_title = "document.title";
  EXPECT_EQ("", content::EvalJs(main_frame, get_document_title));
  EXPECT_EQ("injected", content::EvalJs(child_frame, get_document_title));

  // Allow the frame to finish loading.
  controllable_response.Send(net::HTTP_OK, "text/html",
                             "<html>Response</html>");
  controllable_response.Done();
  content::WaitForLoadStop(web_contents);

  // Re-fetch the child frame; it swapped processes.
  child_frame = content::ChildFrameAt(main_frame, 0);

  // The child frame is now in a new process, which shouldn't be marked as
  // having injected.
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *child_frame->GetProcess(), extension->id()));
  // And we can confirm where the extension injected: in the main frame, but not
  // the (new) child frame.
  EXPECT_EQ("", content::EvalJs(main_frame, get_document_title));
  // Depending on the exact timing, the title of the page may be empty or may
  // be the origin. It should not be "injected".
  std::string child_frame_title =
      content::EvalJs(child_frame, get_document_title).ExtractString();
  EXPECT_TRUE(child_frame_title == "" || child_frame_title == "b.com")
      << "Unexpected title: " << child_frame_title;
}

IN_PROC_BROWSER_TEST_F(
    ScriptInjectionTrackerBrowserTest,
    PendingInjectionsInUncommittedURLs_CrossOrigin_SameSite) {
  std::string delayed_path = "/delayed";
  net::test_server::ControllableHttpResponse controllable_response(
      embedded_test_server(), delayed_path);

  ASSERT_TRUE(embedded_test_server()->Start());

  // Install a test extension with permission to foo.a.com, but not to a.com
  // itself.
  TestExtensionDir dir;
  const char kManifestTemplate[] = R"(
      {
        "name": "Test Extension",
        "version": "1.0",
        "manifest_version": 3,
        "host_permissions": ["http://foo.a.com/*"],
        "permissions": ["scripting", "tabs"],
        "background": {"service_worker": "background_script.js"}
      } )";
  dir.WriteManifest(kManifestTemplate);
  dir.WriteFile(FILE_PATH_LITERAL("background_script.js"), "");
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  // Navigate to a page on a.com; the extension does *not* have access to this
  // page.
  GURL page_url = embedded_test_server()->GetURL("a.com", "/title1.html");
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(web_contents, page_url));

  // Add a child iframe to foo.a.com/delayed. The extension would have access
  // to this frame.
  GURL iframe_url = embedded_test_server()->GetURL("foo.a.com", delayed_path);
  const char kScript[] = R"(
      let iframe = document.createElement('iframe');
      iframe.src = $1;
      document.body.appendChild(iframe);
  )";
  ASSERT_TRUE(ExecJs(web_contents, content::JsReplace(kScript, iframe_url)));

  // Wait for the request to reach the controllable response.
  controllable_response.WaitForRequest();

  // Even though the child is loading foo.a.com (a cross-origin frame from its
  // parent, a.com), it's currently in a.com's site instance and process, and
  // will be until it commits. Verify its state.
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();
  content::RenderFrameHost* child_frame = content::ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(child_frame);
  EXPECT_EQ(main_frame->GetProcess(), child_frame->GetProcess());

  // Initially no processes show up as having been injected.
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *main_frame->GetProcess(), extension->id()));

  // Programmatically inject a script into all frames in the tab.
  int tab_id = ExtensionTabUtil::GetTabId(web_contents);
  ExtensionTestMessageListener sent_listener("sent");

  // The script below calls to execute a script into all frames that will
  // call runtime.sendMessage() if the frame is an iframe. This should succeed,
  // since the child frame is still in a.com's process (b.com hasn't committed).
  const char kBackgroundScript[] = R"(
      chrome.scripting.executeScript({
          target: {tabId: $1, allFrames: true},
          func: () => { document.title = 'injected'; }
      });
      chrome.test.sendMessage('sent');
  )";

  std::string background_script = content::JsReplace(kBackgroundScript, tab_id);
  ASSERT_TRUE(BackgroundScriptExecutor::ExecuteScriptAsync(
      profile(), extension->id(), background_script));

  ASSERT_TRUE(sent_listener.WaitUntilSatisfied());
  // Run the message loop to allow the script injection to be processed
  // browser-side.
  base::RunLoop().RunUntilIdle();

  // The extension should not inject in either the main frame (at a.com, which
  // it doesn't have access to) or the child frame (which is currently at a.com,
  // but is loading foo.a.com).

  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *main_frame->GetProcess(), extension->id()));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *child_frame->GetProcess(), extension->id()));

  std::string get_document_title = "document.title";
  EXPECT_EQ("", content::EvalJs(main_frame, get_document_title));
  EXPECT_EQ("", content::EvalJs(child_frame, get_document_title));

  // Allow the frame to finish loading.
  controllable_response.Send(net::HTTP_OK, "text/html",
                             "<html>Response</html>");
  controllable_response.Done();
  content::WaitForLoadStop(web_contents);

  // The extension still shouldn't have injected in the main frame (a.com).
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *main_frame->GetProcess(), extension->id()));
  EXPECT_EQ("", content::EvalJs(main_frame, get_document_title));

  // Tricky:
  // The child frame pointing to foo.a.com is now loaded, but did *not* undergo
  // a frame swap, because it's a same-site, cross-origin frame. This means its
  // the same RenderFrameHost and process as it previously was. However, the
  // script wasn't injected, because the extension didn't have access to the
  // effective URL of the parent frame at the time the script injection was
  // triggered.
  // Once crbug.com/414437613 is fixed, we can remove the checks for this being
  // the same RFH.
  content::RenderFrameHost* new_child_frame =
      content::ChildFrameAt(main_frame, 0);
  EXPECT_EQ(new_child_frame, child_frame);
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *child_frame->GetProcess(), extension->id()));
  // Depending on the exact timing, the title of the page may be empty or may
  // be the origin. It should not be "injected".
  std::string child_frame_title =
      content::EvalJs(child_frame, get_document_title).ExtractString();
  EXPECT_TRUE(child_frame_title == "" || child_frame_title == "foo.a.com")
      << "Unexpected title: " << child_frame_title;
}

class DynamicScriptsTrackerBrowserTest
    : public ScriptInjectionTrackerBrowserTest {
 public:
  DynamicScriptsTrackerBrowserTest() {
    scoped_feature_list_.InitAndDisableFeature(
        features::kProcessPerSiteUpToMainFrameThreshold);
  }

 private:
  ScopedCurrentChannel current_channel_{version_info::Channel::UNKNOWN};
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Tests tracking of content scripts dynamically injected/declared via
// `chrome.scripting` API.
IN_PROC_BROWSER_TEST_F(DynamicScriptsTrackerBrowserTest,
                       ContentScriptViaScriptingApi) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // Install a test extension.
  TestExtensionDir dir;
  const char kManifestTemplate[] = R"(
      {
        "name": "ScriptInjectionTrackerBrowserTest - ScriptingAPI",
        "version": "1.0",
        "manifest_version": 3,
        "permissions": [ "scripting" ],
        "host_permissions": ["*://*/*"],
        "background": { "service_worker": "worker.js" }
      } )";
  const char kWorkerScript[] = R"(
      var scripts = [{
        id: 'script1',
        matches: ['*://a.com/*'],
        js: ['content_script.js'],
        runAt: 'document_end'
      }];

      chrome.runtime.onInstalled.addListener(function(details) {
        chrome.scripting.registerContentScripts(scripts, () => {
          chrome.test.sendMessage('SCRIPT_LOADED');
        });
      }); )";
  dir.WriteManifest(kManifestTemplate);
  dir.WriteFile(FILE_PATH_LITERAL("worker.js"), kWorkerScript);
  const char kContentScript[] = R"(
      window.onload = function() {
          chrome.test.assertEq('complete', document.readyState);
          document.body.innerText = 'content script has run';
          chrome.test.notifyPass();
      }
  )";
  dir.WriteFile(FILE_PATH_LITERAL("content_script.js"), kContentScript);

  ExtensionTestMessageListener script_loaded_listener("SCRIPT_LOADED");
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);
  ASSERT_TRUE(script_loaded_listener.WaitUntilSatisfied());

  // Navigate to a test page that is *not* covered by the dynamic content script
  // used above.
  GURL ignored_url = embedded_test_server()->GetURL("foo.com", "/title1.html");
  content::WebContents* first_tab = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(first_tab, ignored_url));

  // Verify that initially no frames show up as having been injected with
  // content scripts.
  EXPECT_EQ("This page has no title.",
            content::EvalJs(first_tab, "document.body.innerText"));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *first_tab->GetPrimaryMainFrame()->GetProcess(), extension->id()));

  // Navigate to a test page that *is* covered by the dynamic content script
  // above.
  ResultCatcher catcher;
  ASSERT_TRUE(NavigateToURLInNewProcess("a.com", "/title1.html"));
  ASSERT_TRUE(catcher.GetNextResult());
  content::WebContents* second_tab = GetActiveWebContents();

  // Verify that the new tab shows up as having been injected with content
  // scripts.
  EXPECT_EQ("content script has run",
            content::EvalJs(second_tab, "document.body.innerText"));
  EXPECT_EQ("This page has no title.",
            content::EvalJs(first_tab, "document.body.innerText"));
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *second_tab->GetPrimaryMainFrame()->GetProcess(), extension->id()));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *first_tab->GetPrimaryMainFrame()->GetProcess(), extension->id()));
}

// Tests tracking of content scripts dynamically injected/declared via
// `chrome.scripting` API only when extension requests host permissions.
IN_PROC_BROWSER_TEST_F(DynamicScriptsTrackerBrowserTest,
                       ContentScriptViaScriptingApi_HostPermissions) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // Install an extension with a content script that wants to inject in all
  // sites but extension only requests 'requested.com' host permissions.
  TestExtensionDir dir;
  const char kManifestTemplate[] = R"(
      {
        "name": "ScriptingAPI - host permissions",
        "version": "1.0",
        "manifest_version": 3,
        "permissions": [ "scripting" ],
        "host_permissions": ["*://requested.com/*"],
        "background": { "service_worker": "worker.js" }
      } )";
  const char kWorkerScript[] = R"(
      var scripts = [{
        id: 'script1',
        matches: ['<all_urls>'],
        js: ['content_script.js'],
        runAt: 'document_end'
      }];

      chrome.runtime.onInstalled.addListener(function(details) {
        chrome.scripting.registerContentScripts(scripts, () => {
          chrome.test.sendMessage('SCRIPT_LOADED');
        });
      }); )";
  dir.WriteManifest(kManifestTemplate);
  dir.WriteFile(FILE_PATH_LITERAL("worker.js"), kWorkerScript);
  const char kContentScript[] = R"(
      document.body.innerText = 'content script has run';
  )";
  dir.WriteFile(FILE_PATH_LITERAL("content_script.js"), kContentScript);

  ExtensionTestMessageListener script_loaded_listener("SCRIPT_LOADED");
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);
  ASSERT_TRUE(script_loaded_listener.WaitUntilSatisfied());

  // Navigate to a test page that is not in the extension's host permissions.
  GURL ignored_url =
      embedded_test_server()->GetURL("non-requested.com", "/title1.html");
  content::WebContents* first_tab = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(first_tab, ignored_url));

  // Verify that initially no frames show up as having been injected with
  // content scripts.
  EXPECT_EQ("This page has no title.",
            content::EvalJs(first_tab, "document.body.innerText"));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *first_tab->GetPrimaryMainFrame()->GetProcess(), extension->id()));

  // Navigate to a page that is in the extension's host permission and is in the
  // content script 'matches'.
  ASSERT_TRUE(NavigateToURLInNewProcess("requested.com", "/title1.html"));
  content::WebContents* second_tab = GetActiveWebContents();

  // Verify that the new tab shows up as having been injected with content
  // scripts.
  EXPECT_EQ("content script has run",
            content::EvalJs(second_tab, "document.body.innerText"));
  EXPECT_EQ("This page has no title.",
            content::EvalJs(first_tab, "document.body.innerText"));
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *second_tab->GetPrimaryMainFrame()->GetProcess(), extension->id()));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *first_tab->GetPrimaryMainFrame()->GetProcess(), extension->id()));
}

// Regression test for https://crbug.com/40064211.
IN_PROC_BROWSER_TEST_F(DynamicScriptsTrackerBrowserTest,
                       ContentScriptViaScriptingApiWhileIdle) {
  // The test orchestrates the following sequence of events.
  //
  // Step 1: `DidFinishNavigation` for a.com/controllable_request.html
  //         - At this point DOMContentLoaded will not happen yet because
  //           we use `ControllableHttpResponse`.
  //         - At this point `ScriptInjectionTracker::DidFinishNavigation`
  //           will be called (and we want that to happen before step 2, because
  //           we want to prevent `ScriptInjectionTracker` from relying on
  //           `DidFinishNavigation` to learn about newly registered content
  //           scripts)
  //
  // Step 2: `chrome.scripting.registerContentScripts`
  //         - registering content script injection for a.com
  //         - when the script gets loaded (step 2b)
  //           `ScriptInjectionTracker::DidUpdateContentScriptsInRenderer` will
  //           be called (but as described in https://crbug.com/40064211 there
  //           may be trouble with seeing the newly registered scripts)
  //
  // Step 3: DOMContentLoaded
  //         - Triggered by `controllable_request.Done()`
  //         - This enables injecting the content script (at `document_end`)
  //
  // Step 4: Content script gets injected
  //
  // Step 5: Verification if `ScriptInjectionTracker` understands that the
  // content script has been injected.

  // Set up ControllableHttpResponse to control the timing of the navigation
  // (and therefore to control the timing of the "DOMContentLoaded" event
  // and therefore the timing of content script injection).
  std::string navigation_relative_path = "/controllable_request.html";
  net::test_server::ControllableHttpResponse navigation_response(
      embedded_test_server(), navigation_relative_path);
  ASSERT_TRUE(embedded_test_server()->Start());

  // Install a test extension.
  TestExtensionDir dir;
  const char kManifestTemplate[] = R"(
      {
        "name": "ScriptInjectionTrackerBrowserTest - ScriptingAPI",
        "version": "1.0",
        "manifest_version": 3,
        "permissions": [ "scripting" ],
        "host_permissions": ["*://*/*"]
      } )";
  dir.WriteManifest(kManifestTemplate);
  dir.WriteFile(FILE_PATH_LITERAL("page.html"), "<p>Extension page</p>");
  const char kContentScript[] = R"(
      // TODO(crbug.com/40943155): Remove `console.log` after confirming
      // that the test is no longer flaky
      console.log('CONTENT SCRIPT: running...');

      // `document_end` waits for `DOMContentLoaded`.  `document.body` should
      // therefore be already available.
      chrome.test.assertTrue(!!document.body);

      document.body.innerText = 'content script has run';
      chrome.test.notifyPass();

      // TODO(crbug.com/40943155): Remove `console.log` after confirming
      // that the test is no longer flaky
      console.log('CONTENT SCRIPT: running... DONE.');
  )";
  dir.WriteFile(FILE_PATH_LITERAL("content_script.js"), kContentScript);
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  // Navigate to an extension page (so that later we can call
  // `chrome.scripting.registerContentScripts`).
  content::RenderFrameHost* extension_frame = ui_test_utils::NavigateToURL(
      browser(), extension->GetResourceURL("page.html"));
  ASSERT_TRUE(extension_frame);

  // Step 1: Navigate to a test page that *will later* be covered by the dynamic
  // content script.  Wait for DidFinishNavigation, but do *not* wait for
  // `onload` event.
  {
    GURL main_url =
        embedded_test_server()->GetURL("a.com", navigation_relative_path);
    content::TestNavigationObserver nav_observer(main_url);
    nav_observer.StartWatchingNewWebContents();
    ui_test_utils::NavigateToURLWithDisposition(
        browser(), main_url,
        ui::mojom::WindowOpenDisposition::kNewForegroundTab,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_TAB);
    navigation_response.WaitForRequest();
    navigation_response.Send(net::HTTP_OK, "text/html",
                             "<p>First paragraph</p>");
    nav_observer.WaitForNavigationFinished();
  }
  content::WebContents* second_tab = GetActiveWebContents();

  // Verify that initially the process doesn't show up as having been injected
  // with content scripts.  We can't inspect `document.body.innerText` because
  // "DOMContentLoaded" didn't happen yet (i.e. maybe none of HTML has been
  // parsed yet).
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *second_tab->GetPrimaryMainFrame()->GetProcess(), extension->id()));

  {
    UserScriptManager* user_script_manager =
        ExtensionSystem::Get(second_tab->GetBrowserContext())
            ->user_script_manager();
    ExtensionUserScriptLoader* user_script_loader =
        user_script_manager->GetUserScriptLoaderForExtension(extension->id());
    ContentScriptLoadWaiter content_script_load_waiter(user_script_loader);

    // Step 2: Register a dynamic content script.
    {
      const char kRegistrationScript[] = R"(
          chrome.scripting.registerContentScripts([{
            id: 'script1',
            matches: ['*://a.com/*'],
            js: ['content_script.js'],
            runAt: 'document_idle'
          }]);
      )";
      ASSERT_TRUE(content::ExecJs(extension_frame, kRegistrationScript));
    }

    // Step 2b: Wait until the dynamic content script loads (in the same message
    // loop iteration the ScriptInjectionTracker's
    // DidUpdateContentScriptsInRenderer will run.
    ResultCatcher catcher;
    content_script_load_waiter.Wait();

    // At this point ScriptInjectionTracker should already be aware about the
    // content script.
    EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
        *second_tab->GetPrimaryMainFrame()->GetProcess(), extension->id()));

    // Step 3: Finish sending the page contents over the network.  This will
    // unblock `DOMContentLoaded` event and will allow injecting the script at
    // `document_end` time.
    {
      navigation_response.Send(net::HTTP_OK, "text/html",
                               "<p>Second paragraph</p>");
      navigation_response.Done();

      // Step 4: Wait until content script gets injected.
      ASSERT_TRUE(catcher.GetNextResult());
    }
  }

  // Step 5: Verify again that the second tab shows up as having been injected
  // with content scripts.
  EXPECT_EQ("content script has run",
            content::EvalJs(second_tab, "document.body.innerText"));
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *second_tab->GetPrimaryMainFrame()->GetProcess(), extension->id()));
}

// Tests that ScriptInjectionTracker monitors extension permission changes and
// updates the renderer data accordingly.
IN_PROC_BROWSER_TEST_F(DynamicScriptsTrackerBrowserTest,
                       UpdateHostPermissions) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // Step 1: Install extension with <all_urls> optional host permissions and
  // dynamic content script with a.com matches.
  TestExtensionDir dir;
  const char kManifestTemplate[] = R"(
      {
        "name": "ScriptingAPI - Update host permissions",
        "version": "1.0",
        "manifest_version": 3,
        "permissions": [ "scripting" ],
        "optional_host_permissions": ["<all_urls>"],
        "background": { "service_worker": "worker.js" }
      } )";
  const char kWorkerScript[] = R"(
      var scripts = [{
        id: 'script1',
        matches: ['*://a.com/*'],
        js: ['content_script.js'],
        runAt: 'document_end'
      }];

      chrome.runtime.onInstalled.addListener(function(details) {
        chrome.scripting.registerContentScripts(scripts, () => {
          chrome.test.sendMessage('SCRIPT_LOADED');
        });
      }); )";
  dir.WriteManifest(kManifestTemplate);
  dir.WriteFile(FILE_PATH_LITERAL("worker.js"), kWorkerScript);
  const char kContentScript[] = R"(
      document.body.title = 'Content script has run';
  )";
  dir.WriteFile(FILE_PATH_LITERAL("content_script.js"), kContentScript);

  ExtensionTestMessageListener script_loaded_listener("SCRIPT_LOADED");
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);
  ASSERT_TRUE(script_loaded_listener.WaitUntilSatisfied());

  // Step 2: Navigate to a.com. Verify that the process doesn't show up
  // as having been injected with content scripts.
  GURL optional_url = embedded_test_server()->GetURL("a.com", "/title1.html");
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(web_contents, optional_url));

  EXPECT_EQ("This page has no title.",
            content::EvalJs(web_contents, "document.body.innerText"));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *web_contents->GetPrimaryMainFrame()->GetProcess(), extension->id()));

  // Step 3: Grant optional permissions.
  permissions_test_util::GrantOptionalPermissionsAndWaitForCompletion(
      profile(), *extension,
      PermissionsParser::GetOptionalPermissions(extension));

  // Step 4: Navigate to a.com in the same renderer. Verify process
  // shows up as having been injected with content script and content script is
  // injected.
  ASSERT_TRUE(NavigateToURL(web_contents, optional_url));

  EXPECT_EQ("Content script has run",
            content::EvalJs(web_contents, "document.body.title"));
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *web_contents->GetPrimaryMainFrame()->GetProcess(), extension->id()));
}

// Tests that ScriptInjectionTracker monitors extension permission changes
// between commit and load, and updates the renderer data accordingly.
// TODO(crbug.com/41495179): Flaky test.
#if BUILDFLAG(IS_LINUX)
#define MAYBE_UpdateHostPermissions_RaceCondition \
  DISABLED_UpdateHostPermissions_RaceCondition
#else
#define MAYBE_UpdateHostPermissions_RaceCondition \
  UpdateHostPermissions_RaceCondition
#endif
IN_PROC_BROWSER_TEST_F(DynamicScriptsTrackerBrowserTest,
                       MAYBE_UpdateHostPermissions_RaceCondition) {
  // Step 0: Set up ControllableHttpResponse to control the timing of the
  // navigation (and therefore to control the timing of the "DOMContentLoaded"
  // event and therefore the timing of content script injection).
  std::string navigation_relative_path = "/controllable_request.html";
  net::test_server::ControllableHttpResponse navigation_response(
      embedded_test_server(), navigation_relative_path);
  ASSERT_TRUE(embedded_test_server()->Start());

  // Step 1: Install extension with <all_urls> optional host permissions and
  // dynamic content script with a.com matches.
  TestExtensionDir dir;
  const char kManifestTemplate[] = R"(
      {
        "name": "ScriptingAPI - Update host permissions, race condition",
        "version": "1.0",
        "manifest_version": 3,
        "permissions": [ "scripting" ],
        "optional_host_permissions": ["<all_urls>"],
        "background": { "service_worker": "worker.js" }
      } )";
  const char kWorkerScript[] = R"(
      var scripts = [{
        id: 'script1',
        matches: ['*://a.com/*'],
        js: ['content_script.js'],
        runAt: 'document_end'
      }];

      chrome.runtime.onInstalled.addListener(function(details) {
        chrome.scripting.registerContentScripts(scripts, () => {
          chrome.test.sendMessage('SCRIPT_LOADED');
        });
      }); )";
  dir.WriteManifest(kManifestTemplate);
  dir.WriteFile(FILE_PATH_LITERAL("worker.js"), kWorkerScript);
  const char kContentScript[] = R"(
      document.body.title = 'Content script has run';
      chrome.test.notifyPass();
  )";
  dir.WriteFile(FILE_PATH_LITERAL("content_script.js"), kContentScript);

  ExtensionTestMessageListener script_loaded_listener("SCRIPT_LOADED");
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);
  ASSERT_TRUE(script_loaded_listener.WaitUntilSatisfied());

  // Step 2: Start navigation to a.com and verify tracker doesn't run
  // content script.

  // Navigate to a test page that *will later* be covered by the dynamic
  // content script.  Wait for DidFinishNavigation, but do *not* wait for
  // `onload` event.
  {
    GURL main_url =
        embedded_test_server()->GetURL("a.com", navigation_relative_path);
    content::TestNavigationObserver nav_observer(main_url);
    nav_observer.StartWatchingNewWebContents();
    ui_test_utils::NavigateToURLWithDisposition(
        browser(), main_url,
        ui::mojom::WindowOpenDisposition::kNewForegroundTab,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_TAB);
    navigation_response.WaitForRequest();
    navigation_response.Send(net::HTTP_OK, "text/html",
                             "<p>First paragraph</p>");
    nav_observer.WaitForNavigationFinished();
  }

  // Verify that initially the process doesn't show up as having been injected
  // with content scripts.  We can't inspect `document.body.innerText` because
  // "DOMContentLoaded" didn't happen yet (i.e. maybe none of HTML has been
  // parsed yet).
  content::WebContents* web_contents = GetActiveWebContents();
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *web_contents->GetPrimaryMainFrame()->GetProcess(), extension->id()));

  // Step 3: Grant optional permissions and verify tracker runs the content
  // script.
  permissions_test_util::GrantOptionalPermissionsAndWaitForCompletion(
      profile(), *extension,
      PermissionsParser::GetOptionalPermissions(extension));

  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *web_contents->GetPrimaryMainFrame()->GetProcess(), extension->id()));

  // Step 4: Finish navigation and verify content script is injected.
  // Finish sending the page contents over the network.  This will unblock
  // `DOMContentLoaded` event and will allow injecting the script at
  // `document_end` time.
  {
    ResultCatcher catcher;
    navigation_response.Send(net::HTTP_OK, "text/html",
                             "<p>Second paragraph</p>");
    navigation_response.Done();
    ASSERT_TRUE(catcher.GetNextResult());
  }

  EXPECT_EQ("Content script has run",
            content::EvalJs(web_contents, "document.body.title"));
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *web_contents->GetPrimaryMainFrame()->GetProcess(), extension->id()));
}

// Tests that ScriptInjectionTracker updates the renderer data when activeTab is
// granted.
IN_PROC_BROWSER_TEST_F(DynamicScriptsTrackerBrowserTest, ActiveTabGranted) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // Step 1: Install extension with <all_urls> optional host permissions and
  // dynamic content script with a.com matches.
  TestExtensionDir dir;
  const char kManifestTemplate[] = R"(
      {
        "name": "activeTab extension",
        "version": "1.0",
        "manifest_version": 3,
        "permissions": [ "scripting", "activeTab" ],
        "background": { "service_worker": "worker.js" }
      } )";
  const char kWorkerScript[] = R"(
      var scripts = [{
        id: 'script1',
        matches: ['*://a.com/*'],
        js: ['content_script.js'],
        runAt: 'document_end'
      }];

      chrome.runtime.onInstalled.addListener(function(details) {
        chrome.scripting.registerContentScripts(scripts, () => {
          chrome.test.sendMessage('SCRIPT_LOADED');
        });
      }); )";
  dir.WriteManifest(kManifestTemplate);
  dir.WriteFile(FILE_PATH_LITERAL("worker.js"), kWorkerScript);
  const char kContentScript[] = R"(
      document.body.title = 'Content script has run';
  )";
  dir.WriteFile(FILE_PATH_LITERAL("content_script.js"), kContentScript);

  ExtensionTestMessageListener script_loaded_listener("SCRIPT_LOADED");
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);
  ASSERT_TRUE(script_loaded_listener.WaitUntilSatisfied());

  // Step 2: Navigate to a.com. Verify that the process doesn't show up as
  // having been injected with content scripts.
  GURL url = embedded_test_server()->GetURL("a.com", "/title1.html");
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(web_contents, url));

  EXPECT_EQ("This page has no title.",
            content::EvalJs(web_contents, "document.body.innerText"));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *web_contents->GetPrimaryMainFrame()->GetProcess(), extension->id()));

  // Step 3: Grant activeTab and verify tracker runs the content script.
  PermissionsManagerWaiter waiter(PermissionsManager::Get(profile()));
  ActiveTabPermissionGranter::FromWebContents(web_contents)
      ->GrantIfRequested(extension, base::DoNothing());
  waiter.WaitForActiveTabPermissionGranted(extension->id());

  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *web_contents->GetPrimaryMainFrame()->GetProcess(), extension->id()));

  // Step 4: Navigate to a.com in the same renderer. Verify process shows up as
  // having been injected with content script, and content script is injected.
  ASSERT_TRUE(NavigateToURL(web_contents, url));
  EXPECT_EQ("Content script has run",
            content::EvalJs(web_contents, "document.body.title"));
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *web_contents->GetPrimaryMainFrame()->GetProcess(), extension->id()));

  // Step 5: Navigate to a.com on a new renderer. Verify process doesn't show up
  // as having been injected with content scripts, since tab permission was
  // granted only to the active tab.
  ASSERT_TRUE(NavigateToURLInNewProcess("a.com", "/title1.html"));
  web_contents = GetActiveWebContents();
  EXPECT_EQ("This page has no title.",
            content::EvalJs(web_contents, "document.body.innerText"));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *web_contents->GetPrimaryMainFrame()->GetProcess(), extension->id()));
}

using UserScriptTrackerBrowserTest = ScriptInjectionTrackerBrowserTest;

// Tests tracking of user scripts dynamically injected/declared via
// `chrome.userScripts` API.
IN_PROC_BROWSER_TEST_F(UserScriptTrackerBrowserTest,
                       UserScriptViaUserScriptsApi) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // Install a test extension with a user script.
  TestExtensionDir dir;
  const char kManifestTemplate[] = R"(
      {
        "name": "register user script",
        "version": "1.0",
        "manifest_version": 3,
        "permissions": ["userScripts"],
        "host_permissions": ["<all_urls>"],
        "background": {"service_worker": "worker.js"}
      })";
  dir.WriteManifest(kManifestTemplate);

  const char kServiceWorker[] = R"(
      var scripts = [{
        id: 'us1',
        matches: ['*://requested.com/*'],
        js: [{ file: "user_script.js"}],
        runAt: 'document_end'
      }];

      async function registerUserScripts() {
        await chrome.userScripts.register(scripts, () => {
          chrome.test.sendMessage('SCRIPT_LOADED');
        });
      }

      // Wait for the user scripts API to be allowed before continuing.
      chrome.test.sendMessage('ready', () => {
        registerUserScripts();
      });
  )";
  dir.WriteFile(FILE_PATH_LITERAL("worker.js"), kServiceWorker);

  const char kUserScript[] = R"(
      window.onload = function() {
          chrome.test.assertEq('complete', document.readyState);
          document.body.innerText = 'user script has run';
          chrome.test.notifyPass();
      }
  )";
  dir.WriteFile(FILE_PATH_LITERAL("user_script.js"), kUserScript);

  // Load the extension, but pause it before it starts to enable the userScripts
  // API, then register the user script, and then continue with the test.
  ExtensionTestMessageListener extension_background_ready(
      "ready", ReplyBehavior::kWillReply);
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);
  ASSERT_TRUE(extension_background_ready.WaitUntilSatisfied());
  user_scripts_test_util::SetUserScriptsAPIAllowed(profile(), extension->id(),
                                                   /*allowed=*/true);
  ExtensionTestMessageListener script_loaded_listener("SCRIPT_LOADED");
  extension_background_ready.Reply("");
  ASSERT_TRUE(script_loaded_listener.WaitUntilSatisfied());

  // Navigate to a page that is not in the user script 'matches'.
  GURL ignored_url =
      embedded_test_server()->GetURL("other.com", "/title1.html");
  content::WebContents* first_tab = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(first_tab, ignored_url));

  // Verify that no frames show up as having been injected with user scripts.
  EXPECT_EQ("This page has no title.",
            content::EvalJs(first_tab, "document.body.innerText"));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunUserScriptFromExtension(
      *first_tab->GetPrimaryMainFrame()->GetProcess(), extension->id()));

  // Navigate to a page that is in the user script 'matches'.
  ResultCatcher catcher;
  ASSERT_TRUE(NavigateToURLInNewProcess("requested.com", "/title1.html"));
  ASSERT_TRUE(catcher.GetNextResult());
  content::WebContents* second_tab = GetActiveWebContents();

  // Verify that the new tab shows up as having been injected with user scripts.
  EXPECT_EQ("user script has run",
            content::EvalJs(second_tab, "document.body.innerText"));
  EXPECT_EQ("This page has no title.",
            content::EvalJs(first_tab, "document.body.innerText"));
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunUserScriptFromExtension(
      *second_tab->GetPrimaryMainFrame()->GetProcess(), extension->id()));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunUserScriptFromExtension(
      *first_tab->GetPrimaryMainFrame()->GetProcess(), extension->id()));

  // Confidence check: injecting a user script should not count as injecting a
  // content script.
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *second_tab->GetPrimaryMainFrame()->GetProcess(), extension->id()));
}

// Tests tracking of user scripts dynamically injected/declared via
// `chrome.userScripts` API only when extension requests host permissions.
IN_PROC_BROWSER_TEST_F(UserScriptTrackerBrowserTest,
                       UserScriptViaUserScriptsApi_HostPermissions) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // Install an extension with a user script that wants to inject in all
  // sites but extension only requests 'requested.com' host permissions.
  TestExtensionDir dir;
  const char kManifestTemplate[] = R"(
      {
        "name": "UserScriptAPI - host permissions",
        "version": "1.0",
        "manifest_version": 3,
        "permissions": ["userScripts"],
        "host_permissions": ["*://requested.com/*"],
        "background": {"service_worker": "worker.js"}
      })";
  dir.WriteManifest(kManifestTemplate);

  const char kServiceWorker[] = R"(
      var scripts = [{
        id: 'us1',
        matches: ['<all_urls>'],
        js: [{ file: "user_script.js"}],
        runAt: 'document_end'
      }];

      async function registerUserScripts() {
        await chrome.userScripts.register(scripts, () => {
          chrome.test.sendMessage('SCRIPT_LOADED');
        });
      }

      // Wait for the user scripts API to be allowed before continuing.
      chrome.test.sendMessage('ready', () => {
        registerUserScripts();
      });
  )";
  dir.WriteFile(FILE_PATH_LITERAL("worker.js"), kServiceWorker);

  const char kUserScript[] = R"(
      document.body.innerText = 'user script has run';
      chrome.test.sendMessage('SCRIPT_INJECTED');
  )";
  dir.WriteFile(FILE_PATH_LITERAL("user_script.js"), kUserScript);

  // Load the extension, but pause it before it starts to enable the userScripts
  // API, then register the user script, and then continue with the test.
  ExtensionTestMessageListener extension_background_ready(
      "ready", ReplyBehavior::kWillReply);
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);
  ASSERT_TRUE(extension_background_ready.WaitUntilSatisfied());
  user_scripts_test_util::SetUserScriptsAPIAllowed(profile(), extension->id(),
                                                   /*allowed=*/true);
  ExtensionTestMessageListener script_loaded_listener("SCRIPT_LOADED");
  extension_background_ready.Reply("");
  ASSERT_TRUE(script_loaded_listener.WaitUntilSatisfied());

  // Navigate to a page that is not in the extension's host permissions.
  GURL ignored_url =
      embedded_test_server()->GetURL("non-requested.com", "/title1.html");
  content::WebContents* first_tab = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(first_tab, ignored_url));

  // Verify that no frames show up as having been injected with user scripts.
  EXPECT_EQ("This page has no title.",
            content::EvalJs(first_tab, "document.body.innerText"));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunUserScriptFromExtension(
      *first_tab->GetPrimaryMainFrame()->GetProcess(), extension->id()));

  // Navigate to a page that is in the extension's host permission and is in the
  // user script 'matches'.
  ExtensionTestMessageListener listener("SCRIPT_INJECTED");
  ASSERT_TRUE(NavigateToURLInNewProcess("requested.com", "/title1.html"));
  ASSERT_TRUE(listener.WaitUntilSatisfied());
  content::WebContents* second_tab = GetActiveWebContents();

  // Verify that the new tab shows up as having been injected with user scripts.
  EXPECT_EQ("user script has run",
            content::EvalJs(second_tab, "document.body.innerText"));
  EXPECT_EQ("This page has no title.",
            content::EvalJs(first_tab, "document.body.innerText"));
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunUserScriptFromExtension(
      *second_tab->GetPrimaryMainFrame()->GetProcess(), extension->id()));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunUserScriptFromExtension(
      *first_tab->GetPrimaryMainFrame()->GetProcess(), extension->id()));

  // Confidence check: injecting a user script should not count as injecting a
  // content script.
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *second_tab->GetPrimaryMainFrame()->GetProcess(), extension->id()));
}

// The following tests use Chrome Apps, which are only supported on ChromeOS.
#if BUILDFLAG(IS_CHROMEOS)
class ScriptInjectionTrackerAppBrowserTest : public PlatformAppBrowserTest {
 public:
  ScriptInjectionTrackerAppBrowserTest() = default;

  void SetUpOnMainThread() override {
    PlatformAppBrowserTest::SetUpOnMainThread();

    host_resolver()->AddRule("*", "127.0.0.1");
    content::SetupCrossSiteRedirector(embedded_test_server());
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  guest_view::TestGuestViewManager* GetGuestViewManager() {
    return factory_.GetOrCreateTestGuestViewManager(
        profile(),
        ExtensionsAPIClient::Get()->CreateGuestViewManagerDelegate());
  }

 private:
  guest_view::TestGuestViewManagerFactory factory_;
};

// Tests that ScriptInjectionTracker detects content scripts injected via
// <webview> (aka GuestView) APIs. This test covers a basic injection scenario.
IN_PROC_BROWSER_TEST_F(ScriptInjectionTrackerAppBrowserTest,
                       WebViewContentScript) {
  // Install an unrelated test extension (for testing that
  // ScriptInjectionTracker doesn't think that *all* extensions are injecting
  // scripts into a webView).
  TestExtensionDir unrelated_dir;
  const char kUnrelatedManifest[] = R"(
      {
        "name": "ScriptInjectionTrackerBrowserTest - Unrelated",
        "version": "1.0",
        "manifest_version": 2,
        "permissions": [ "tabs", "<all_urls>" ],
        "content_scripts": [{
          "all_frames": true,
          "matches": ["*://bar.com/*"],
          "js": ["content_script.js"],
          "run_at": "document_start"
        }]
      } )";
  unrelated_dir.WriteManifest(kUnrelatedManifest);
  unrelated_dir.WriteFile(FILE_PATH_LITERAL("content_script.js"), R"(
      chrome.test.sendMessage('Hello from extension content script!'); )");
  const Extension* unrelated_extension =
      LoadExtension(unrelated_dir.UnpackedPath());
  ASSERT_TRUE(unrelated_extension);

  // Load the test app.
  TestExtensionDir dir;
  const char kManifest[] = R"(
      {
        "name": "ScriptInjectionTrackerBrowserTest - App",
        "version": "1.0",
        "manifest_version": 2,
        "permissions": ["*://*/*", "webview"],
        "app": {
          "background": {
            "scripts": ["background_script.js"]
          }
        }
      } )";
  dir.WriteManifest(kManifest);
  const char kBackgroundScript[] = R"(
      chrome.app.runtime.onLaunched.addListener(function() {
        chrome.app.window.create('page.html', {}, function () {});
      });
  )";
  dir.WriteFile(FILE_PATH_LITERAL("background_script.js"), kBackgroundScript);
  const char kPage[] = R"(
      <div id="webview-tag-container"></div>
  )";
  dir.WriteFile(FILE_PATH_LITERAL("page.html"), kPage);

  // Launch the test app and grab its WebContents.
  const Extension* app = LoadAndLaunchApp(dir.UnpackedPath());
  ASSERT_TRUE(app);
  content::WebContents* app_contents = GetFirstAppWindowWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(app_contents));

  // Navigate the <webview> tag and grab the `guest_process`.
  content::WebContents* guest_contents = nullptr;
  {
    const char kWebViewInjectionScriptTemplate[] = R"(
        document.querySelector('#webview-tag-container').innerHTML =
            '<webview style="width: 100px; height: 100px;"></webview>';
        var webview = document.querySelector('webview');
        webview.src = $1;
    )";
    GURL guest_url1(embedded_test_server()->GetURL("foo.com", "/title1.html"));

    content::WebContentsAddedObserver guest_contents_observer;
    ASSERT_TRUE(ExecJs(
        app_contents,
        content::JsReplace(kWebViewInjectionScriptTemplate, guest_url1)));
    guest_contents = guest_contents_observer.GetWebContents();
  }

  // Verify that ScriptInjectionTracker correctly shows that no content scripts
  // got injected just yet.
  content::RenderProcessHost* guest_process =
      guest_contents->GetPrimaryMainFrame()->GetProcess();
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *guest_process, app->id()));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *guest_process, unrelated_extension->id()));

  // Declare content scripts + trigger their injection with another navigation.
  //
  // TODO(lukasza): Ideally the URL pattern would be more restrictive for the
  // content script `matches` below (to enable testing whether the target of
  // navigation URL actually matched the pattern from the `addContentScripts`
  // call).
  {
    const char kContentScriptDeclarationScriptTemplate[] = R"(
        var webview = document.querySelector('webview');
        webview.addContentScripts([{
            name: 'rule',
            matches: ['*://*/*'],
            js: { code: $1 },
            run_at: 'document_start'}]);
        webview.src = $2;
    )";
    const char kContentScript[] = R"(
        chrome.test.sendMessage("Hello from webView content script!");
    )";
    GURL guest_url2(embedded_test_server()->GetURL("bar.com", "/title2.html"));

    ExtensionTestMessageListener app_script_listener(
        "Hello from webView content script!");
    ExtensionTestMessageListener unrelated_extension_script_listener(
        "Hello from extension content script!");
    content::TestNavigationObserver nav_observer(guest_contents);
    content::ExecuteScriptAsync(
        app_contents,
        content::JsReplace(kContentScriptDeclarationScriptTemplate,
                           kContentScript, guest_url2));

    // Wait for the navigation to complete and verify via `listener` that the
    // expected content script has run.
    nav_observer.Wait();
    ASSERT_TRUE(app_script_listener.WaitUntilSatisfied());
    EXPECT_FALSE(unrelated_extension_script_listener.was_satisfied());
  }

  // Verify that ScriptInjectionTracker detected the content script injection
  // from `app` in the bar.com guest process (but not from
  // `unrelated_extension`).
  guest_process = guest_contents->GetPrimaryMainFrame()->GetProcess();
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *guest_process, app->id()));
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *guest_process, unrelated_extension->id()));
}

// Tests that ScriptInjectionTracker detects content scripts injected via
// <webview> (aka GuestView) APIs.  This test covers a scenario where the
// `addContentScripts` API is called in the middle of the test - after
// a matching guest content has already loaded (no content scripts there)
// but before a matching about:blank guest navigation happens (need to detect
// content scripts there).
IN_PROC_BROWSER_TEST_F(ScriptInjectionTrackerAppBrowserTest,
                       WebViewContentScriptForLateAboutBlank) {
  // Load the test app.
  TestExtensionDir dir;
  const char kManifest[] = R"(
      {
        "name": "ScriptInjectionTrackerBrowserTest - App",
        "version": "1.0",
        "manifest_version": 2,
        "permissions": ["*://*/*", "webview"],
        "app": {
          "background": {
            "scripts": ["background_script.js"]
          }
        }
      } )";
  dir.WriteManifest(kManifest);
  const char kBackgroundScript[] = R"(
      chrome.app.runtime.onLaunched.addListener(function() {
        chrome.app.window.create('page.html', {}, function () {});
      });
  )";
  dir.WriteFile(FILE_PATH_LITERAL("background_script.js"), kBackgroundScript);
  const char kPage[] = R"(
      <div id="webview-tag-container"></div>
  )";
  dir.WriteFile(FILE_PATH_LITERAL("page.html"), kPage);

  // Launch the test app and grab its WebContents.
  const Extension* app = LoadAndLaunchApp(dir.UnpackedPath());
  ASSERT_TRUE(app);
  content::WebContents* app_contents = GetFirstAppWindowWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(app_contents));

  // Navigate the <webview> tag and grab the `guest_process`.
  content::WebContents* guest_contents = nullptr;
  {
    const char kWebViewInjectionScriptTemplate[] = R"(
        document.querySelector('#webview-tag-container').innerHTML =
            '<webview style="width: 100px; height: 100px;"></webview>';
        var webview = document.querySelector('webview');
        webview.src = $1;
    )";
    GURL guest_url1(embedded_test_server()->GetURL("foo.com", "/title1.html"));

    content::ExecuteScriptAsync(
        app_contents,
        content::JsReplace(kWebViewInjectionScriptTemplate, guest_url1));
    auto* guest = GetGuestViewManager()->WaitForSingleGuestViewCreated();
    GetGuestViewManager()->WaitUntilAttached(guest);
    guest_contents = guest->web_contents();

    // Wait until the "document_end" timepoint is reached.  (Since this is done
    // before the `addContentScripts` call below, it means that no content
    // scripts will get injected into the initial document.)
    EXPECT_TRUE(WaitForLoadStop(guest_contents));
  }

  // Verify that ScriptInjectionTracker correctly shows that no content scripts
  // got injected just yet.
  raw_ptr<content::RenderProcessHost> guest_process =
      guest_contents->GetPrimaryMainFrame()->GetProcess();
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *guest_process, app->id()));

  // Declare content scripts and wait until they have been loaded (and
  // communicated to the renderer process).
  {
    const char kContentScriptDeclarationScriptTemplate[] = R"(
        var webview = document.querySelector('webview');
        webview.addContentScripts([{
            name: 'rule',
            all_frames: true,
            match_about_blank: true,
            matches: ['*://foo.com/*'],
            js: { code: $1 },
            run_at: 'document_end'}]);
    )";
    const char kContentScript[] = R"(
        chrome.test.sendMessage("Hello from content script!");
    )";
    std::string script = content::JsReplace(
        kContentScriptDeclarationScriptTemplate, kContentScript);

    UserScriptManager* user_script_manager =
        ExtensionSystem::Get(guest_process->GetBrowserContext())
            ->user_script_manager();
    ExtensionUserScriptLoader* user_script_loader =
        user_script_manager->GetUserScriptLoaderForExtension(app->id());
    ContentScriptLoadWaiter content_script_load_waiter(user_script_loader);

    content::ExecuteScriptAsync(app_contents, script);
    content_script_load_waiter.Wait();
  }

  // Create an about:blank subframe where content script should get injected
  // into.
  {
    ExtensionTestMessageListener listener("Hello from content script!");
    content::TestNavigationObserver nav_observer(guest_contents);
    const char kAboutBlankScript[] = R"(
        var f = document.createElement('iframe');
        f.src = 'about:blank';
        document.body.appendChild(f);
    )";
    content::ExecuteScriptAsync(guest_contents, kAboutBlankScript);

    // Wait for the navigation to complete and verify via `listener` that the
    // content script has run.
    nav_observer.Wait();
    ASSERT_TRUE(listener.WaitUntilSatisfied());
  }

  // Verify that ScriptInjectionTracker detected the content script injection.
  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *guest_process, app->id()));
}
#endif  // BUILDFLAG(IS_CHROMEOS)

// Tests that error pages, such as those shown when a frame is blocked via CSP,
// do not get counted as having scripts injected into them.
// Regression test for https://crbug.com/511249430.
IN_PROC_BROWSER_TEST_F(ScriptInjectionTrackerBrowserTest,
                       CSPBlockedFrameDoesNotGrantPrivilege) {
  // Set up ControllableHttpResponse to control the attacker page response.
  std::string attacker_path = "/page.html";
  net::test_server::ControllableHttpResponse attacker_response(
      embedded_test_server(), attacker_path);
  ASSERT_TRUE(embedded_test_server()->Start());

  // Install a test extension that has content scripts matching victim.com.
  TestExtensionDir dir;
  const char kManifestTemplate[] = R"(
      {
        "name": "ScriptInjectionTrackerBrowserTest - CSP Blocked",
        "version": "1.0",
        "manifest_version": 3,
        "content_scripts": [{
          "all_frames": true,
          "run_at": "document_start",
          "matches": ["*://victim.com/*"],
          "js": ["content_script.js"]
        }]
      } )";
  dir.WriteManifest(kManifestTemplate);
  dir.WriteFile(FILE_PATH_LITERAL("content_script.js"),
                "self.didInject = 'injected';");
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  // Navigate to attacker.com with an error subframe to victim.com.
  GURL attacker_url =
      embedded_test_server()->GetURL("attacker.com", "/page.html");
  GURL victim_url = embedded_test_server()->GetURL("victim.com", "/page.html");
  content::RenderFrameHost* child_frame =
      OpenPageWithErrorSubFrame(attacker_response, attacker_url, victim_url);
  ASSERT_TRUE(child_frame);

  // The tracker should NOT think that the attacker process (which hosts the
  // main frame and the error page) has run content scripts from the extension,
  // even though the iframe was targeted to victim.com.
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *child_frame->GetProcess(), extension->id()));

  // Double-check that the script didn't run in the frame.
  EXPECT_EQ(
      "did not inject",
      content::EvalJs(child_frame, "self.didInject || 'did not inject';"));
}

// Tests that error pages, such as those shown when a frame is blocked via CSP,
// do not get counted as having scripts injected into them for after a rescan
// (e.g. due to dynamic script registration).
// Regression test for crbug.com/516433058.
IN_PROC_BROWSER_TEST_F(
    ScriptInjectionTrackerBrowserTest,
    CSPBlockedFrameDoesNotGrantPrivilege_RescanWithDynamicScripts) {
  // Set up ControllableHttpResponse to control the attacker page response.
  std::string attacker_path = "/page.html";
  net::test_server::ControllableHttpResponse attacker_response(
      embedded_test_server(), attacker_path);
  ASSERT_TRUE(embedded_test_server()->Start());

  // Install a test extension that has scripting permission and host
  // permissions.
  TestExtensionDir dir;
  const char kManifestTemplate[] = R"(
      {
        "name": "ScriptInjectionTrackerBrowserTest - CSP Blocked Rescan",
        "version": "1.0",
        "manifest_version": 3,
        "permissions": [ "scripting" ],
        "host_permissions": ["*://victim.com/*"],
        "background": { "service_worker": "worker.js" }
      } )";

  dir.WriteManifest(kManifestTemplate);
  dir.WriteFile(FILE_PATH_LITERAL("worker.js"), "");
  dir.WriteFile(FILE_PATH_LITERAL("content_script.js"),
                "self.didInject = 'injected';");

  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  // Navigate to attacker.com with an error subframe to victim.com.
  GURL attacker_url =
      embedded_test_server()->GetURL("attacker.com", "/page.html");
  GURL victim_url = embedded_test_server()->GetURL("victim.com", "/page.html");
  content::RenderFrameHost* child_frame =
      OpenPageWithErrorSubFrame(attacker_response, attacker_url, victim_url);
  ASSERT_TRUE(child_frame);

  // Now trigger rescan by registering a dynamic script.
  const char kScript[] = R"(
      chrome.scripting.registerContentScripts([{
        id: 'script1',
        matches: ['*://victim.com/*'],
        js: ['content_script.js'],
        runAt: 'document_start'
      }], () => {
        chrome.test.sendScriptResult('registered');
      });
  )";
  base::Value result = BackgroundScriptExecutor::ExecuteScript(
      profile(), extension->id(), kScript,
      BackgroundScriptExecutor::ResultCapture::kSendScriptResult);
  EXPECT_EQ("registered", result.GetString());

  // The tracker should still not think that the attacker process has run
  // content scripts, because the frame is an error document.
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *child_frame->GetProcess(), extension->id()));
}

// Tests that error pages, such as those shown when a frame is blocked via CSP,
// do not get counted as having scripts injected into them during programmatic
// script execution with allFrames: true.
// Regression test for crbug.com/517153117.
IN_PROC_BROWSER_TEST_F(
    ScriptInjectionTrackerBrowserTest,
    CSPBlockedFrameDoesNotGrantPrivilege_ProgrammaticScript) {
  // Set up ControllableHttpResponse to control the attacker page response.
  std::string attacker_path = "/page.html";
  net::test_server::ControllableHttpResponse attacker_response(
      embedded_test_server(), attacker_path);
  ASSERT_TRUE(embedded_test_server()->Start());

  // Install a test extension that has scripting permission and host
  // permissions.
  TestExtensionDir dir;
  const char kManifestTemplate[] = R"(
      {
        "name": "ScriptInjectionTrackerBrowserTest - CSP Blocked Programmatic",
        "version": "1.0",
        "manifest_version": 3,
        "permissions": [ "scripting" ],
        "host_permissions": ["*://victim.com/*"],
        "background": { "service_worker": "worker.js" }
      } )";

  dir.WriteManifest(kManifestTemplate);
  dir.WriteFile(FILE_PATH_LITERAL("worker.js"), "");

  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  // Navigate to attacker.com with an error subframe to victim.com.
  GURL attacker_url =
      embedded_test_server()->GetURL("attacker.com", "/page.html");
  GURL victim_url = embedded_test_server()->GetURL("victim.com", "/page.html");
  content::RenderFrameHost* child_frame =
      OpenPageWithErrorSubFrame(attacker_response, attacker_url, victim_url);
  ASSERT_TRUE(child_frame);

  int tab_id = ExtensionTabUtil::GetTabId(GetActiveWebContents());

  // Execute a programmatic script injection with allFrames: true.
  const char kScript[] = R"(
      chrome.scripting.executeScript({
        target: {tabId: $1, allFrames: true},
        func: () => {}
      }, () => {
        chrome.test.sendScriptResult('executed');
      });
  )";
  std::string script = content::JsReplace(kScript, tab_id);

  base::Value result = BackgroundScriptExecutor::ExecuteScript(
      profile(), extension->id(), script,
      BackgroundScriptExecutor::ResultCapture::kSendScriptResult);
  EXPECT_EQ("executed", result.GetString());

  // The tracker should still not think that the attacker process has run
  // content scripts, because the frame is an error document.
  EXPECT_FALSE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *child_frame->GetProcess(), extension->id()));
}

// Tests that RenderProcessHost destruction while tracing is enabled does not
// crash when tearing down ScriptInjectionTracker's UserData.
IN_PROC_BROWSER_TEST_F(ScriptInjectionTrackerBrowserTest,
                       TracingDuringProcessDestruction) {
  base::RunLoop run_loop;
  ASSERT_TRUE(content::TracingController::GetInstance()->StartTracing(
      base::trace_event::TraceConfig("extensions", ""),
      run_loop.QuitClosure()));
  run_loop.Run();

  ASSERT_TRUE(embedded_test_server()->Start());

  TestExtensionDir dir;
  const char kManifestTemplate[] = R"(
      {
        "name": "ScriptInjectionTrackerBrowserTest - Tracing",
        "version": "1.0",
        "manifest_version": 2,
        "permissions": [ "tabs", "<all_urls>" ],
        "background": {"scripts": ["background_script.js"]}
      } )";
  dir.WriteManifest(kManifestTemplate);
  dir.WriteFile(FILE_PATH_LITERAL("background_script.js"), "");
  const Extension* extension = LoadExtension(dir.UnpackedPath());
  ASSERT_TRUE(extension);

  GURL page_url = embedded_test_server()->GetURL("foo.com", "/title1.html");
  NavigateToURLInNewTab(page_url);
  content::WebContents* web_contents = GetActiveWebContents();

  const char kContentScript[] = R"(
      document.body.innerText = 'content script has run';
  )";
  ExecuteProgrammaticContentScript(web_contents, extension->id(),
                                   kContentScript);

  EXPECT_TRUE(ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
      *web_contents->GetPrimaryMainFrame()->GetProcess(), extension->id()));

  // Close the tab to allow the RenderProcessHost to be destroyed while tracing
  // is enabled.
  content::RenderProcessHostWatcher process_watcher(
      web_contents->GetPrimaryMainFrame()->GetProcess(),
      content::RenderProcessHostWatcher::WATCH_FOR_HOST_DESTRUCTION);
  browser()->tab_strip_model()->CloseSelectedTabs();
  process_watcher.Wait();

  base::RunLoop stop_loop;
  ASSERT_TRUE(content::TracingController::GetInstance()->StopTracing(
      content::TracingController::CreateStringEndpoint(
          base::BindLambdaForTesting(
              [&](std::unique_ptr<std::string>) { stop_loop.Quit(); }))));
  stop_loop.Run();
}

#if BUILDFLAG(ENABLE_GUEST_VIEW)
namespace {

class AllowAllWebViewGuestViewManagerDelegate
    : public ExtensionsGuestViewManagerDelegate {
 public:
  bool IsGuestAvailableToContext(
      const guest_view::GuestViewBase*) const override {
    return true;
  }
};

std::string StorageSendMessageJs(std::string_view message_expr) {
  return base::StrCat(
      {"chrome.storage.local.set({k: 'v'}, () => chrome.test.sendMessage(",
       message_expr, "));"});
}

}  // namespace

// Tests `<webview>` content script tracking in `ScriptInjectionTracker` across
// site-isolated guest processes under InnerWebContents and MPArch GuestViews.
class WebViewScriptInjectionTrackerBrowserTest
    : public ScriptInjectionTrackerBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  static constexpr int kDefaultViewInstanceId = 1;

  WebViewScriptInjectionTrackerBrowserTest() {
    scoped_feature_list_.InitWithFeatureState(features::kGuestViewMPArch,
                                              GetParam());
  }

  static std::string DescribeParams(const testing::TestParamInfo<bool>& info) {
    return info.param ? "MPArch" : "InnerWebContents";
  }

  void SetUpOnMainThread() override {
    ScriptInjectionTrackerBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  void TearDownOnMainThread() override {
    guest_ = nullptr;
    embedder_rfh_ = nullptr;
    extension_ = nullptr;
    ScriptInjectionTrackerBrowserTest::TearDownOnMainThread();
  }

 protected:
  guest_view::TestGuestViewManager* GetGuestViewManager() {
    return factory_.GetOrCreateTestGuestViewManager(
        profile(), std::make_unique<AllowAllWebViewGuestViewManagerDelegate>());
  }

  void SetUpEmbedderAndGuest(bool as_component = false) {
    constexpr char kManifest[] =
        "{"
        R"("name": "WebView ScriptInjectionTracker Test",)"
        R"("version": "1.0", "manifest_version": 2,)"
        R"("key": "MIGfMA0GCSqGSIb3DQEBAQUAA4GNADCBiQKBgQCV9PlZjcTIXfnlB3HXo50)"
        R"(OlM/CnIq0y7jmKfPVyStaWsmFB7NaVnqUXoGb9swBDfVnZ6BrupwnxL76TWEJPo+KQM)"
        R"(J6uz0PPdJWi2jQfZiGiheDiKH5Gv+dVd67qf7ly8QWW0o8qmFpqBZQpksm1hOGbfsup)"
        R"(v9W4c42tMEIicDMLQIDAQAB",)"
        R"("permissions": ["storage", "clipboardRead"],)"
        R"("background": {"page": "embedder.html"})"
        "}";
    dir_.WriteManifest(kManifest);
    dir_.WriteFile(FILE_PATH_LITERAL("embedder.html"),
                   "<!DOCTYPE html><body></body>");
    extension_ = as_component ? LoadExtensionAsComponent(dir_.UnpackedPath())
                              : LoadExtension(dir_.UnpackedPath());
    ASSERT_TRUE(extension_);

    ExtensionHost* host =
        ProcessManager::Get(profile())->GetBackgroundHostForExtension(
            extension_->id());
    ASSERT_TRUE(host);
    if (as_component) {
      ASSERT_TRUE(content::WaitForLoadStop(host->host_contents()));
    }
    embedder_rfh_ = host->host_contents()->GetPrimaryMainFrame();

    base::DictValue create_params;
    create_params.Set(guest_view::kParameterInstanceId, kDefaultViewInstanceId);
    base::test::TestFuture<std::unique_ptr<guest_view::GuestViewBase>> future;
    GetGuestViewManager()->CreateGuestAndTransferOwnership(
        WebViewGuest::Type, embedder_rfh_, nullptr, create_params,
        future.GetCallback());
    guest_ = AttachGuestToNewOuterFrame(future.Take(), kDefaultViewInstanceId,
                                        "about:blank");
    ASSERT_TRUE(guest_);
  }

  GURL Url(std::string_view host, std::string_view path = "/title1.html") {
    return embedded_test_server()->GetURL(host, path);
  }

  bool IsTracked(content::RenderFrameHost* rfh) const {
    return ScriptInjectionTracker::DidProcessRunContentScriptFromExtension(
        *rfh->GetProcess(), extension_->id());
  }

  content::RenderFrameHost* AppendSubframe(
      content::RenderFrameHost* parent,
      std::optional<GURL> wait_url = std::nullopt,
      bool expect_success = true,
      std::string_view custom_js = {}) {
    size_t prior = 0;
    while (content::ChildFrameAt(parent, prior)) {
      ++prior;
    }
    std::optional<content::TestNavigationObserver> nav;
    if (wait_url) {
      nav.emplace(*wait_url);
      nav->set_wait_event(
          content::TestNavigationObserver::WaitEvent::kNavigationFinished);
      nav->WatchWebContents(content::WebContents::FromRenderFrameHost(parent));
    }
    std::string js;
    if (!custom_js.empty()) {
      js = std::string(custom_js);
    } else if (wait_url) {
      js = content::JsReplace(
          "const f = document.createElement('iframe'); f.src = $1;"
          "document.body.appendChild(f);",
          *wait_url);
    } else {
      js = "document.body.appendChild(document.createElement('iframe'));";
    }
    EXPECT_TRUE(content::ExecJs(
        parent,
        base::StrCat(
            {"new Promise(r => { const go = () => { ", js,
             " r(); }; document.body ? go() : "
             "document.addEventListener('DOMContentLoaded', go, {once:true}); "
             "});"}),
        content::EXECUTE_SCRIPT_NO_USER_GESTURE));
    if (nav) {
      nav->Wait();
      EXPECT_EQ(expect_success, nav->last_navigation_succeeded());
    }
    return content::ChildFrameAt(parent, prior);
  }

  WebViewGuest* AttachGuestToNewOuterFrame(
      std::unique_ptr<guest_view::GuestViewBase> owned_guest,
      int view_instance_id,
      std::optional<std::string_view> src = std::nullopt,
      bool wait_until_loaded = true) {
    content::RenderFrameHost* outer_frame = AppendSubframe(embedder_rfh_);
    if (!owned_guest || !outer_frame) {
      return nullptr;
    }
    auto* raw_guest = static_cast<WebViewGuest*>(owned_guest.get());
    base::DictValue attach_params;
    attach_params.Set(guest_view::kParameterInstanceId, view_instance_id);
    if (src) {
      attach_params.Set("src", *src);
    }
    static_cast<guest_view::GuestViewManager*>(GetGuestViewManager())
        ->AttachGuest(embedder_rfh_->GetProcess()->GetID(),
                      outer_frame->GetRoutingID(),
                      raw_guest->guest_instance_id(), attach_params);

    base::RunLoop loop;
    raw_guest->AttachToOuterWebContentsFrame(
        std::move(owned_guest), outer_frame, outer_frame->GetRoutingID(),
        /*is_full_page_plugin=*/false, loop.QuitClosure());
    loop.Run();
    if (wait_until_loaded &&
        !GetGuestViewManager()->WaitUntilAttachedAndLoaded(raw_guest)) {
      return nullptr;
    }
    return raw_guest;
  }

  template <typename FunctionT>
  bool RunWebViewInternalFunction(const std::string& args) {
    auto fn = base::MakeRefCounted<FunctionT>();
    fn->SetName(FunctionT::static_function_name());
    fn->set_extension(extension_.get());
    fn->SetRenderFrameHost(embedder_rfh_);
    fn->set_source_process_id(embedder_rfh_->GetProcess()->GetDeprecatedID());
    fn->set_source_url(embedder_rfh_->GetLastCommittedURL());
    return api_test_utils::RunFunction(fn.get(), args, profile());
  }

  bool AddRule(std::string_view rule_json,
               int view_instance_id = kDefaultViewInstanceId) {
    if (!RunWebViewInternalFunction<WebViewInternalAddContentScriptsFunction>(
            base::StringPrintf("[%d, [%.*s]]", view_instance_id,
                               static_cast<int>(rule_json.size()),
                               rule_json.data()))) {
      return false;
    }
    base::RunLoop loop;
    WebViewContentScriptManager::Get(profile())->SignalOnScriptsUpdated(
        loop.QuitClosure());
    loop.Run();
    return true;
  }

  void NavigateGuest(WebViewGuest* guest, const GURL& url) {
    content::TestFrameNavigationObserver nav(guest->GetGuestMainFrame());
    guest->NavigateGuest(url.spec(), base::NullCallback(),
                         /*force_navigation=*/true);
    nav.Wait();
    EXPECT_TRUE(nav.last_navigation_succeeded());
  }

  void LoadDataWithBaseUrl(WebViewGuest* guest,
                           std::string_view data_url,
                           const GURL& base_url) {
    content::TestFrameNavigationObserver nav(guest->GetGuestMainFrame());
    EXPECT_TRUE(
        RunWebViewInternalFunction<WebViewInternalLoadDataWithBaseUrlFunction>(
            base::StringPrintf(R"([%d, "%.*s", "%s"])",
                               guest->guest_instance_id(),
                               static_cast<int>(data_url.size()),
                               data_url.data(), base_url.spec().c_str())));
    nav.Wait();
    EXPECT_TRUE(nav.last_navigation_succeeded());
  }

  WebViewGuest* OpenAndAttachPopup(const char* open_js,
                                   std::string_view rule_json) {
    const size_t expected_num_guests =
        GetGuestViewManager()->num_guests_created() + 1;
    const int popup_view_instance_id = next_view_instance_id_++;
    EXPECT_TRUE(content::ExecJs(guest_->GetGuestMainFrame(), open_js,
                                content::EXECUTE_SCRIPT_NO_USER_GESTURE));
    GetGuestViewManager()->WaitForNumGuestsCreated(expected_num_guests);
    auto* popup = static_cast<WebViewGuest*>(
        GetGuestViewManager()->GetLastGuestViewCreated());
    EXPECT_TRUE(popup);
    EXPECT_NE(guest_, popup);
    EXPECT_TRUE(AddRule(rule_json, popup_view_instance_id));
    return AttachGuestToNewOuterFrame(
        GetGuestViewManager()->TransferOwnership(popup), popup_view_instance_id,
        /*src=*/std::nullopt, /*wait_until_loaded=*/false);
  }

  TestExtensionDir dir_;
  raw_ptr<const Extension> extension_ = nullptr;
  raw_ptr<content::RenderFrameHost> embedder_rfh_ = nullptr;
  raw_ptr<WebViewGuest> guest_ = nullptr;
  int next_view_instance_id_ = kDefaultViewInstanceId + 1;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  guest_view::TestGuestViewManagerFactory factory_;
};

// Verifies a host-specific rule does not grant content-script privileges to
// cross-site subframes or isolated sandboxed `srcdoc` iframes (including nested
// `data:` -> `about:blank` children inside the sandboxed process).
IN_PROC_BROWSER_TEST_P(WebViewScriptInjectionTrackerBrowserTest,
                       HostSpecificRuleDoesNotMarkCrossSiteSubframe) {
  ASSERT_NO_FATAL_FAILURE(SetUpEmbedderAndGuest());

  ASSERT_TRUE(AddRule(base::StrCat(
      {R"({"name":"foo","matches":["*://foo.com/*"],"all_frames":true,)"
       R"("match_about_blank":true,"js":{"code":")",
       StorageSendMessageJs("'foo_injected'"), R"("}})"})));

  ExtensionTestMessageListener listener("foo_injected");
  NavigateGuest(guest_, Url("foo.com"));
  ASSERT_TRUE(listener.WaitUntilSatisfied());

  content::RenderFrameHost* main_rfh = guest_->GetGuestMainFrame();
  auto check_sinks = [&](content::RenderFrameHost* rfh, bool expected) {
    EXPECT_EQ(expected, IsTracked(rfh));
    EXPECT_EQ(expected, util::CanRendererActOnBehalfOfExtension(
                            extension_->id(), rfh, *rfh->GetProcess(),
                            /*include_user_scripts=*/false));
    EXPECT_EQ(expected, ProcessMap::Get(profile())->CanProcessHostContextType(
                            extension_, *rfh->GetProcess(),
                            mojom::ContextType::kContentScript));
    EXPECT_EQ(expected, content::GetContentClientForTesting()
                            ->browser()
                            ->IsClipboardPasteAllowed(rfh));
  };
  check_sinks(main_rfh, true);

  content::RenderFrameHost* cross_site =
      AppendSubframe(main_rfh, Url("bar.com", "/title2.html"));
  ASSERT_TRUE(cross_site);
  ASSERT_NE(main_rfh->GetProcess(), cross_site->GetProcess());
  check_sinks(cross_site, false);

  content::RenderFrameHost* sandboxed = AppendSubframe(
      main_rfh, GURL("about:srcdoc"), /*expect_success=*/true,
      "const f = document.createElement('iframe'); f.sandbox = 'allow-scripts';"
      "f.srcdoc = '<p>sandboxed</p>'; document.body.appendChild(f);");
  ASSERT_TRUE(sandboxed);
  ASSERT_NE(main_rfh->GetProcess(), sandboxed->GetProcess());
  EXPECT_FALSE(IsTracked(sandboxed));

  // Nested `data:` -> `about:blank` inside the isolated sandboxed process must
  // not self-mark via `precursor`.
  content::RenderFrameHost* data_sub =
      AppendSubframe(sandboxed, GURL("data:text/html,<p>d</p>"));
  ASSERT_TRUE(data_sub);
  content::RenderFrameHost* data_about =
      AppendSubframe(data_sub, GURL("about:blank"));
  ASSERT_TRUE(data_about);
  EXPECT_FALSE(IsTracked(sandboxed));
  EXPECT_FALSE(IsTracked(data_about));
}

// Verifies `all_frames: false` marks only the guest main frame, and dynamic
// `all_frames: true` rule addition marks only matching subframe processes.
IN_PROC_BROWSER_TEST_P(WebViewScriptInjectionTrackerBrowserTest,
                       AllFramesFalseAndDynamicRuleUpdate) {
  ASSERT_NO_FATAL_FAILURE(SetUpEmbedderAndGuest());

  ASSERT_TRUE(
      AddRule(R"({"name":"top_only","matches":["<all_urls>"],)"
              R"("js":{"code":"chrome.test.sendMessage('top_injected');"}})"));

  ExtensionTestMessageListener listener("top_injected");
  NavigateGuest(guest_, Url("foo.com"));
  ASSERT_TRUE(listener.WaitUntilSatisfied());

  content::RenderFrameHost* main_rfh = guest_->GetGuestMainFrame();
  EXPECT_TRUE(IsTracked(main_rfh));

  content::RenderFrameHost* bar =
      AppendSubframe(main_rfh, Url("bar.com", "/title2.html"));
  content::RenderFrameHost* baz =
      AppendSubframe(main_rfh, Url("baz.com", "/title2.html"));
  ASSERT_NE(main_rfh->GetProcess(), bar->GetProcess());
  ASSERT_NE(main_rfh->GetProcess(), baz->GetProcess());
  ASSERT_NE(bar->GetProcess(), baz->GetProcess());
  EXPECT_FALSE(IsTracked(bar));
  EXPECT_FALSE(IsTracked(baz));

  ASSERT_TRUE(AddRule(
      R"({"name":"bar_sub","matches":["*://bar.com/*"],"all_frames":true,)"
      R"("js":{"code":"void 0;"}})"));
  EXPECT_TRUE(IsTracked(bar));
  EXPECT_FALSE(IsTracked(baz));
}

// Verifies CSS-only rules and origin-wide vs. path-specific `exclude_matches`
// (including `about:`/`blob:` children and `history.pushState()`).
IN_PROC_BROWSER_TEST_P(WebViewScriptInjectionTrackerBrowserTest,
                       CssOnlyAndExcludeMatches) {
  ASSERT_NO_FATAL_FAILURE(SetUpEmbedderAndGuest());

  // CSS-only rules do not mark the guest process.
  ASSERT_TRUE(AddRule(
      R"({"name":"css_only","matches":["<all_urls>"],"all_frames":true,)"
      R"("run_at":"document_start","css":{"code":"body { color: red; }"}})"));
  NavigateGuest(guest_, Url("style-only.com"));
  EXPECT_FALSE(IsTracked(guest_->GetGuestMainFrame()));

  // Origin-wide `exclude_matches` keeps `excluded.com` and its `about:blank` /
  // `blob:` children unmarked; path-specific `exclude_matches` still allows
  // `history.pushState()` to run at `document_end` without a renderer kill.
  ASSERT_TRUE(AddRule(base::StrCat(
      {R"({"name":"js_exclude","matches":["<all_urls>"],)"
       R"("exclude_matches":["*://excluded.com/*",)"
       R"("*://pushstate.com/History/*"],)"
       R"("all_frames":true,"match_about_blank":true,"run_at":"document_end",)"
       R"("js":{"code":")",
       StorageSendMessageJs("'ran:' + location.pathname"), R"("}})"})));

  ExtensionTestMessageListener foo_listener("ran:/title1.html");
  NavigateGuest(guest_, Url("foo.com"));
  ASSERT_TRUE(foo_listener.WaitUntilSatisfied());
  content::RenderFrameHost* main_rfh = guest_->GetGuestMainFrame();
  EXPECT_TRUE(IsTracked(main_rfh));

  content::RenderFrameHost* excluded =
      AppendSubframe(main_rfh, Url("excluded.com", "/title2.html"));
  ASSERT_NE(main_rfh->GetProcess(), excluded->GetProcess());
  EXPECT_FALSE(IsTracked(excluded));
  ASSERT_TRUE(AppendSubframe(excluded, GURL("about:blank")));
  const GURL blob_url(
      content::EvalJs(
          excluded,
          "URL.createObjectURL(new Blob(['<p>b</p>'], {type:'text/html'}))")
          .ExtractString());
  ASSERT_TRUE(AppendSubframe(excluded, blob_url));
  EXPECT_FALSE(IsTracked(excluded));

  ExtensionTestMessageListener push_listener("ran:/pushed_url.html");
  NavigateGuest(guest_, Url("pushstate.com", "/History/push_state.html"));
  ASSERT_TRUE(push_listener.WaitUntilSatisfied());
  EXPECT_TRUE(IsTracked(guest_->GetGuestMainFrame()));
}

// Verifies `WillAttachWebViewGuest` marks pre-attached `about:blank` popups
// only when their inherited origin matches.
IN_PROC_BROWSER_TEST_P(WebViewScriptInjectionTrackerBrowserTest,
                       PreAttachAboutBlankPopup) {
  ASSERT_NO_FATAL_FAILURE(SetUpEmbedderAndGuest());

  NavigateGuest(guest_, Url("foo.com"));
  ASSERT_FALSE(IsTracked(guest_->GetGuestMainFrame()));
  ExtensionTestMessageListener popup_listener("popup_injected");
  WebViewGuest* matching_popup = OpenAndAttachPopup(
      "window.open('about:blank');",
      base::StrCat({R"({"name":"popup","matches":["*://foo.com/*"],)"
                    R"("all_frames":true,"match_about_blank":true,)"
                    R"("js":{"code":")",
                    StorageSendMessageJs("'popup_injected'"), R"("}})"}));
  ASSERT_TRUE(matching_popup);
  EXPECT_TRUE(IsTracked(matching_popup->GetGuestMainFrame()));
  ASSERT_TRUE(
      AppendSubframe(matching_popup->GetGuestMainFrame(), GURL("about:blank")));
  ASSERT_TRUE(popup_listener.WaitUntilSatisfied());

  NavigateGuest(guest_, Url("unmatched.com"));
  WebViewGuest* unmatched_popup =
      OpenAndAttachPopup("window.open('', '');",
                         R"({"name":"unmatched","matches":["*://foo.com/*"],)"
                         R"("js":{"code":"void 0;"}})");
  ASSERT_TRUE(unmatched_popup);
  EXPECT_FALSE(IsTracked(unmatched_popup->GetGuestMainFrame()));
}

// Verifies sandboxed opaque-origin popups (`match_about_blank: true` opener
// climb) and `webview.loadDataWithBaseUrl()` (`document_start` and dynamic
// rescan).
IN_PROC_BROWSER_TEST_P(WebViewScriptInjectionTrackerBrowserTest,
                       SandboxedPopupAndLoadDataWithBaseUrl) {
  ASSERT_NO_FATAL_FAILURE(SetUpEmbedderAndGuest());

  // Sandboxed `foo.com` opener -> `about:blank` popup with
  // `match_about_blank: true` marks popup process and runs JS cleanly.
  NavigateGuest(guest_, Url("foo.com",
                            "/set-header?Content-Security-Policy: sandbox "
                            "allow-scripts allow-popups"));
  ASSERT_TRUE(guest_->GetGuestMainFrame()->GetLastCommittedOrigin().opaque());
  ASSERT_FALSE(IsTracked(guest_->GetGuestMainFrame()));

  ExtensionTestMessageListener sb_popup_listener("sb_popup");
  WebViewGuest* sb_popup = OpenAndAttachPopup(
      "window.open('about:blank');",
      base::StrCat({R"({"name":"sb_popup","matches":["*://foo.com/*"],)"
                    R"("all_frames":true,"match_about_blank":true,)"
                    R"("js":{"code":")",
                    StorageSendMessageJs("'sb_popup'"), R"("}})"}));
  ASSERT_TRUE(sb_popup);
  ASSERT_TRUE(sb_popup->GetGuestMainFrame()->GetLastCommittedOrigin().opaque());
  EXPECT_TRUE(IsTracked(sb_popup->GetGuestMainFrame()));
  ASSERT_TRUE(
      AppendSubframe(sb_popup->GetGuestMainFrame(), GURL("about:blank")));
  ASSERT_TRUE(sb_popup_listener.WaitUntilSatisfied());

  if (GetParam()) {
    // `loadDataWithBaseUrl` is not supported under MPArch GuestViews
    // (https://crbug.com/40202416).
    return;
  }

  // `loadDataWithBaseUrl`: unmatched base stays unmarked, dynamic rescan marks
  // it, and matched base runs at `document_start`.
  constexpr char kDataUrl[] = "data:text/html,<body>data</body>";
  ASSERT_TRUE(AddRule(base::StrCat(
      {R"({"name":"base_rule","matches":["*://matched-base.com/*"],)"
       R"("run_at":"document_start","js":{"code":")",
       StorageSendMessageJs("'base:' + location.href"), R"("}})"})));

  LoadDataWithBaseUrl(guest_, kDataUrl, Url("unmatched-base.com", "/"));
  EXPECT_FALSE(IsTracked(guest_->GetGuestMainFrame()));

  ASSERT_TRUE(
      AddRule(R"({"name":"rescan_base","matches":["*://unmatched-base.com/*"],)"
              R"("js":{"code":"void 0;"}})"));
  EXPECT_TRUE(IsTracked(guest_->GetGuestMainFrame()));

  GURL matched_base = Url("matched-base.com", "/");
  ExtensionTestMessageListener base_listener("base:" + matched_base.spec());
  LoadDataWithBaseUrl(guest_, kDataUrl, matched_base);
  ASSERT_TRUE(base_listener.WaitUntilSatisfied());
  EXPECT_TRUE(IsTracked(guest_->GetGuestMainFrame()));
}

// Verifies a CSP-blocked error subframe matching a `match_about_blank: true`
// rule (and an initial empty child iframe beneath it) does not mark the error
// process on initial load or dynamic rescan.
IN_PROC_BROWSER_TEST_P(WebViewScriptInjectionTrackerBrowserTest,
                       ErrorSubframeDoesNotGrantPrivilege) {
  ASSERT_NO_FATAL_FAILURE(SetUpEmbedderAndGuest());

  ASSERT_TRUE(
      AddRule(R"({"name":"foo","matches":["*://foo.com/*"],"all_frames":true,)"
              R"("match_about_blank":true,"run_at":"document_start",)"
              R"("js":{"code":"void 0;"}})"));

  NavigateGuest(guest_,
                Url("other.com",
                    "/set-header?Content-Security-Policy: frame-src 'none'"));
  GURL blocked_url = Url("foo.com");
  content::RenderFrameHost* error_sub = AppendSubframe(
      guest_->GetGuestMainFrame(), blocked_url, /*expect_success=*/false);
  ASSERT_TRUE(error_sub);
  ASSERT_TRUE(error_sub->IsErrorDocument());
  ASSERT_EQ(blocked_url, error_sub->GetLastCommittedURL());
  EXPECT_FALSE(IsTracked(error_sub));

  ASSERT_TRUE(AppendSubframe(error_sub));
  ASSERT_TRUE(AddRule(
      R"({"name":"foo_rescan","matches":["*://foo.com/*"],"all_frames":true,)"
      R"("match_about_blank":true,"js":{"code":"void 0;"}})"));
  EXPECT_FALSE(IsTracked(error_sub));
}

// Verifies component-extension (`URLPattern::SCHEME_ALL`) handling for
// `<all_urls>` with `exclude_matches: ["<all_urls>"]` and origin excludes.
IN_PROC_BROWSER_TEST_P(WebViewScriptInjectionTrackerBrowserTest,
                       ComponentExtensionSchemeAllAndAboutExclude) {
  ASSERT_NO_FATAL_FAILURE(SetUpEmbedderAndGuest(/*as_component=*/true));

  ASSERT_TRUE(AddRule(R"({"name":"scheme_all","matches":["<all_urls>"],)"
                      R"("exclude_matches":["<all_urls>"],"all_frames":true,)"
                      R"("js":{"code":"void 0;"}})"));
  NavigateGuest(guest_, Url("foo.com"));
  EXPECT_FALSE(IsTracked(guest_->GetGuestMainFrame()));

  ASSERT_TRUE(AddRule(base::StrCat(
      {R"({"name":"scheme_all","matches":["<all_urls>"],)"
       R"("exclude_matches":["*://excluded.com/*"],"all_frames":true,)"
       R"("run_at":"document_start","js":{"code":")",
       StorageSendMessageJs("'comp_about'"), R"("}})"})));
  NavigateGuest(guest_, Url("excluded.com"));
  EXPECT_TRUE(IsTracked(guest_->GetGuestMainFrame()));

  ExtensionTestMessageListener about_listener("comp_about");
  ASSERT_TRUE(AppendSubframe(guest_->GetGuestMainFrame()));
  ASSERT_TRUE(about_listener.WaitUntilSatisfied());
}

// Verifies origin-granularity `include_globs` and `exclude_globs` matching
// (including path-specific `exclude_globs` with `history.pushState()`).
IN_PROC_BROWSER_TEST_P(WebViewScriptInjectionTrackerBrowserTest,
                       IncludeAndExcludeGlobs) {
  ASSERT_NO_FATAL_FAILURE(SetUpEmbedderAndGuest());

  ASSERT_TRUE(AddRule(base::StrCat(
      {R"({"name":"inc_glob","matches":["<all_urls>"],"include_globs":[")",
       Url("foo.com", "/*").spec(), R"("],"all_frames":true,"js":{"code":")",
       StorageSendMessageJs("'glob_inc'"), R"("}})"})));

  ExtensionTestMessageListener inc_listener("glob_inc");
  NavigateGuest(guest_, Url("foo.com"));
  ASSERT_TRUE(inc_listener.WaitUntilSatisfied());
  content::RenderFrameHost* main_rfh = guest_->GetGuestMainFrame();
  EXPECT_TRUE(IsTracked(main_rfh));

  content::RenderFrameHost* cross_site =
      AppendSubframe(main_rfh, Url("bar.com", "/title2.html"));
  ASSERT_TRUE(cross_site);
  ASSERT_NE(main_rfh->GetProcess(), cross_site->GetProcess());
  EXPECT_FALSE(IsTracked(cross_site));

  ASSERT_TRUE(AddRule(base::StrCat(
      {R"({"name":"inc_glob","matches":["<all_urls>"],"exclude_globs":[")",
       Url("excluded.com", "/*").spec(), R"(",")",
       Url("pushstate.com", "/History/*").spec(),
       R"("],"all_frames":true,"run_at":"document_end","js":{"code":")",
       StorageSendMessageJs("'glob_exc:' + location.pathname"), R"("}})"})));

  content::RenderFrameHost* excluded =
      AppendSubframe(main_rfh, Url("excluded.com", "/title2.html"));
  ASSERT_TRUE(excluded);
  ASSERT_NE(main_rfh->GetProcess(), excluded->GetProcess());
  EXPECT_FALSE(IsTracked(excluded));

  ExtensionTestMessageListener push_listener("glob_exc:/pushed_url.html");
  NavigateGuest(guest_, Url("pushstate.com", "/History/push_state.html"));
  ASSERT_TRUE(push_listener.WaitUntilSatisfied());
  EXPECT_TRUE(IsTracked(guest_->GetGuestMainFrame()));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    WebViewScriptInjectionTrackerBrowserTest,
    testing::Bool(),
    WebViewScriptInjectionTrackerBrowserTest::DescribeParams);
#endif  // BUILDFLAG(ENABLE_GUEST_VIEW)

}  // namespace extensions
