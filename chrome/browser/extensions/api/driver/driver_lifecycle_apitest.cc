// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/json/string_escape.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/simple_test_tick_clock.h"
#include "base/test/values_test_util.h"
#include "base/unguessable_token.h"
#include "base/values.h"
#include "chrome/browser/extensions/api/driver/driver_api_test_base.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "components/bidi_mapper/features.h"
#include "components/javascript_dialogs/tab_modal_dialog_manager.h"
#include "components/policy/core/browser/developer_tools_availability.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/service_worker_context.h"
#include "content/public/browser/service_worker_external_request_timeout_type.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/result_codes.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/no_renderer_crashes_assertion.h"
#include "content/public/test/service_worker_test_helpers.h"
#include "extensions/browser/activity.h"
#include "extensions/browser/api/messaging/channel_endpoint.h"
#include "extensions/browser/api/messaging/message_service.h"
#include "extensions/browser/browsertest_util.h"
#include "extensions/browser/process_manager.h"
#include "extensions/browser/service_worker/service_worker_test_utils.h"
#include "extensions/common/api/messaging/port_context.h"
#include "extensions/common/api/messaging/port_id.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/mojom/message_port.mojom.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace extensions {

namespace {

// The `runtime.lastError.message` when the mapper closes unexpectedly.
constexpr char kConnectionLostError[] =
    "WebDriver BiDi connection closed unexpectedly.";

// The same as `DriverApiTestBase::kDriverManifest`, with a page that a web page
// can show in a frame.
constexpr char kEmbeddableDriverManifest[] =
    R"({
         "name": "chrome.driver test",
         "version": "0.1",
         "manifest_version": 3,
         "background": {"service_worker": "script.js"},
         "permissions": ["driver"],
         "web_accessible_resources": [
           {"resources": ["page.html"], "matches": ["<all_urls>"]}
         ]
       })";

[[nodiscard]] bool ExitProcessNow(content::RenderProcessHost* process) {
  return process->FastShutdownIfPossible(
      /*page_count=*/0, /*skip_unload_handlers=*/true, /*ignore_workers=*/true,
      /*ignore_keep_alive=*/true, /*ignore_pending_reuse=*/true);
}

base::DictValue SendFrameCommand(content::RenderFrameHost* frame,
                                 int index,
                                 std::string_view send_expression) {
  EXPECT_EQ(content::EvalJs(frame, send_expression), "sent");
  return base::test::ParseJsonDict(
      content::EvalJs(
          frame, base::StrCat({"takeNext(", base::NumberToString(index), ")"}))
          .ExtractString());
}

// Creates a restricted session from `frame` and grants rootless
// `browsingContext.getTree` (using command IDs 1 and 2).
bool CreateFrameSession(content::RenderFrameHost* frame, int index) {
  const std::string index_str = base::NumberToString(index);
  // Request a restricted session because `BidiMapperHost` runs in restricted
  // mode.
  const base::DictValue session = SendFrameCommand(
      frame, index,
      base::StrCat(
          {"sendMessage(", index_str,
           R"(, {"id":1,"method":"session.new","params":{"capabilities":{"alwaysMatch":{"goog:sessionType":"restricted"}}}}))"}));
  if (session.FindStr("type") != "success") {
    return false;
  }
  // Restricted sessions start with an empty ACL.
  const base::DictValue grant = SendFrameCommand(
      frame, index,
      base::StrCat(
          {"sendMessage(", index_str,
           R"(, {"id":2,"method":"goog:session.requestAccess","params":{"grants":[{"commands":["browsingContext.getTree"],"events":[]}]}}))"}));
  return grant.FindStr("type") == "success";
}

// The browser closes a connection whose remote end stops unexpectedly and sets
// runtime.lastError on port.onDisconnect.
IN_PROC_BROWSER_TEST_F(DriverApiTest, ServerCloses) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);
  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  ASSERT_TRUE(Succeeded(SendCommand(*extension, 0, "session.status")));
  ASSERT_EQ(GetConnectionCount(), 1u);
  ASSERT_EQ(GetMapperCount(), 1u);

  content::DevToolsAgentHost::DetachAllClients();
  EXPECT_EQ(TakeNext(*extension, 0),
            base::StrCat({"disconnected:", kConnectionLostError}));
  EXPECT_TRUE(WaitForConnectionCount(0));

  EXPECT_EQ(Send(*extension, 0, Command(1, "session.status")),
            kDisconnectedPortError);
  EXPECT_EQ(Evaluate(*extension, "closeConnection(0)"), "closed");
}

// The same when the mapper process crashes.
IN_PROC_BROWSER_TEST_F(DriverApiTest, MapperCrashed) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);
  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  ASSERT_TRUE(Succeeded(SendCommand(*extension, 0, "session.status")));
  ASSERT_EQ(GetConnectionCount(), 1u);

  const std::vector<content::WebContents*> mappers = GetPages(GURL(kMapperUrl));
  ASSERT_EQ(mappers.size(), 1u);
  content::RenderProcessHost* process =
      mappers[0]->GetPrimaryMainFrame()->GetProcess();
  content::ScopedAllowRendererCrashes allow_renderer_crashes(process);
  content::RenderProcessHostWatcher watcher(
      process, content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
  process->Shutdown(content::RESULT_CODE_KILLED);
  watcher.Wait();

  EXPECT_EQ(TakeNext(*extension, 0),
            base::StrCat({"disconnected:", kConnectionLostError}));
  EXPECT_TRUE(WaitForConnectionCount(0));
  EXPECT_EQ(Send(*extension, 0, Command(1, "session.status")),
            kDisconnectedPortError);
}

