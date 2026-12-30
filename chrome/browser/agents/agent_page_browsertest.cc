// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>
#include <string>
#include <utility>

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/unguessable_token.h"
#include "chrome/browser/agents/agent_pane_manager.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/extensions/extension_browsertest.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/agent_page_data.h"
#include "extensions/browser/bad_message.h"
#include "extensions/browser/extension_function_dispatcher.h"
#include "extensions/browser/extension_web_contents_observer.h"
#include "extensions/browser/message_service_api.h"
#include "extensions/common/api/messaging/messaging_endpoint.h"
#include "extensions/common/api/messaging/port_id.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/extension_id.h"
#include "extensions/common/mojom/context_type.mojom.h"
#include "extensions/common/mojom/extra_response_data.mojom.h"
#include "extensions/common/mojom/frame.mojom.h"
#include "extensions/common/mojom/message_port.mojom.h"
#include "extensions/common/mojom/response_wrapper.mojom.h"
#include "extensions/test/test_extension_dir.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_registration.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace agents {
namespace {

using extensions::Extension;
using extensions::ExtensionId;

// Tests which documents are agent pages, and what they can do.
class AgentPageBrowserTest : public extensions::ExtensionBrowserTest {
 protected:
  AgentPageBrowserTest() {
    feature_list_.InitWithFeatures(
        {features::kAgents, features::kAgentsPwcPanes,
         extensions_features::kApiAgent},
        {});
  }

  void SetUpOnMainThread() override {
    ExtensionBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    https_server_.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
    https_server_.AddDefaultHandlers(GetChromeTestDataDir());
    ASSERT_TRUE(https_server_.Start());
  }

  AgentPaneManager& pane_manager() {
    return *AgentServiceFactory::GetForProfile(profile())->GetPaneManager();
  }

  // Returns a URL of the agents' website.
  GURL GetWebsiteUrl(const std::string& path) const {
    return https_server_.GetURL("a.test", path);
  }

  // The agents' homepage. It has a same-origin iframe.
  GURL homepage_url() const { return GetWebsiteUrl("/iframe.html"); }

