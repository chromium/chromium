// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>
#include <string>
#include <utility>

#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/agents/agent_pane_manager.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/extensions/extension_browsertest.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_features.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/agent_page_data.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/extension_id.h"
#include "extensions/test/test_extension_dir.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace agents {
namespace {

using extensions::Extension;
using extensions::ExtensionId;

// Tests which documents are marked as agent pages.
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

  // Loads an agent whose website is `homepage_url()`.
  const Extension* LoadAgent(extensions::TestExtensionDir& dir) {
    dir.WriteManifest(base::StringPrintf(R"({
          "name": "Agent",
          "version": "1",
          "manifest_version": 3,
          "agent": {"homepage_url": "%s"}
        })",
                                         homepage_url().spec().c_str()));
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
  EXPECT_EQ(agent_b->id(), GetAgentId(GetWebContents(OpenPane(*agent_b))));

  // A subframe isn't an agent page, even if it has the same origin.
  content::RenderFrameHost* subframe = content::ChildFrameAt(pane_a, 0);
  ASSERT_TRUE(subframe);
  EXPECT_EQ(pane_a->GetPrimaryMainFrame()->GetLastCommittedOrigin(),
            subframe->GetLastCommittedOrigin());
  EXPECT_EQ(std::nullopt, GetAgentId(subframe));

  // Neither is the website in an ordinary tab.
  content::WebContents* tab =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(tab, homepage_url()));
  EXPECT_EQ(std::nullopt, GetAgentId(tab));
}

// Tests that a document with a CSP sandbox isn't an agent page, because it has
// an opaque origin. The next document in the pane is one again.
IN_PROC_BROWSER_TEST_F(AgentPageBrowserTest, SandboxedDocumentIsNotAgentPage) {
  extensions::TestExtensionDir dir;
  const Extension* agent = LoadAgent(dir);
  ASSERT_TRUE(agent);
  content::WebContents* pane = GetWebContents(OpenPane(*agent));

  ASSERT_TRUE(content::NavigateToURL(
      pane, GetWebsiteUrl("/set-header?Content-Security-Policy: sandbox")));
  EXPECT_TRUE(pane->GetPrimaryMainFrame()->GetLastCommittedOrigin().opaque());
  EXPECT_EQ(std::nullopt, GetAgentId(pane));

  ASSERT_TRUE(content::NavigateToURL(pane, GetWebsiteUrl("/title1.html")));
  EXPECT_EQ(agent->id(), GetAgentId(pane));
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
}

}  // namespace
}  // namespace agents