// A connection ends when the service worker that opened it stops.
IN_PROC_BROWSER_TEST_F(DriverApiTest, WorkerStopped) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);
  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");

  content::WebContents* tab = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(tab, extension->GetResourceURL("page.html")));
  ASSERT_EQ(content::EvalJs(tab, "openAndListen()"), "connected");
  ASSERT_TRUE(WaitForConnectionCount(2));

  browsertest_util::StopServiceWorkerForExtensionGlobalScope(profile(),
                                                             extension->id());
  EXPECT_TRUE(WaitForConnectionCount(1));

  // The document's connection still works.
  EXPECT_EQ(content::EvalJs(
                tab, SendMessageExpression(0, Command(1, "session.status"))),
            "sent");
  base::DictValue response = base::test::ParseJsonDict(
      content::EvalJs(tab, "takeNext(0)").ExtractString());
  EXPECT_EQ(response.FindInt("id"), 1) << response;

  // The worker restarts with no ports and can open a new connection.
  ASSERT_TRUE(WakeUpServiceWorker(*extension, *profile()));
  EXPECT_EQ(Evaluate(*extension, "String(ports.length)"), "0");
  EXPECT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  EXPECT_TRUE(WaitForConnectionCount(2));
}

// A connection ends when its document navigates cross-document, but survives a
// same-document fragment navigation.
IN_PROC_BROWSER_TEST_F(DriverApiTest, DocumentNavigated) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);
  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");

  content::WebContents* tab = GetActiveWebContents();
  const GURL page_url = extension->GetResourceURL("page.html");
  ASSERT_TRUE(NavigateToURL(tab, page_url));
  ASSERT_EQ(content::EvalJs(tab, "openAndListen()"), "connected");
  ASSERT_TRUE(WaitForConnectionCount(2));

  ASSERT_TRUE(NavigateToURL(tab, GURL(page_url.spec() + "#fragment")));
  EXPECT_EQ(content::EvalJs(
                tab, SendMessageExpression(0, Command(1, "session.status"))),
            "sent");
  base::DictValue response = base::test::ParseJsonDict(
      content::EvalJs(tab, "takeNext(0)").ExtractString());
  EXPECT_EQ(response.FindInt("id"), 1) << response;
  EXPECT_EQ(GetConnectionCount(), 2u);

  ASSERT_TRUE(NavigateToURL(tab, GURL(url::kAboutBlankURL)));
  EXPECT_TRUE(WaitForConnectionCount(1));

  EXPECT_TRUE(Succeeded(SendCommand(*extension, 0, "session.status")));
}

// A connection ends when its document's tab is closed.
IN_PROC_BROWSER_TEST_F(DriverApiTest, DocumentClosed) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);
  content::RenderFrameHost* frame =
      NavigateToURLInNewTab(extension->GetResourceURL("page.html"));
  ASSERT_TRUE(frame);
  ASSERT_EQ(content::EvalJs(frame, "openAndListen()"), "connected");
  ASSERT_EQ(content::EvalJs(frame, "openAndListen()"), "connected");
  ASSERT_TRUE(Succeeded(SendFrameCommand(
      frame, 0, SendMessageExpression(0, Command(1, "session.status")))));
  ASSERT_TRUE(Succeeded(SendFrameCommand(
      frame, 1, SendMessageExpression(1, Command(1, "session.status")))));
  ASSERT_EQ(GetConnectionCount(), 2u);
  ASSERT_EQ(GetMapperCount(), 2u);

  CloseTabForWebContents(content::WebContents::FromRenderFrameHost(frame));
  EXPECT_TRUE(WaitForConnectionCount(0));
}

// A connection ends when its document's renderer crashes.
IN_PROC_BROWSER_TEST_F(DriverApiTest, DocumentCrashed) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);
  content::WebContents* tab = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(tab, extension->GetResourceURL("page.html")));
  ASSERT_EQ(content::EvalJs(tab, "openAndListen()"), "connected");
  ASSERT_TRUE(Succeeded(SendFrameCommand(
      tab->GetPrimaryMainFrame(), 0,
      SendMessageExpression(0, Command(1, "session.status")))));
  ASSERT_EQ(GetConnectionCount(), 1u);
  ASSERT_EQ(GetMapperCount(), 1u);

  content::CrashTab(tab);
  EXPECT_TRUE(WaitForConnectionCount(0));
}

// A frame of an extension inside a web page can connect and ends with its
// document.
IN_PROC_BROWSER_TEST_F(DriverApiTest, FrameInWebPage) {
  ASSERT_TRUE(StartEmbeddedTestServer());
  const Extension* extension = LoadTestExtension(kEmbeddableDriverManifest);
  ASSERT_TRUE(extension);
  const GURL frame_url = extension->GetResourceURL("page.html");

  content::WebContents* tab = GetActiveWebContents();
  ASSERT_TRUE(
      NavigateToURL(tab, embedded_test_server()->GetURL("/title1.html")));
  content::RenderFrameHost* frame = AddFrame(tab, frame_url);
  ASSERT_TRUE(frame);
  ASSERT_EQ(content::EvalJs(frame, "openAndListen()"), "connected");
  EXPECT_EQ(content::EvalJs(
                frame, SendMessageExpression(0, Command(1, "session.status"))),
            "sent");
  base::DictValue response = base::test::ParseJsonDict(
      content::EvalJs(frame, "takeNext(0)").ExtractString());
  EXPECT_EQ(response.FindInt("id"), 1) << response;

  ASSERT_TRUE(
      content::ExecJs(tab, "document.querySelector('iframe').remove()"));
  EXPECT_TRUE(WaitForConnectionCount(0));

  frame = AddFrame(tab, frame_url);
  ASSERT_TRUE(frame);
  ASSERT_EQ(content::EvalJs(frame, "openAndListen()"), "connected");
  ASSERT_TRUE(WaitForConnectionCount(1));
  ASSERT_TRUE(
      NavigateToURL(tab, embedded_test_server()->GetURL("/title2.html")));
  EXPECT_TRUE(WaitForConnectionCount(0));
}