  // Loads an agent whose website is `homepage_url()`. It replies to messages
  // with the event that it got, and the ID and origin of the sender. By
  // default, the website is in `externally_connectable`, so that it can also
  // send messages when it isn't an agent page.
  const Extension* LoadAgent(extensions::TestExtensionDir& dir,
                             bool externally_connectable = true) {
    const std::string connectable_entry =
        externally_connectable
            ? base::StringPrintf(
                  R"("externally_connectable": {"matches": ["%s"]},)",
                  GetWebsiteUrl("/*").spec().c_str())
            : std::string();
    dir.WriteManifest(base::StringPrintf(
        R"({
          "name": "Agent",
          "version": "1",
          "manifest_version": 3,
          %s
          "agent": {"homepage_url": "%s"},
          "background": {"service_worker": "background.js"}
        })",
        connectable_entry.c_str(), homepage_url().spec().c_str()));
    dir.WriteFile(FILE_PATH_LITERAL("background.js"),
                  R"(for (const event of ['onMessage', 'onMessageExternal']) {
                       chrome.runtime[event].addListener(
                           (message, sender, sendResponse) => {
                             sendResponse(
                                 `${event}: ${sender.id} ${sender.origin}`);
                           });
                     }
                     for (const event of ['onConnect', 'onConnectExternal']) {
                       chrome.runtime[event].addListener((port) => {
                         const {id, origin} = port.sender;
                         port.onMessage.addListener(() => {
                           port.postMessage(`${event}: ${id} ${origin}`);
                         });
                       });
                     })");
    return LoadExtension(dir.UnpackedPath());
  }

  // Creates a pane of `agent` that shows its homepage, and waits for it to
  // load.
  AgentPaneInfo OpenPane(const Extension& agent) {
    CreatePaneOptions options;
    options.url = homepage_url();
    AgentPaneInfo pane =
        pane_manager().CreatePane(agent.id(), std::move(options)).value();
    EXPECT_TRUE(content::WaitForLoadStop(GetWebContents(pane)));
    return pane;
  }

  content::WebContents* GetWebContents(const AgentPaneInfo& pane) {
    return pane_manager().GetWebContents(pane.pane_id);
  }

  static void Reload(content::WebContents* web_contents) {
    web_contents->GetController().Reload(content::ReloadType::NORMAL,
                                         /*check_for_repost=*/false);
    EXPECT_TRUE(content::WaitForLoadStop(web_contents));
  }

  // Returns the ID of the agent that `frame` is an agent page of, if any.
  static std::optional<ExtensionId> GetAgentId(
      const content::ToRenderFrameHost& frame) {
    const auto* data = extensions::AgentPageData::GetForCurrentDocument(
        frame.render_frame_host());
    return data ? std::make_optional(data->extension_id()) : std::nullopt;
  }

  // Returns `chrome.runtime.id` in `frame`, or "undefined".
  static std::string GetRuntimeId(const content::ToRenderFrameHost& frame) {
    return content::EvalJs(frame, "String(chrome.runtime?.id)").ExtractString();
  }

  // Calls an extension function from `frame`, which claims to be an agent page
  // of the extension with `extension_id`. Returns the error.
  static std::string CallAsAgentPageAndReturnError(
      content::RenderFrameHost& frame,
      const ExtensionId& extension_id) {
    auto params = extensions::mojom::RequestParams::New();
    params->name = "runtime.openOptionsPage";
    params->extension_id = extension_id;
    params->context_type = extensions::mojom::ContextType::kAgentPage;
    params->worker_thread_id = extensions::kMainThreadId;
    params->service_worker_version_id =
        blink::mojom::kInvalidServiceWorkerVersionId;
    base::test::TestFuture<bool, extensions::mojom::ResponseWrapperPtr,
                           const std::string&,
                           extensions::mojom::ExtraResponseDataPtr>
        future;
    extensions::ExtensionWebContentsObserver::GetForWebContents(
        content::WebContents::FromRenderFrameHost(&frame))
        ->dispatcher()
        ->Dispatch(std::move(params), frame, future.GetCallback());
    return future.Get<2>();
  }

  // Same as `CallAsAgentPageAndReturnError()`, but returns why the browser
  // terminated the renderer.
  static std::optional<int> CallAsAgentPageAndWaitForKill(
      content::RenderFrameHost& frame,
      const ExtensionId& extension_id) {
    content::RenderProcessHostKillWaiter kill_waiter(
        frame.GetProcess(), "Stability.BadMessageTerminated.Extensions");
    CallAsAgentPageAndReturnError(frame, extension_id);
    return kill_waiter.Wait();
  }

  // Opens a message channel to the extension with `target_id` from `frame`,
  // which claims to be the extension with `source_id`. Returns why the browser
  // terminated the renderer.
  static std::optional<int> OpenChannelAsExtensionAndWaitForKill(
      content::RenderFrameHost& frame,
      const ExtensionId& source_id,
      const ExtensionId& target_id) {
    content::RenderProcessHostKillWaiter kill_waiter(
        frame.GetProcess(), "Stability.BadMessageTerminated.Extensions");
    extensions::mojom::ExternalConnectionInfo info;
    info.source_endpoint =
        extensions::MessagingEndpoint::ForExtension(source_id);
    info.target_id = target_id;
    info.source_url = frame.GetLastCommittedURL();
    extensions::MessageServiceApi::GetMessageService()->OpenChannelToExtension(
        frame.GetBrowserContext(), &frame,
        extensions::PortId(base::UnguessableToken::Create(), /*port_number=*/1,
                           /*is_opener=*/true,
                           extensions::mojom::SerializationFormat::kJson),
        info, extensions::mojom::ChannelType::kSendMessage,
        /*channel_name=*/std::string(), /*port=*/{}, /*port_host=*/{});
    return kill_waiter.Wait();
  }

 private:
  net::EmbeddedTestServer https_server_{net::EmbeddedTestServer::TYPE_HTTPS};
  base::test::ScopedFeatureList feature_list_;
};