// The connections of an extension end synchronously when the extension is
// unloaded, including a connection opened from an embedded extension iframe in
// a web page (which is not closed by `ExtensionBrowserWindowHelper` and is not
// observed via `ProcessManagerObserver` by `ExtensionMessagePort`).
IN_PROC_BROWSER_TEST_F(DriverApiTest, ExtensionUnloaded) {
  ASSERT_TRUE(StartEmbeddedTestServer());
  const Extension* extension = LoadTestExtension(kEmbeddableDriverManifest);
  ASSERT_TRUE(extension);
  const Extension* other_extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(other_extension);

  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  content::WebContents* web_tab = GetActiveWebContents();
  ASSERT_TRUE(
      NavigateToURL(web_tab, embedded_test_server()->GetURL("/title1.html")));
  content::RenderFrameHost* iframe =
      AddFrame(web_tab, extension->GetResourceURL("page.html"));
  ASSERT_TRUE(iframe);
  content::RenderFrameHostWrapper iframe_wrapper(iframe);
  ASSERT_EQ(content::EvalJs(iframe, "openAndListen()"), "connected");
  content::RenderFrameHost* tab_frame =
      NavigateToURLInNewTab(extension->GetResourceURL("page.html"));
  ASSERT_TRUE(tab_frame);
  ASSERT_EQ(content::EvalJs(tab_frame, "openAndListen()"), "connected");
  ASSERT_EQ(Evaluate(*other_extension, "openAndListen()"), "connected");
  ASSERT_TRUE(WaitForConnectionCount(4));

  DisableExtension(extension->id());
  EXPECT_FALSE(iframe_wrapper.IsDestroyed());
  EXPECT_TRUE(iframe_wrapper->IsRenderFrameLive());
  EXPECT_EQ(GetConnectionCount(), 1u);
  EXPECT_EQ(GetMapperCount(), 1u);

  EXPECT_TRUE(Succeeded(SendCommand(*other_extension, 0, "session.status")));
}

// Connections that are still starting end synchronously when their extension is
// unloaded (including from a surviving embedded extension iframe), without
// affecting other extensions.
IN_PROC_BROWSER_TEST_F(DriverApiTest, ExtensionUnloadedWhileConnecting) {
  ASSERT_TRUE(StartEmbeddedTestServer());
  const Extension* extension = LoadTestExtension(kEmbeddableDriverManifest);
  ASSERT_TRUE(extension);
  const Extension* other_extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(other_extension);

  ASSERT_EQ(Evaluate(*other_extension, "openAndListen()"), "connected");
  ASSERT_TRUE(WaitForConnectionCount(1));

  content::WebContents* web_tab = GetActiveWebContents();
  ASSERT_TRUE(
      NavigateToURL(web_tab, embedded_test_server()->GetURL("/title1.html")));
  content::RenderFrameHost* iframe =
      AddFrame(web_tab, extension->GetResourceURL("page.html"));
  ASSERT_TRUE(iframe);
  content::RenderFrameHostWrapper iframe_wrapper(iframe);

  ScopedMapperNavigationBlocker blocker;
  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  ASSERT_EQ(content::EvalJs(iframe, "openAndListen()"), "connected");
  ASSERT_TRUE(WaitForPendingConnectionCount(3));
  ASSERT_EQ(GetMapperCount(), 1u);

  DisableExtension(extension->id());
  EXPECT_FALSE(iframe_wrapper.IsDestroyed());
  EXPECT_TRUE(iframe_wrapper->IsRenderFrameLive());
  EXPECT_EQ(GetConnectionCount(), 1u);
  EXPECT_EQ(GetMapperCount(), 1u);
  EXPECT_TRUE(Succeeded(SendCommand(*other_extension, 0, "session.status")));
}

// A connection that is still starting ends cleanly when its worker exits.
IN_PROC_BROWSER_TEST_F(DriverApiTest, WorkerGoneWhileConnecting) {
  service_worker_test_utils::TestServiceWorkerContextObserver
      activation_observer(profile());
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);
  const int64_t version_id = activation_observer.WaitForWorkerActivated();

  service_worker_test_utils::TestServiceWorkerContextObserver stop_observer(
      profile(), extension->id());
  stop_observer.SetRunningId(version_id);
  {
    ScopedMapperNavigationBlocker blocker;
    ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
    ASSERT_TRUE(WaitForPendingConnectionCount(1));
    ASSERT_EQ(GetMapperCount(), 0u);

    content::RenderProcessHost* process = GetWorkerProcess(*extension);
    ASSERT_TRUE(process);
    ASSERT_TRUE(ExitProcessNow(process));
    EXPECT_TRUE(WaitForConnectionCount(0));
  }

  ASSERT_EQ(stop_observer.WaitForWorkerStopped(), version_id);

  ASSERT_TRUE(WakeUpServiceWorker(*extension, *profile()));
  EXPECT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  EXPECT_TRUE(WaitForConnectionCount(1));
}