// Tests that the main document of a pane is an agent page of the agent that
// owns the pane, even if another agent has the same website. Subframes and
// ordinary tabs that show the website aren't agent pages.
IN_PROC_BROWSER_TEST_F(AgentPageBrowserTest, OnlyMainFrameOfPaneIsAgentPage) {
  // Two agents with the same website.
  extensions::TestExtensionDir dir_a;
  const Extension* agent_a = LoadAgent(dir_a);
  ASSERT_TRUE(agent_a);
  extensions::TestExtensionDir dir_b;
  const Extension* agent_b = LoadAgent(dir_b);
  ASSERT_TRUE(agent_b);

  content::WebContents* pane_a = GetWebContents(OpenPane(*agent_a));
  EXPECT_EQ(agent_a->id(), GetAgentId(pane_a));
  EXPECT_EQ(agent_a->id(), GetRuntimeId(pane_a));
  content::WebContents* pane_b = GetWebContents(OpenPane(*agent_b));
  EXPECT_EQ(agent_b->id(), GetAgentId(pane_b));
  EXPECT_EQ(agent_b->id(), GetRuntimeId(pane_b));

  // A subframe isn't an agent page, even if it has the same origin.
  content::RenderFrameHost* subframe = content::ChildFrameAt(pane_a, 0);
  ASSERT_TRUE(subframe);
  EXPECT_EQ(pane_a->GetPrimaryMainFrame()->GetLastCommittedOrigin(),
            subframe->GetLastCommittedOrigin());
  EXPECT_EQ(std::nullopt, GetAgentId(subframe));
  EXPECT_EQ("undefined", GetRuntimeId(subframe));

  // Neither is the website in an ordinary tab.
  content::WebContents* tab =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(tab, homepage_url()));
  EXPECT_EQ(std::nullopt, GetAgentId(tab));
  EXPECT_EQ("undefined", GetRuntimeId(tab));
}

// Tests that a document with a CSP sandbox isn't an agent page, because it has
// an opaque origin. The next document in the pane is one again.
IN_PROC_BROWSER_TEST_F(AgentPageBrowserTest, SandboxedDocumentIsNotAgentPage) {
  extensions::TestExtensionDir dir;
  const Extension* agent = LoadAgent(dir);
  ASSERT_TRUE(agent);
  content::WebContents* pane = GetWebContents(OpenPane(*agent));

  ASSERT_TRUE(content::NavigateToURL(
      pane, GetWebsiteUrl("/set-header?Content-Security-Policy: "
                          "sandbox allow-scripts")));
  EXPECT_TRUE(pane->GetPrimaryMainFrame()->GetLastCommittedOrigin().opaque());
  EXPECT_EQ(std::nullopt, GetAgentId(pane));
  EXPECT_EQ("undefined", GetRuntimeId(pane));

  ASSERT_TRUE(content::NavigateToURL(pane, GetWebsiteUrl("/title1.html")));
  EXPECT_EQ(agent->id(), GetAgentId(pane));
  EXPECT_EQ(agent->id(), GetRuntimeId(pane));
}

// Tests that an error page isn't an agent page, although it has the URL of the
// website. The next document in the pane is one again.
IN_PROC_BROWSER_TEST_F(AgentPageBrowserTest, ErrorPageIsNotAgentPage) {
  extensions::TestExtensionDir dir;
  const Extension* agent = LoadAgent(dir);
  ASSERT_TRUE(agent);
  content::WebContents* pane = GetWebContents(OpenPane(*agent));

  EXPECT_FALSE(content::NavigateToURL(pane, GetWebsiteUrl("/close-socket")));
  EXPECT_TRUE(pane->GetPrimaryMainFrame()->IsErrorDocument());
  EXPECT_EQ(std::nullopt, GetAgentId(pane));

  ASSERT_TRUE(content::NavigateToURL(pane, GetWebsiteUrl("/title1.html")));
  EXPECT_EQ(agent->id(), GetAgentId(pane));
  EXPECT_EQ(agent->id(), GetRuntimeId(pane));
}

// Tests that a pane shows an agent page again when it is reloaded after its
// renderer crashed.
IN_PROC_BROWSER_TEST_F(AgentPageBrowserTest, IsAgentPageAfterCrash) {
  extensions::TestExtensionDir dir;
  const Extension* agent = LoadAgent(dir);
  ASSERT_TRUE(agent);
  content::WebContents* pane = GetWebContents(OpenPane(*agent));

  content::CrashTab(pane);
  Reload(pane);
  EXPECT_EQ(agent->id(), GetAgentId(pane));
  EXPECT_EQ(agent->id(), GetRuntimeId(pane));
}