// A connection that is still starting ends cleanly when its document closes.
IN_PROC_BROWSER_TEST_F(DriverApiTest, DocumentClosedWhileConnecting) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);
  content::RenderFrameHost* frame =
      NavigateToURLInNewTab(extension->GetResourceURL("page.html"));
  ASSERT_TRUE(frame);
  ScopedMapperNavigationBlocker blocker;
  ASSERT_EQ(content::EvalJs(frame, "openAndListen()"), "connected");
  ASSERT_TRUE(WaitForPendingConnectionCount(1));
  ASSERT_EQ(GetMapperCount(), 0u);

  CloseTabForWebContents(content::WebContents::FromRenderFrameHost(frame));
  EXPECT_TRUE(WaitForConnectionCount(0));
}

// The remote end stops just as the owning renderer process exits.
IN_PROC_BROWSER_TEST_F(DriverApiTest, ServerClosesAsProcessExits) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);
  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");

  content::WebContents* tab = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(tab, extension->GetResourceURL("page.html")));
  ASSERT_EQ(content::EvalJs(tab, "openAndListen()"), "connected");
  ASSERT_TRUE(Succeeded(SendCommand(*extension, 0, "session.status")));
  ASSERT_TRUE(Succeeded(SendFrameCommand(
      tab->GetPrimaryMainFrame(), 0,
      SendMessageExpression(0, Command(1, "session.status")))));
  ASSERT_EQ(GetConnectionCount(), 2u);
  ASSERT_EQ(GetMapperCount(), 2u);
  content::RenderProcessHost* process = GetWorkerProcess(*extension);
  ASSERT_TRUE(process);
  ASSERT_EQ(process, tab->GetPrimaryMainFrame()->GetProcess());

  content::DevToolsAgentHost::DetachAllClients();
  ASSERT_TRUE(ExitProcessNow(process));
  EXPECT_TRUE(WaitForConnectionCount(0));
}

// The remote end stops just as the owning document's tab closes.
IN_PROC_BROWSER_TEST_F(DriverApiTest, ServerClosesAsDocumentCloses) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);
  content::RenderFrameHost* frame =
      NavigateToURLInNewTab(extension->GetResourceURL("page.html"));
  ASSERT_TRUE(frame);
  ASSERT_EQ(content::EvalJs(frame, "openAndListen()"), "connected");
  ASSERT_TRUE(Succeeded(SendFrameCommand(
      frame, 0, SendMessageExpression(0, Command(1, "session.status")))));
  ASSERT_EQ(GetConnectionCount(), 1u);
  ASSERT_EQ(GetMapperCount(), 1u);

  content::DevToolsAgentHost::DetachAllClients();
  CloseTabForWebContents(content::WebContents::FromRenderFrameHost(frame));
  EXPECT_TRUE(WaitForConnectionCount(0));
}

// Closing an extension tab that holds an active BiDi session synchronously
// detaches all auto-attached child CDP sessions and destroys the mapper
// WebContents inside WebContentsObserver::RenderFrameDeleted().
IN_PROC_BROWSER_TEST_F(DriverApiTest, DocumentClosedWithActiveSession) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);
  content::RenderFrameHost* frame =
      NavigateToURLInNewTab(extension->GetResourceURL("page.html"));
  ASSERT_TRUE(frame);
  ASSERT_EQ(content::EvalJs(frame, "openAndListen()"), "connected");
  ASSERT_TRUE(CreateFrameSession(frame, 0));
  ASSERT_TRUE(Succeeded(SendFrameCommand(
      frame, 0,
      SendMessageExpression(0, Command(3, "browsingContext.getTree")))));
  ASSERT_EQ(GetConnectionCount(), 1u);
  ASSERT_EQ(GetMapperCount(), 1u);

  CloseTabForWebContents(content::WebContents::FromRenderFrameHost(frame));
  EXPECT_EQ(GetConnectionCount(), 0u);
  EXPECT_EQ(GetMapperCount(), 0u);
}

// Navigating an extension tab cross-document while it holds an active BiDi
// session tears down child CDP sessions and the mapper WebContents cleanly.
IN_PROC_BROWSER_TEST_F(DriverApiTest, DocumentNavigatedWithActiveSession) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);
  content::WebContents* tab = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(tab, extension->GetResourceURL("page.html")));
  content::RenderFrameHost* frame = tab->GetPrimaryMainFrame();
  ASSERT_EQ(content::EvalJs(frame, "openAndListen()"), "connected");
  ASSERT_TRUE(CreateFrameSession(frame, 0));
  ASSERT_TRUE(Succeeded(SendFrameCommand(
      frame, 0,
      SendMessageExpression(0, Command(3, "browsingContext.getTree")))));
  ASSERT_EQ(GetConnectionCount(), 1u);
  ASSERT_EQ(GetMapperCount(), 1u);

  ASSERT_TRUE(NavigateToURL(tab, GURL(url::kAboutBlankURL)));
  EXPECT_TRUE(WaitForConnectionCount(0));
  EXPECT_EQ(GetMapperCount(), 0u);
}