// Tests that a pane still shows an agent page after it moves to a tab, and when
// it is reloaded there.
IN_PROC_BROWSER_TEST_F(AgentPageBrowserTest, PaneInTabIsAgentPage) {
  extensions::TestExtensionDir dir;
  const Extension* agent = LoadAgent(dir);
  ASSERT_TRUE(agent);
  const AgentPaneInfo pane = OpenPane(*agent);
  content::WebContents* web_contents = GetWebContents(pane);

  ShowAsTabOptions options;
  options.window = browser();
  ASSERT_TRUE(pane_manager()
                  .ShowAsTab(agent->id(), pane.pane_id, std::move(options))
                  .has_value());
  ASSERT_EQ(web_contents,
            browser()->GetTabStripModel()->GetActiveWebContents());
  EXPECT_EQ(agent->id(), GetAgentId(web_contents));

  Reload(web_contents);
  EXPECT_EQ(agent->id(), GetAgentId(web_contents));
  EXPECT_EQ(agent->id(), GetRuntimeId(web_contents));
}

// Tests that an agent page sends messages as the extension, because it is part
// of the agent's UI. In subframes and ordinary tabs, the website sends them as
// a web page.
IN_PROC_BROWSER_TEST_F(AgentPageBrowserTest, SendsMessagesAsExtension) {
  extensions::TestExtensionDir dir;
  const Extension* agent = LoadAgent(dir);
  ASSERT_TRUE(agent);
  content::WebContents* pane = GetWebContents(OpenPane(*agent));
  content::WebContents* tab =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(tab, homepage_url()));

  const std::string origin = url::Origin::Create(homepage_url()).Serialize();
  const std::string send_with_id_and_get_reply =
      content::JsReplace("chrome.runtime.sendMessage($1, 'hi')", agent->id());

  // Messages from the agent page aren't external, even if it passes the ID of
  // the extension.
  const std::string agent_page_sender = agent->id() + " " + origin;
  EXPECT_EQ("onMessage: " + agent_page_sender,
            content::EvalJs(pane, "chrome.runtime.sendMessage('hi')"));
  EXPECT_EQ("onMessage: " + agent_page_sender,
            content::EvalJs(pane, send_with_id_and_get_reply));
  EXPECT_EQ("onConnect: " + agent_page_sender,
            content::EvalJs(pane, R"(new Promise((resolve) => {
                                       const port = chrome.runtime.connect();
                                       port.onMessage.addListener(resolve);
                                       port.postMessage('hi');
                                     }))"));

  // Messages from the website anywhere else are external.
  const std::string web_page_sender = "undefined " + origin;
  EXPECT_EQ("onMessageExternal: " + web_page_sender,
            content::EvalJs(tab, send_with_id_and_get_reply));
  EXPECT_EQ("onMessageExternal: " + web_page_sender,
            content::EvalJs(content::ChildFrameAt(pane, 0),
                            send_with_id_and_get_reply));
  EXPECT_EQ("onConnectExternal: " + web_page_sender,
            content::EvalJs(tab, content::JsReplace(
                                     R"(new Promise((resolve) => {
                                          const port =
                                              chrome.runtime.connect($1);
                                          port.onMessage.addListener(resolve);
                                          port.postMessage('hi');
                                        }))",
                                     agent->id())));
}

// Tests that an agent page can send messages to its extension without
// `externally_connectable`, while the website in an ordinary tab can't.
IN_PROC_BROWSER_TEST_F(AgentPageBrowserTest, DoesNotNeedExternallyConnectable) {
  extensions::TestExtensionDir dir;
  const Extension* agent = LoadAgent(dir, /*externally_connectable=*/false);
  ASSERT_TRUE(agent);

  content::WebContents* pane = GetWebContents(OpenPane(*agent));
  EXPECT_EQ("onMessage: " + agent->id() + " " +
                url::Origin::Create(homepage_url()).Serialize(),
            content::EvalJs(pane, "chrome.runtime.sendMessage('hi')"));

  content::WebContents* tab =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(tab, homepage_url()));
  EXPECT_EQ("undefined", content::EvalJs(tab, "typeof chrome.runtime"));
}