// Stopping a service worker that holds an active BiDi session synchronously
// tears down its connection inside OnStoppedTrackingServiceWorkerInstance()
// without disturbing another active session in the same extension's tab.
IN_PROC_BROWSER_TEST_F(DriverApiTest, WorkerStoppedWithActiveSession) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);
  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  ASSERT_TRUE(CreateSession(*extension, 0));
  ASSERT_TRUE(Succeeded(SendCommand(*extension, 0, "browsingContext.getTree")));

  content::WebContents* tab = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(tab, extension->GetResourceURL("page.html")));
  content::RenderFrameHost* frame = tab->GetPrimaryMainFrame();
  ASSERT_EQ(content::EvalJs(frame, "openAndListen()"), "connected");
  ASSERT_TRUE(CreateFrameSession(frame, 0));
  ASSERT_TRUE(Succeeded(SendFrameCommand(
      frame, 0,
      SendMessageExpression(0, Command(3, "browsingContext.getTree")))));
  ASSERT_EQ(GetConnectionCount(), 2u);
  ASSERT_EQ(GetMapperCount(), 2u);

  browsertest_util::StopServiceWorkerForExtensionGlobalScope(profile(),
                                                             extension->id());
  EXPECT_TRUE(WaitForConnectionCount(1));
  EXPECT_EQ(GetMapperCount(), 1u);

  EXPECT_TRUE(Succeeded(SendFrameCommand(
      frame, 0,
      SendMessageExpression(0, Command(4, "browsingContext.getTree")))));
}

// Unloading an extension with active BiDi sessions synchronously tears down
// its service worker, tab, and surviving embedded-iframe sessions inside
// `OnExtensionUnloaded()` without affecting another extension's active session.
IN_PROC_BROWSER_TEST_F(DriverApiTest, ExtensionUnloadedWithActiveSession) {
  ASSERT_TRUE(StartEmbeddedTestServer());
  const Extension* extension = LoadTestExtension(kEmbeddableDriverManifest);
  ASSERT_TRUE(extension);
  const Extension* other_extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(other_extension);

  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  ASSERT_TRUE(CreateSession(*extension, 0));
  ASSERT_TRUE(Succeeded(SendCommand(*extension, 0, "browsingContext.getTree")));

  content::WebContents* web_tab = GetActiveWebContents();
  ASSERT_TRUE(
      NavigateToURL(web_tab, embedded_test_server()->GetURL("/title1.html")));
  content::RenderFrameHost* iframe =
      AddFrame(web_tab, extension->GetResourceURL("page.html"));
  ASSERT_TRUE(iframe);
  content::RenderFrameHostWrapper iframe_wrapper(iframe);
  ASSERT_EQ(content::EvalJs(iframe, "openAndListen()"), "connected");
  ASSERT_TRUE(CreateFrameSession(iframe, 0));
  ASSERT_TRUE(Succeeded(SendFrameCommand(
      iframe, 0,
      SendMessageExpression(0, Command(3, "browsingContext.getTree")))));

  content::RenderFrameHost* frame =
      NavigateToURLInNewTab(extension->GetResourceURL("page.html"));
  ASSERT_TRUE(frame);
  ASSERT_EQ(content::EvalJs(frame, "openAndListen()"), "connected");
  ASSERT_TRUE(CreateFrameSession(frame, 0));
  ASSERT_TRUE(Succeeded(SendFrameCommand(
      frame, 0,
      SendMessageExpression(0, Command(3, "browsingContext.getTree")))));

  ASSERT_EQ(Evaluate(*other_extension, "openAndListen()"), "connected");
  ASSERT_TRUE(CreateSession(*other_extension, 0));
  ASSERT_TRUE(
      Succeeded(SendCommand(*other_extension, 0, "browsingContext.getTree")));
  ASSERT_EQ(GetConnectionCount(), 4u);
  ASSERT_EQ(GetMapperCount(), 4u);

  DisableExtension(extension->id());
  EXPECT_FALSE(iframe_wrapper.IsDestroyed());
  EXPECT_TRUE(iframe_wrapper->IsRenderFrameLive());
  EXPECT_EQ(GetConnectionCount(), 1u);
  EXPECT_EQ(GetMapperCount(), 1u);

  EXPECT_TRUE(
      Succeeded(SendCommand(*other_extension, 0, "browsingContext.getTree")));
}

// Closing the opening extension frame's own containing tab via BiDi
// `browsingContext.close` while a tab-modal JavaScript `alert()` is open forces
// `RenderFrameHostImpl::ClosePage()` down its synchronous close path, causing
// `BidiMapperHost` to be destroyed re-entrantly inside
// `BidiMapperHostImpl::OnCdpMessageFromMapper()` (`Target.closeTarget`).
IN_PROC_BROWSER_TEST_F(DriverApiTest, SelfCloseTabViaBidiWithActiveDialog) {
  ASSERT_TRUE(StartEmbeddedTestServer());
  const Extension* extension = LoadTestExtension(kEmbeddableDriverManifest);
  ASSERT_TRUE(extension);

  content::RenderFrameHost* main_frame = NavigateToURLInNewTab(
      embedded_test_server()->GetURL("a.com", "/title1.html"));
  ASSERT_TRUE(main_frame);
  content::WebContents* tab =
      content::WebContents::FromRenderFrameHost(main_frame);
  const std::string context_id = main_frame->GetDevToolsFrameToken().ToString();

  content::RenderFrameHost* frame =
      AddFrame(tab, extension->GetResourceURL("page.html"));
  ASSERT_TRUE(frame);
  ASSERT_NE(frame->GetProcess(), main_frame->GetProcess());
  ASSERT_EQ(content::EvalJs(frame, "openAndListen()"), "connected");

  // Open `alert()` before `session.new` attaches so `PageHandler` does not emit
  // `Page.javascriptDialogOpening` (which the mapper would auto-dismiss because
  // restricted mode disallows `unhandledPromptBehavior`), keeping
  // `IsPageReadyToBeClosed()` true when `Target.closeTarget` invokes
  // `WebContents::ClosePage()`. This relies on `session.new` not awaiting
  // `lifecycleLoaded()` on pre-existing page targets (`CdpTargetManager` leaves
  // tab-level `Target.setAutoAttach` unawaited).
  auto* dialog_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(tab);
  ASSERT_TRUE(dialog_manager);
  base::RunLoop dialog_shown_loop;
  dialog_manager->SetDialogShownCallbackForTesting(
      dialog_shown_loop.QuitClosure());
  content::ExecuteScriptAsync(main_frame, "alert('block');");
  dialog_shown_loop.Run();
  ASSERT_TRUE(dialog_manager->IsShowingDialogForTesting());

  ASSERT_TRUE(CreateFrameSession(frame, 0));
  ASSERT_TRUE(Succeeded(SendFrameCommand(
      frame, 0,
      SendMessageExpression(0, Command(3, "browsingContext.getTree")))));
  // `browsingContext.close` requires a navigable grant for the target tab.
  const std::string grant_close_params = base::StrCat(
      {R"({"grants":[{"context":)", base::GetQuotedJSONString(context_id),
       R"(,"commands":["browsingContext.close"],"events":[]}]})"});
  ASSERT_TRUE(Succeeded(SendFrameCommand(
      frame, 0,
      SendMessageExpression(
          0, Command(4, "goog:session.requestAccess", grant_close_params)))));
  ASSERT_EQ(GetConnectionCount(), 1u);
  ASSERT_EQ(GetMapperCount(), 1u);
  // Confirm session startup did not dismiss the pre-existing dialog.
  ASSERT_TRUE(dialog_manager->IsShowingDialogForTesting());

  content::WebContentsDestroyedWatcher destroyed_watcher(tab);
  const std::string close_params = base::StrCat(
      {R"({"context":)", base::GetQuotedJSONString(context_id), "}"});
  content::ExecuteScriptAsync(
      frame, SendMessageExpression(
                 0, Command(5, "browsingContext.close", close_params)));
  destroyed_watcher.Wait();

  EXPECT_EQ(GetConnectionCount(), 0u);
  EXPECT_EQ(GetMapperCount(), 0u);

  // Confirm the manager remains usable after re-entrant teardown.
  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  EXPECT_TRUE(Succeeded(SendCommand(*extension, 0, "session.status")));
}

class DriverApiKeepaliveTest : public DriverApiTest {
 protected:
  void TearDownOnMainThread() override {
    DriverApiTest::TearDownOnMainThread();
    content::ResetTickClockToDefaultForAllLiveServiceWorkerVersions(
        GetServiceWorkerContext());
  }

  bool IsRunningAfterTimeout(int64_t version_id) {
    content::ServiceWorkerContext* context = GetServiceWorkerContext();
    content::AdvanceClockAfterRequestTimeout(context, version_id, &tick_clock_);
    return content::TriggerTimeoutAndCheckRunningState(context, version_id);
  }

  [[nodiscard]] bool WaitForKeepalives(const Extension& extension,
                                       size_t count) {
    return base::test::RunUntil([&] {
      const std::vector<ProcessManager::ServiceWorkerKeepaliveData> keepalives =
          ProcessManager::Get(profile())
              ->GetServiceWorkerKeepaliveDataForRecords(extension.id());
      return keepalives.size() == count &&
             std::ranges::all_of(keepalives, [](const auto& keepalive) {
               return keepalive.activity_type == Activity::MESSAGE_PORT &&
                      keepalive.timeout_type ==
                          content::ServiceWorkerExternalRequestTimeoutType::
                              kDoesNotTimeout;
             });
    });
  }

 private:
  base::SimpleTestTickClock tick_clock_;
};

IN_PROC_BROWSER_TEST_F(DriverApiKeepaliveTest, KeepsWorkerAlive) {
  service_worker_test_utils::TestServiceWorkerContextObserver observer(
      profile());
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);
  const int64_t version_id = observer.WaitForWorkerActivated();

  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  ASSERT_TRUE(WaitForKeepalives(*extension, 2));
  EXPECT_TRUE(IsRunningAfterTimeout(version_id));

  ASSERT_EQ(Evaluate(*extension, "closeConnection(0)"), "closed");
  ASSERT_TRUE(WaitForKeepalives(*extension, 1));
  EXPECT_TRUE(IsRunningAfterTimeout(version_id));

  ASSERT_EQ(Evaluate(*extension, "closeConnection(1)"), "closed");
  ASSERT_TRUE(WaitForKeepalives(*extension, 0));
  EXPECT_FALSE(IsRunningAfterTimeout(version_id));
}

IN_PROC_BROWSER_TEST_F(DriverApiKeepaliveTest, ReleasesKeepaliveOnRemoteClose) {
  service_worker_test_utils::TestServiceWorkerContextObserver observer(
      profile());
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);
  const int64_t version_id = observer.WaitForWorkerActivated();

  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  ASSERT_TRUE(WaitForKeepalives(*extension, 1));

  // Start a restricted session so `session.end` closes the remote end.
  ASSERT_TRUE(Succeeded(
      SendCommand(*extension, 0, "session.new", kRestrictedCapabilities)));
  ASSERT_TRUE(Succeeded(SendCommand(*extension, 0, "session.end")));
  ASSERT_EQ(TakeNext(*extension, 0), "disconnected");
  ASSERT_TRUE(WaitForKeepalives(*extension, 0));
  EXPECT_FALSE(IsRunningAfterTimeout(version_id));
}