// Tests that the browser checks which documents are agent pages when they call
// extension functions, instead of trusting the renderer.
IN_PROC_BROWSER_TEST_F(AgentPageBrowserTest, BrowserChecksFunctionCalls) {
  extensions::TestExtensionDir dir_a;
  const Extension* agent_a = LoadAgent(dir_a);
  ASSERT_TRUE(agent_a);
  extensions::TestExtensionDir dir_b;
  const Extension* agent_b = LoadAgent(dir_b);
  ASSERT_TRUE(agent_b);

  // An agent page can act on behalf of its agent. This call is only denied
  // because the function isn't exposed to agent pages.
  content::RenderFrameHost* agent_page =
      GetWebContents(OpenPane(*agent_a))->GetPrimaryMainFrame();
  EXPECT_EQ("Access to extension API denied.",
            CallAsAgentPageAndReturnError(*agent_page, agent_a->id()));

  // It can't act on behalf of another agent.
  EXPECT_EQ(extensions::bad_message::EFD_INVALID_EXTENSION_ID_FOR_PROCESS,
            CallAsAgentPageAndWaitForKill(*agent_page, agent_b->id()));

  // Its subframes can't act on behalf of the agent.
  agent_page = GetWebContents(OpenPane(*agent_a))->GetPrimaryMainFrame();
  EXPECT_EQ(extensions::bad_message::EFD_INVALID_EXTENSION_ID_FOR_PROCESS,
            CallAsAgentPageAndWaitForKill(*content::ChildFrameAt(agent_page, 0),
                                          agent_a->id()));

  // Neither can the website in a tab that isn't a pane.
  content::WebContents* tab =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(tab, homepage_url()));
  EXPECT_EQ(extensions::bad_message::EFD_INVALID_EXTENSION_ID_FOR_PROCESS,
            CallAsAgentPageAndWaitForKill(*tab->GetPrimaryMainFrame(),
                                          agent_a->id()));
}

// Tests that the browser checks the source and the target of messages, instead
// of trusting the renderer.
IN_PROC_BROWSER_TEST_F(AgentPageBrowserTest, BrowserChecksMessages) {
  extensions::TestExtensionDir dir_a;
  const Extension* agent_a = LoadAgent(dir_a);
  ASSERT_TRUE(agent_a);
  extensions::TestExtensionDir dir_b;
  const Extension* agent_b = LoadAgent(dir_b);
  ASSERT_TRUE(agent_b);

  // An agent page can't send messages as another agent.
  EXPECT_EQ(
      extensions::bad_message::EMF_INVALID_EXTENSION_ID_FOR_EXTENSION_SOURCE,
      OpenChannelAsExtensionAndWaitForKill(
          *GetWebContents(OpenPane(*agent_a))->GetPrimaryMainFrame(),
          agent_b->id(), agent_b->id()));

  // It can't send messages to another extension.
  EXPECT_EQ(
      extensions::bad_message::EMF_INVALID_EXTERNAL_EXTENSION_ID_FOR_AGENT_PAGE,
      OpenChannelAsExtensionAndWaitForKill(
          *GetWebContents(OpenPane(*agent_a))->GetPrimaryMainFrame(),
          agent_a->id(), agent_b->id()));

  // Its subframes can't send messages as the agent.
  EXPECT_EQ(
      extensions::bad_message::EMF_INVALID_EXTENSION_ID_FOR_EXTENSION_SOURCE,
      OpenChannelAsExtensionAndWaitForKill(
          *content::ChildFrameAt(GetWebContents(OpenPane(*agent_a)), 0),
          agent_a->id(), agent_a->id()));
}

// Tests agent pages in renderers that log API calls.
class AgentPageActivityLogBrowserTest : public AgentPageBrowserTest {
 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    AgentPageBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(switches::kEnableExtensionActivityLogging);
  }
};

// Tests that the browser doesn't terminate an agent page that logs API calls.
// It terminates renderers that log calls for an extension that they aren't
// associated with.
IN_PROC_BROWSER_TEST_F(AgentPageActivityLogBrowserTest, CanLogApiCalls) {
  extensions::TestExtensionDir dir;
  const Extension* agent = LoadAgent(dir);
  ASSERT_TRUE(agent);
  content::WebContents* pane = GetWebContents(OpenPane(*agent));

  EXPECT_EQ("onMessage: " + agent->id() + " " +
                url::Origin::Create(homepage_url()).Serialize(),
            content::EvalJs(pane, "chrome.runtime.sendMessage('hi')"));
  EXPECT_TRUE(pane->GetPrimaryMainFrame()->IsRenderFrameLive());
}

}  // namespace
}  // namespace agents