IN_PROC_BROWSER_TEST_F(DriverApiKeepaliveTest,
                       ReleasesKeepaliveOnConnectFailure) {
  service_worker_test_utils::TestServiceWorkerContextObserver observer(
      profile());
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);
  const int64_t version_id = observer.WaitForWorkerActivated();

  // Start connecting while allowed so the strong keepalive is acquired, then
  // disallow DevTools before the mapper attaches so `BidiMapperHost` fails
  // asynchronously with `kNotAllowed`.
  ScopedMapperNavigationBlocker blocker;
  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  ASSERT_TRUE(WaitForPendingConnectionCount(1));
  ASSERT_TRUE(WaitForKeepalives(*extension, 1));

  profile()->GetPrefs()->SetInteger(
      prefs::kDevToolsAvailability,
      std::to_underlying(policy::DeveloperToolsAvailability::kDisallowed));
  blocker.Resume();

  EXPECT_EQ(TakeNext(*extension, 0),
            "disconnected:Developer tools are not allowed.");
  ASSERT_TRUE(WaitForKeepalives(*extension, 0));
  EXPECT_FALSE(IsRunningAfterTimeout(version_id));
}

// Open connections are closed cleanly on profile shutdown.
IN_PROC_BROWSER_TEST_F(DriverApiTest, OpenAtShutdown) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);
  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  ASSERT_TRUE(Succeeded(SendCommand(*extension, 0, "session.status")));
  ASSERT_EQ(GetConnectionCount(), 1u);
  ASSERT_EQ(GetMapperCount(), 1u);
}

// A connection that is still starting is cleaned up on profile shutdown.
IN_PROC_BROWSER_TEST_F(DriverApiTest, ConnectingAtShutdown) {
  const Extension* extension = LoadTestExtension(kDriverManifest);
  ASSERT_TRUE(extension);
  ScopedMapperNavigationBlocker blocker;
  ASSERT_EQ(Evaluate(*extension, "openAndListen()"), "connected");
  ASSERT_TRUE(WaitForPendingConnectionCount(1));
  EXPECT_EQ(GetMapperCount(), 0u);
}

class DriverApiBackForwardCacheTest : public DriverApiTestBase {
 public:
  DriverApiBackForwardCacheTest() {
    feature_list_.InitWithFeaturesAndParameters(
        content::GetDefaultEnabledBackForwardCacheFeaturesForTesting(
            {{bidi_mapper::features::kChromeDriverExtensionApi, {}},
             {extensions_features::kBackForwardCacheForComponentExtensionFrames,
              {}}}),
        content::GetDefaultDisabledBackForwardCacheFeaturesForTesting());
  }

 protected:
  static constexpr char kBfCacheManifest[] =
      R"({
           "name": "chrome.driver bfcache test",
           "version": "0.1",
           "manifest_version": 3,
           "key": ")"
      "MIGfMA0GCSqGSIb3DQEBAQUAA4GNADCBiQKBgQC8ZtnRT6hXtjtG5X"
      "M7TcKakx9J+37WuK1g1cx2IOh9enerA5VlQBcoHSpGOx5xzebQLxzU"
      "tURmNQXSrhOac/z9SVUhHrXrtnBS4ftIUfagTDroowh1b23pIusQaL"
      "KprhkS8iFr0nw887BV+yh9LQ7J90qDNzukXn0ss6ZVMxgcaQIDAQAB"
      R"(",
           "background": {"service_worker": "script.js"},
           "permissions": ["driver"],
           "back_forward_cache": {"supported": true},
           "web_accessible_resources": [
             {"resources": ["page.html"], "matches": ["<all_urls>"]}
           ]
         })";

  void SetUpCommandLine(base::CommandLine* command_line) override {
    DriverApiTestBase::SetUpCommandLine(command_line);
    command_line->AppendSwitch(switches::kExtensionDriverApi);
  }

  void SetUpOnMainThread() override {
    DriverApiTestBase::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// A document's connection ends when it enters BackForwardCache, and after
// restore the document can open a fresh connection.
IN_PROC_BROWSER_TEST_F(DriverApiBackForwardCacheTest, ClosedOnCacheAndRestore) {
  ASSERT_TRUE(StartEmbeddedTestServer());
  const Extension* extension = LoadComponentTestExtension(kBfCacheManifest);
  ASSERT_TRUE(extension);

  content::WebContents* tab = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(
      tab, embedded_test_server()->GetURL("a.com", "/title1.html")));
  content::RenderFrameHost* frame =
      AddFrame(tab, extension->GetResourceURL("page.html"));
  ASSERT_TRUE(frame);
  content::RenderFrameHostWrapper frame_wrapper(frame);

  ASSERT_EQ(content::EvalJs(frame, "openAndListen()"), "connected");
  ASSERT_TRUE(Succeeded(SendFrameCommand(
      frame, 0, SendMessageExpression(0, Command(1, "session.status")))));
  ASSERT_EQ(GetConnectionCount(), 1u);
  ASSERT_EQ(GetMapperCount(), 1u);

  ASSERT_TRUE(NavigateToURL(
      tab, embedded_test_server()->GetURL("b.com", "/title1.html")));
  ASSERT_FALSE(frame_wrapper.IsDestroyed());
  ASSERT_EQ(frame_wrapper->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kInBackForwardCache);
  EXPECT_TRUE(WaitForConnectionCount(0));

  ASSERT_TRUE(content::HistoryGoBack(tab));
  ASSERT_FALSE(frame_wrapper.IsDestroyed());
  ASSERT_EQ(frame_wrapper->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kActive);

  // The restored document can open a fresh connection and use it.
  EXPECT_EQ(content::EvalJs(frame_wrapper.get(), "openAndListen()"),
            "connected");
  EXPECT_EQ(
      content::EvalJs(frame_wrapper.get(),
                      SendMessageExpression(1, Command(1, "session.status"))),
      "sent");
  base::DictValue response = base::test::ParseJsonDict(
      content::EvalJs(frame_wrapper.get(), "takeNext(1)").ExtractString());
  EXPECT_EQ(response.FindInt("id"), 1) << response;
  EXPECT_TRUE(Succeeded(response)) << response;
  EXPECT_TRUE(WaitForConnectionCount(1));
}

// A still-starting connection ends when its document enters BackForwardCache,
// and after restore the document can open a fresh connection.
IN_PROC_BROWSER_TEST_F(DriverApiBackForwardCacheTest,
                       PendingConnectClosedOnCache) {
  ASSERT_TRUE(StartEmbeddedTestServer());
  const Extension* extension = LoadComponentTestExtension(kBfCacheManifest);
  ASSERT_TRUE(extension);

  content::WebContents* tab = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(
      tab, embedded_test_server()->GetURL("a.com", "/title1.html")));
  content::RenderFrameHost* frame =
      AddFrame(tab, extension->GetResourceURL("page.html"));
  ASSERT_TRUE(frame);
  content::RenderFrameHostWrapper frame_wrapper(frame);

  {
    ScopedMapperNavigationBlocker blocker;
    ASSERT_EQ(content::EvalJs(frame, "openAndListen()"), "connected");
    ASSERT_TRUE(WaitForPendingConnectionCount(1));
    ASSERT_EQ(GetMapperCount(), 0u);

    ASSERT_TRUE(NavigateToURL(
        tab, embedded_test_server()->GetURL("b.com", "/title1.html")));
    ASSERT_FALSE(frame_wrapper.IsDestroyed());
    ASSERT_EQ(frame_wrapper->GetLifecycleState(),
              content::RenderFrameHost::LifecycleState::kInBackForwardCache);
    EXPECT_TRUE(WaitForConnectionCount(0));
  }

  ASSERT_TRUE(content::HistoryGoBack(tab));
  ASSERT_FALSE(frame_wrapper.IsDestroyed());
  ASSERT_EQ(frame_wrapper->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kActive);

  EXPECT_EQ(content::EvalJs(frame_wrapper.get(), "openAndListen()"),
            "connected");
  EXPECT_TRUE(WaitForConnectionCount(1));
}

// Browser-side MessageService rejects OpenChannelToDriver for an inactive
// (BFCached) RenderFrameHost. ExtensionMessagePort::SendToPort() suppresses
// DispatchDisconnect for BFCached frames, so the port closes without a
// disconnect error message and no connection is created.
IN_PROC_BROWSER_TEST_F(DriverApiBackForwardCacheTest,
                       RejectsOpenChannelFromCachedFrame) {
  ASSERT_TRUE(StartEmbeddedTestServer());
  const Extension* extension = LoadComponentTestExtension(kBfCacheManifest);
  ASSERT_TRUE(extension);

  content::WebContents* tab = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(
      tab, embedded_test_server()->GetURL("a.com", "/title1.html")));
  content::RenderFrameHost* frame =
      AddFrame(tab, extension->GetResourceURL("page.html"));
  ASSERT_TRUE(frame);
  content::RenderFrameHostWrapper frame_wrapper(frame);

  ASSERT_TRUE(NavigateToURL(
      tab, embedded_test_server()->GetURL("b.com", "/title1.html")));
  ASSERT_FALSE(frame_wrapper.IsDestroyed());
  ASSERT_EQ(frame_wrapper->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kInBackForwardCache);

  const ChannelEndpoint source(
      profile(), frame_wrapper->GetProcess()->GetID(),
      PortContext::ForFrame(frame_wrapper->GetRoutingID()));
  {
    FakeMessagePort fake_port;
    mojo::AssociatedRemote<mojom::MessagePortHost> port_host_remote;
    const PortId port_id(base::UnguessableToken::Create(), 0,
                         /*is_opener=*/true, mojom::SerializationFormat::kJson);
    MessageService::Get(profile())->OpenChannelToDriver(
        source, port_id, fake_port.BindNewRemote(),
        port_host_remote.BindNewEndpointAndPassDedicatedReceiver());
    EXPECT_TRUE(fake_port.WaitForClose());
    EXPECT_FALSE(fake_port.HasDisconnectError());
    EXPECT_EQ(GetConnectionCount(), 0u);
    ASSERT_FALSE(frame_wrapper.IsDestroyed());
    EXPECT_TRUE(frame_wrapper->IsRenderFrameLive());
    EXPECT_EQ(frame_wrapper->GetLifecycleState(),
              content::RenderFrameHost::LifecycleState::kInBackForwardCache);
  }

  // Confirm the same ChannelEndpoint is accepted once the frame is restored,
  // proving the rejection above came from the inactive lifecycle check.
  ASSERT_TRUE(content::HistoryGoBack(tab));
  ASSERT_FALSE(frame_wrapper.IsDestroyed());
  ASSERT_EQ(frame_wrapper->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kActive);

  FakeMessagePort restored_port;
  mojo::AssociatedRemote<mojom::MessagePortHost> restored_port_host;
  const PortId restored_port_id(base::UnguessableToken::Create(), 0,
                                /*is_opener=*/true,
                                mojom::SerializationFormat::kJson);
  MessageService::Get(profile())->OpenChannelToDriver(
      source, restored_port_id, restored_port.BindNewRemote(),
      restored_port_host.BindNewEndpointAndPassDedicatedReceiver());
  EXPECT_TRUE(WaitForConnectionCount(1));
  EXPECT_FALSE(restored_port.HasDisconnectError());
}

}  // namespace

}  // namespace extensions
