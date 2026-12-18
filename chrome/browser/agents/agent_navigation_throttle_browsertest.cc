// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_navigation_throttle.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_pane_host.h"
#include "chrome/browser/agents/agent_pane_manager.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/extensions/api/side_panel/side_panel_api.h"
#include "chrome/browser/extensions/extension_browsertest.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "extensions/browser/api_test_utils.h"
#include "extensions/browser/extension_function.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/test/test_extension_dir.h"
#include "net/base/net_errors.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace agents {
namespace {

class AgentNavigationThrottleBrowserTest
    : public extensions::ExtensionBrowserTest {
 protected:
  AgentNavigationThrottleBrowserTest() {
    feature_list_.InitWithFeatures(
        {features::kAgents, features::kAgentsOriginGating,
         extensions_features::kApiAgent},
        {});
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    extensions::ExtensionBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  content::WebContents* web_contents() {
    return browser()->tab_strip_model()->GetActiveWebContents();
  }

  tabs::TabHandle active_tab_handle() {
    return browser()->tab_strip_model()->GetActiveTab()->GetHandle();
  }

  AgentService* service() {
    return AgentServiceFactory::GetForProfile(browser()->GetProfile());
  }

  void SetActiveTask(Agent::Conversation::Permissions permissions) {
    Agent agent("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    agent.title = u"Test Agent";
    Agent::Conversation conversation;
    conversation.id = "conv-1";
    Agent::Conversation::Task task;
    task.permissions = std::move(permissions);
    conversation.active_task = std::move(task);
    agent.conversations.push_back(std::move(conversation));
    std::vector<Agent> agents;
    agents.push_back(std::move(agent));
    service()->SetAgentsForTesting(std::move(agents));
  }

  const extensions::Extension* LoadAgentExtension(const std::string& name) {
    auto dir = std::make_unique<extensions::TestExtensionDir>();
    dir->WriteManifest(base::StringPrintf(
        R"({
          "name": "%s",
          "version": "1.0",
          "manifest_version": 3,
          "permissions": ["sidePanel"],
          "agent": {}
        })",
        name.c_str()));
    dir->WriteFile(FILE_PATH_LITERAL("panel.html"), "<!doctype html>panel");
    const extensions::Extension* ext = LoadExtension(dir->UnpackedPath());
    extension_dirs_.push_back(std::move(dir));
    return ext;
  }

  void StartTaskForExtension(const extensions::ExtensionId& extension_id,
                             Agent::Conversation::Permissions permissions) {
    Agent::Conversation conversation;
    conversation.id = "conv-1";
    ASSERT_TRUE(service()->SetConversations(extension_id, {conversation}));
    Agent::Conversation::Task task;
    task.permissions = std::move(permissions);
    ASSERT_TRUE(service()->StartTask(extension_id, "conv-1", std::move(task)));
  }

  void RunSidePanelFunction(scoped_refptr<ExtensionFunction> fn,
                            const extensions::Extension& ext,
                            const std::string& args_json) {
    fn->set_extension(&ext);
    fn->set_user_gesture(true);
    ASSERT_TRUE(
        extensions::api_test_utils::RunFunction(fn, args_json, profile()))
        << fn->GetError();
  }

  void OpenContextualPanel(const extensions::Extension& ext,
                           tabs::TabInterface* tab) {
    const int tab_id =
        extensions::ExtensionTabUtil::GetTabId(tab->GetContents());
    ASSERT_NO_FATAL_FAILURE(RunSidePanelFunction(
        base::MakeRefCounted<extensions::SidePanelSetOptionsFunction>(), ext,
        base::StringPrintf(
            R"([{"tabId":%d,"path":"panel.html","enabled":true}])", tab_id)));
    ASSERT_NO_FATAL_FAILURE(RunSidePanelFunction(
        base::MakeRefCounted<extensions::SidePanelOpenFunction>(), ext,
        base::StringPrintf(R"([{"tabId":%d}])", tab_id)));
    ASSERT_TRUE(SidePanelUI::From(browser())->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kExtension, ext.id()),
        /*for_tab=*/true));
  }

  void OpenWindowScopedPanel(const extensions::Extension& ext) {
    const int window_id = extensions::ExtensionTabUtil::GetWindowId(browser());
    ASSERT_NO_FATAL_FAILURE(RunSidePanelFunction(
        base::MakeRefCounted<extensions::SidePanelSetOptionsFunction>(), ext,
        R"([{"path":"panel.html","enabled":true}])"));
    ASSERT_NO_FATAL_FAILURE(RunSidePanelFunction(
        base::MakeRefCounted<extensions::SidePanelOpenFunction>(), ext,
        base::StringPrintf(R"([{"windowId":%d}])", window_id)));
    ASSERT_TRUE(SidePanelUI::From(browser())->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kExtension, ext.id()),
        /*for_tab=*/false));
  }

  net::Error NavigateWithTransition(content::WebContents* contents,
                                    const GURL& url,
                                    ui::PageTransition transition) {
    content::TestNavigationObserver observer(
        contents, content::MessageLoopRunner::QuitMode::IMMEDIATE,
        /*ignore_uncommitted_navigations=*/false);
    content::NavigationController::LoadURLParams params(url);
    params.transition_type = transition;
    contents->GetController().LoadURLWithParams(params);
    observer.Wait();
    return observer.last_net_error_code();
  }

  net::Error NavigateWithTransition(const GURL& url,
                                    ui::PageTransition transition) {
    return NavigateWithTransition(web_contents(), url, transition);
  }

  void StartNavigationFromApi(const GURL& url) {
    content::NavigationController::LoadURLParams params(url);
    params.transition_type = ui::PageTransitionFromInt(
        ui::PAGE_TRANSITION_TYPED | ui::PAGE_TRANSITION_FROM_API);
    web_contents()->GetController().LoadURLWithParams(params);
  }

  net::Error NavigateFromApi(content::WebContents* contents, const GURL& url) {
    return NavigateWithTransition(
        contents, url,
        ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                  ui::PAGE_TRANSITION_FROM_API));
  }

  net::Error NavigateFromApi(const GURL& url) {
    return NavigateFromApi(web_contents(), url);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  std::vector<std::unique_ptr<extensions::TestExtensionDir>> extension_dirs_;
};

IN_PROC_BROWSER_TEST_F(AgentNavigationThrottleBrowserTest,
                       GatesApiNavigationsInWriteTab) {
  const GURL start_url =
      embedded_test_server()->GetURL("start.example", "/empty.html");
  const GURL same_origin_url =
      embedded_test_server()->GetURL("start.example", "/empty.html?next=1");
  const GURL allowed_url =
      embedded_test_server()->GetURL("allowed.example", "/empty.html");
  const GURL blocked_url =
      embedded_test_server()->GetURL("blocked.example", "/empty.html");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  Agent::Conversation::Permissions permissions;
  permissions.allowed_write_tabs = {active_tab_handle()};
  permissions.allowed_origins = {url::Origin::Create(allowed_url)};
  SetActiveTask(std::move(permissions));

  EXPECT_EQ(net::OK, NavigateFromApi(same_origin_url));
  EXPECT_EQ(net::OK, NavigateFromApi(allowed_url));
  EXPECT_EQ(net::ERR_ABORTED, NavigateFromApi(blocked_url));
  EXPECT_EQ(allowed_url, web_contents()->GetLastCommittedURL());
  EXPECT_FALSE(web_contents()->GetPrimaryMainFrame()->IsErrorDocument());
  // Retrying the blocked navigation must stay blocked.
  EXPECT_EQ(net::ERR_ABORTED, NavigateFromApi(blocked_url));
}

IN_PROC_BROWSER_TEST_F(AgentNavigationThrottleBrowserTest,
                       BlocksRedirectToDisallowedOrigin) {
  const GURL start_url =
      embedded_test_server()->GetURL("start.example", "/empty.html");
  const GURL blocked_url =
      embedded_test_server()->GetURL("blocked.example", "/empty.html");
  const GURL redirect_url = embedded_test_server()->GetURL(
      "allowed.example", "/server-redirect?" + blocked_url.spec());

  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  Agent::Conversation::Permissions permissions;
  permissions.allowed_write_tabs = {active_tab_handle()};
  permissions.allowed_origins = {url::Origin::Create(redirect_url)};
  SetActiveTask(std::move(permissions));

  EXPECT_EQ(net::ERR_ABORTED, NavigateFromApi(redirect_url));
  EXPECT_EQ(start_url, web_contents()->GetLastCommittedURL());
  EXPECT_FALSE(web_contents()->GetPrimaryMainFrame()->IsErrorDocument());
}

IN_PROC_BROWSER_TEST_F(AgentNavigationThrottleBrowserTest,
                       DoesNotTreatErrorPageAsSameOrigin) {
  const GURL error_url =
      embedded_test_server()->GetURL("blocked.example", "/close-socket");
  const GURL blocked_url =
      embedded_test_server()->GetURL("blocked.example", "/empty.html");

  ASSERT_FALSE(content::NavigateToURL(web_contents(), error_url));
  ASSERT_EQ(error_url, web_contents()->GetLastCommittedURL());
  ASSERT_TRUE(web_contents()->GetPrimaryMainFrame()->IsErrorDocument());
  ASSERT_TRUE(
      web_contents()->GetPrimaryMainFrame()->GetLastCommittedOrigin().opaque());

  Agent::Conversation::Permissions permissions;
  permissions.allowed_write_tabs = {active_tab_handle()};
  SetActiveTask(std::move(permissions));

  EXPECT_EQ(net::ERR_ABORTED, NavigateFromApi(blocked_url));
}

IN_PROC_BROWSER_TEST_F(AgentNavigationThrottleBrowserTest,
                       AutoApproveAllowsUnlistedHttpButBlocksChromeScheme) {
  const GURL unlisted_url =
      embedded_test_server()->GetURL("unlisted.example", "/empty.html");

  Agent::Conversation::Permissions permissions;
  permissions.allowed_write_tabs = {active_tab_handle()};
  SetActiveTask(std::move(permissions));
  service()->SetAutoApprovePermissions(true);

  EXPECT_EQ(net::OK, NavigateFromApi(unlisted_url));
  EXPECT_EQ(net::ERR_ABORTED, NavigateFromApi(GURL("chrome://version/")));
  EXPECT_EQ(unlisted_url, web_contents()->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(AgentNavigationThrottleBrowserTest,
                       DoesNotGateOmniboxRendererOrReadOnlyTabNavigations) {
  const GURL omnibox_url =
      embedded_test_server()->GetURL("a.example", "/empty.html");
  const GURL renderer_url =
      embedded_test_server()->GetURL("b.example", "/empty.html");
  const GURL read_only_url =
      embedded_test_server()->GetURL("c.example", "/empty.html");

  Agent::Conversation::Permissions write_permissions;
  write_permissions.allowed_write_tabs = {active_tab_handle()};
  SetActiveTask(std::move(write_permissions));

  EXPECT_EQ(net::OK,
            NavigateWithTransition(omnibox_url,
                                   ui::PageTransitionFromInt(
                                       ui::PAGE_TRANSITION_TYPED |
                                       ui::PAGE_TRANSITION_FROM_ADDRESS_BAR)));
  EXPECT_TRUE(content::NavigateToURLFromRenderer(web_contents(), renderer_url));

  Agent::Conversation::Permissions read_only_permissions;
  read_only_permissions.allowed_read_tabs = {active_tab_handle()};
  SetActiveTask(std::move(read_only_permissions));

  EXPECT_EQ(net::OK, NavigateFromApi(read_only_url));
}

IN_PROC_BROWSER_TEST_F(AgentNavigationThrottleBrowserTest,
                       CancelsNavigationResponseAfterLastRedirectWhenPaused) {
  const GURL start_url =
      embedded_test_server()->GetURL("start.example", "/empty.html");
  const GURL target_url =
      embedded_test_server()->GetURL("target.example", "/empty.html");
  const GURL redirect_url = embedded_test_server()->GetURL(
      "allowed.example", "/server-redirect?" + target_url.spec());

  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  Agent::Conversation::Permissions permissions;
  permissions.allowed_write_tabs = {active_tab_handle()};
  permissions.allowed_origins = {url::Origin::Create(redirect_url),
                                 url::Origin::Create(target_url)};
  SetActiveTask(std::move(permissions));

  content::TestNavigationManager nav(web_contents(), redirect_url);
  StartNavigationFromApi(redirect_url);
  ASSERT_TRUE(nav.WaitForRequestRedirected());
  ASSERT_TRUE(service()->PauseTabActuation(active_tab_handle()));
  nav.ResumeNavigation();
  EXPECT_FALSE(nav.WaitForResponse());
  ASSERT_TRUE(nav.WaitForNavigationFinished());
  EXPECT_FALSE(nav.was_committed());
  EXPECT_EQ(start_url, web_contents()->GetLastCommittedURL());
  EXPECT_FALSE(web_contents()->GetPrimaryMainFrame()->IsErrorDocument());
}

IN_PROC_BROWSER_TEST_F(AgentNavigationThrottleBrowserTest,
                       CancelsFailedNavigationWhenPaused) {
  const GURL start_url =
      embedded_test_server()->GetURL("start.example", "/empty.html");
  const GURL error_url =
      embedded_test_server()->GetURL("allowed.example", "/close-socket");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  Agent::Conversation::Permissions permissions;
  permissions.allowed_write_tabs = {active_tab_handle()};
  permissions.allowed_origins = {url::Origin::Create(error_url)};
  SetActiveTask(std::move(permissions));

  content::TestNavigationManager nav(web_contents(), error_url);
  StartNavigationFromApi(error_url);
  ASSERT_TRUE(nav.WaitForRequestStart());
  ASSERT_TRUE(service()->PauseTabActuation(active_tab_handle()));
  nav.ResumeNavigation();
  EXPECT_FALSE(nav.WaitForRequestFailed());
  ASSERT_TRUE(nav.WaitForNavigationFinished());
  EXPECT_FALSE(nav.was_committed());
  EXPECT_EQ(start_url, web_contents()->GetLastCommittedURL());
  EXPECT_FALSE(web_contents()->GetPrimaryMainFrame()->IsErrorDocument());
}

// Verifies that a tab with the active task agent's tab-scoped side panel
// bypasses origin gating for HTTP(S) navigations and redirects (including while
// backgrounded), still blocks non-HTTP(S) schemes, does not exempt other write
// tabs, and resumes gating once the side panel closes.
IN_PROC_BROWSER_TEST_F(AgentNavigationThrottleBrowserTest,
                       SidePanelTabBypassesOriginGating) {
  const extensions::Extension* agent = LoadAgentExtension("Agent");
  ASSERT_TRUE(agent);

  const GURL start_url =
      embedded_test_server()->GetURL("start.example", "/empty.html");
  const GURL cross_origin_url =
      embedded_test_server()->GetURL("cross.example", "/empty.html");
  const GURL redirect_target_url =
      embedded_test_server()->GetURL("final.example", "/empty.html");
  const GURL redirect_url = embedded_test_server()->GetURL(
      "redirect.example", "/server-redirect?" + redirect_target_url.spec());
  const GURL background_nav_url =
      embedded_test_server()->GetURL("background.example", "/empty.html");
  const GURL blocked_after_close_url =
      embedded_test_server()->GetURL("closed.example", "/empty.html");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));
  tabs::TabInterface* tab1 = browser()->tab_strip_model()->GetActiveTab();
  content::WebContents* tab1_contents = tab1->GetContents();

  ASSERT_NO_FATAL_FAILURE(OpenContextualPanel(*agent, tab1));

  // Add a second tab in the same task without the side panel.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), start_url, ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  ASSERT_EQ(2, browser()->tab_strip_model()->count());
  tabs::TabInterface* tab2 = browser()->tab_strip_model()->GetTabAtIndex(1);
  content::WebContents* tab2_contents = tab2->GetContents();

  Agent::Conversation::Permissions permissions;
  permissions.allowed_write_tabs = {tab1->GetHandle(), tab2->GetHandle()};
  ASSERT_NO_FATAL_FAILURE(
      StartTaskForExtension(agent->id(), std::move(permissions)));

  // Active side-panel tab allows cross-origin HTTP(S) navigations and
  // redirects, while still blocking non-HTTP(S) schemes.
  EXPECT_EQ(net::OK, NavigateFromApi(tab1_contents, cross_origin_url));
  EXPECT_EQ(net::OK, NavigateFromApi(tab1_contents, redirect_url));
  EXPECT_EQ(redirect_target_url, tab1_contents->GetLastCommittedURL());
  EXPECT_EQ(net::ERR_ABORTED,
            NavigateFromApi(tab1_contents, GURL("chrome://version/")));

  // Switching to tab 2 leaves tab 1's tab-scoped side panel active while tab 2
  // remains gated.
  browser()->tab_strip_model()->ActivateTabAt(1);
  EXPECT_EQ(net::OK, NavigateFromApi(tab1_contents, background_nav_url));
  EXPECT_EQ(net::ERR_ABORTED, NavigateFromApi(tab2_contents, cross_origin_url));

  // Switching back and closing the side panel re-enables gating.
  browser()->tab_strip_model()->ActivateTabAt(0);
  SidePanelUI::From(browser())->Close(
      SidePanelEntryHideReason::kSidePanelClosed,
      /*suppress_animations=*/true);
  EXPECT_EQ(net::ERR_ABORTED,
            NavigateFromApi(tab1_contents, blocked_after_close_url));
}

// Verifies that window-scoped side panels and another agent's tab-scoped side
// panel do not bypass origin gating.
IN_PROC_BROWSER_TEST_F(AgentNavigationThrottleBrowserTest,
                       WindowScopedOrOtherAgentSidePanelStillGates) {
  const extensions::Extension* agent = LoadAgentExtension("Agent");
  const extensions::Extension* other_agent = LoadAgentExtension("Other Agent");
  ASSERT_TRUE(agent);
  ASSERT_TRUE(other_agent);

  const GURL start_url =
      embedded_test_server()->GetURL("start.example", "/empty.html");
  const GURL cross_origin_url =
      embedded_test_server()->GetURL("cross.example", "/empty.html");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));
  tabs::TabInterface* tab = browser()->tab_strip_model()->GetActiveTab();

  Agent::Conversation::Permissions permissions;
  permissions.allowed_write_tabs = {tab->GetHandle()};
  ASSERT_NO_FATAL_FAILURE(
      StartTaskForExtension(agent->id(), std::move(permissions)));

  // Window-scoped side panel for the same agent still gates.
  ASSERT_NO_FATAL_FAILURE(OpenWindowScopedPanel(*agent));
  EXPECT_EQ(net::ERR_ABORTED, NavigateFromApi(cross_origin_url));

  // Tab-scoped side panel for a different agent still gates.
  SidePanelUI::From(browser())->Close(
      SidePanelEntryHideReason::kSidePanelClosed,
      /*suppress_animations=*/true);
  ASSERT_NO_FATAL_FAILURE(OpenContextualPanel(*other_agent, tab));
  EXPECT_EQ(net::ERR_ABORTED, NavigateFromApi(cross_origin_url));
}

// Verifies that a tab bound to the active task agent's user-authorized
// `chrome.agent` co-browse pane bypasses origin gating for HTTP(S) navigations
// and redirects (including while backgrounded), still blocks non-HTTP(S)
// schemes, does not exempt other write tabs, re-engages gating when shadowed by
// another side panel entry, and resumes gating once the pane closes.
IN_PROC_BROWSER_TEST_F(AgentNavigationThrottleBrowserTest,
                       CobrowsePaneTabBypassesOriginGating) {
  const extensions::Extension* agent = LoadAgentExtension("Agent");
  ASSERT_TRUE(agent);

  const GURL start_url =
      embedded_test_server()->GetURL("start.example", "/empty.html");
  const GURL cross_origin_url =
      embedded_test_server()->GetURL("cross.example", "/empty.html");
  const GURL redirect_target_url =
      embedded_test_server()->GetURL("final.example", "/empty.html");
  const GURL redirect_url = embedded_test_server()->GetURL(
      "redirect.example", "/server-redirect?" + redirect_target_url.spec());
  const GURL background_nav_url =
      embedded_test_server()->GetURL("background.example", "/empty.html");
  const GURL shadowed_nav_url =
      embedded_test_server()->GetURL("shadowed.example", "/empty.html");
  const GURL resumed_nav_url =
      embedded_test_server()->GetURL("resumed.example", "/empty.html");
  const GURL blocked_after_close_url =
      embedded_test_server()->GetURL("closed.example", "/empty.html");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));
  tabs::TabInterface* tab1 = browser()->tab_strip_model()->GetActiveTab();
  content::WebContents* tab1_contents = tab1->GetContents();

  CreatePaneOptions pane_options;
  pane_options.url = GURL("chrome-extension://" + agent->id() + "/panel.html");
  pane_options.mode = AgentPaneMode::kCobrowse;
  pane_options.target_tabs = {tab1->GetHandle()};
  pane_options.initiated_by_user_gesture = true;
  auto pane = service()->GetPaneManager()->CreatePane(agent->id(),
                                                      std::move(pane_options));
  ASSERT_TRUE(pane.has_value()) << pane.error();
  ASSERT_TRUE(SidePanelUI::From(browser())->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntryId::kAgentPane)));

  // Add a second tab in the same task without a bound co-browse pane.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), start_url, ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  ASSERT_EQ(2, browser()->tab_strip_model()->count());
  tabs::TabInterface* tab2 = browser()->tab_strip_model()->GetTabAtIndex(1);
  content::WebContents* tab2_contents = tab2->GetContents();

  Agent::Conversation::Permissions permissions;
  permissions.allowed_write_tabs = {tab1->GetHandle(), tab2->GetHandle()};
  ASSERT_NO_FATAL_FAILURE(
      StartTaskForExtension(agent->id(), std::move(permissions)));

  // Active co-browse pane tab allows cross-origin HTTP(S) navigations and
  // redirects, while still blocking non-HTTP(S) schemes.
  EXPECT_EQ(net::OK, NavigateFromApi(tab1_contents, cross_origin_url));
  EXPECT_EQ(net::OK, NavigateFromApi(tab1_contents, redirect_url));
  EXPECT_EQ(redirect_target_url, tab1_contents->GetLastCommittedURL());
  EXPECT_EQ(net::ERR_ABORTED,
            NavigateFromApi(tab1_contents, GURL("chrome://version/")));

  // Switching to tab 2 leaves tab 1's co-browse pane bound while tab 2 remains
  // gated.
  browser()->tab_strip_model()->ActivateTabAt(1);
  EXPECT_EQ(net::OK, NavigateFromApi(tab1_contents, background_nav_url));
  EXPECT_EQ(net::ERR_ABORTED, NavigateFromApi(tab2_contents, cross_origin_url));

  // Switching back to tab 1 and shadowing `kAgentPane` with another side panel
  // entry re-enables gating while tab 1 is active AND stays gated if tab 1 is
  // subsequently backgrounded before `kAgentPane` is shown again.
  browser()->tab_strip_model()->ActivateTabAt(0);
  ASSERT_TRUE(SidePanelUI::From(browser())->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntryId::kAgentPane)));
  ASSERT_NO_FATAL_FAILURE(OpenWindowScopedPanel(*agent));
  EXPECT_EQ(net::ERR_ABORTED, NavigateFromApi(tab1_contents, shadowed_nav_url));

  browser()->tab_strip_model()->ActivateTabAt(1);
  EXPECT_EQ(net::ERR_ABORTED, NavigateFromApi(tab1_contents, shadowed_nav_url));

  // Re-activating tab 1 restores `kAgentPane` and its origin-gating exemption.
  browser()->tab_strip_model()->ActivateTabAt(0);
  ASSERT_TRUE(SidePanelUI::From(browser())->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntryId::kAgentPane)));
  EXPECT_EQ(net::OK, NavigateFromApi(tab1_contents, resumed_nav_url));

  // Starting an animated close immediately flips `IsDisplayingPane()` to false
  // while the pane is still closing and re-enables gating.
  SidePanelUI::From(browser())->Close(
      SidePanelEntryHideReason::kSidePanelClosed,
      /*suppress_animations=*/false);
  EXPECT_FALSE(AgentPaneHost::From(browser())->IsDisplayingPane(pane->pane_id));
  EXPECT_EQ(net::ERR_ABORTED,
            NavigateFromApi(tab1_contents, blocked_after_close_url));
}

// Verifies that programmatically docked (non-user-authorized) co-browse panes
// and another agent's co-browse pane do not bypass origin gating.
IN_PROC_BROWSER_TEST_F(AgentNavigationThrottleBrowserTest,
                       ProgrammaticOrOtherAgentCobrowsePaneStillGates) {
  const extensions::Extension* agent = LoadAgentExtension("Agent");
  const extensions::Extension* other_agent = LoadAgentExtension("Other Agent");
  ASSERT_TRUE(agent);
  ASSERT_TRUE(other_agent);

  const GURL start_url =
      embedded_test_server()->GetURL("start.example", "/empty.html");
  const GURL cross_origin_url =
      embedded_test_server()->GetURL("cross.example", "/empty.html");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));
  tabs::TabInterface* tab = browser()->tab_strip_model()->GetActiveTab();

  Agent::Conversation::Permissions permissions;
  permissions.allowed_write_tabs = {tab->GetHandle()};
  ASSERT_NO_FATAL_FAILURE(
      StartTaskForExtension(agent->id(), std::move(permissions)));

  // Programmatic co-browse pane without user gesture or CTA grant still gates.
  CreatePaneOptions programmatic_options;
  programmatic_options.url =
      GURL("chrome-extension://" + agent->id() + "/panel.html");
  programmatic_options.mode = AgentPaneMode::kCobrowse;
  programmatic_options.target_tabs = {tab->GetHandle()};
  programmatic_options.initiated_by_user_gesture = false;
  auto programmatic_pane = service()->GetPaneManager()->CreatePane(
      agent->id(), std::move(programmatic_options));
  ASSERT_TRUE(programmatic_pane.has_value()) << programmatic_pane.error();
  ASSERT_TRUE(SidePanelUI::From(browser())->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntryId::kAgentPane)));
  EXPECT_EQ(net::ERR_ABORTED, NavigateFromApi(cross_origin_url));
  ASSERT_TRUE(service()
                  ->GetPaneManager()
                  ->ClosePane(agent->id(), programmatic_pane->pane_id)
                  .has_value());

  // User-authorized co-browse pane belonging to another agent still gates.
  CreatePaneOptions other_options;
  other_options.url =
      GURL("chrome-extension://" + other_agent->id() + "/panel.html");
  other_options.mode = AgentPaneMode::kCobrowse;
  other_options.target_tabs = {tab->GetHandle()};
  other_options.initiated_by_user_gesture = true;
  auto other_pane = service()->GetPaneManager()->CreatePane(
      other_agent->id(), std::move(other_options));
  ASSERT_TRUE(other_pane.has_value()) << other_pane.error();
  ASSERT_TRUE(SidePanelUI::From(browser())->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntryId::kAgentPane)));
  EXPECT_EQ(net::ERR_ABORTED, NavigateFromApi(cross_origin_url));
}

class AgentNavigationThrottleDisabledBrowserTest
    : public AgentNavigationThrottleBrowserTest {
 protected:
  AgentNavigationThrottleDisabledBrowserTest() {
    disabled_feature_.InitAndDisableFeature(features::kAgentsOriginGating);
  }

 private:
  base::test::ScopedFeatureList disabled_feature_;
};

IN_PROC_BROWSER_TEST_F(AgentNavigationThrottleDisabledBrowserTest,
                       DoesNotGateWhenOriginGatingFeatureDisabled) {
  const GURL blocked_url =
      embedded_test_server()->GetURL("blocked.example", "/empty.html");

  Agent::Conversation::Permissions permissions;
  permissions.allowed_write_tabs = {active_tab_handle()};
  SetActiveTask(std::move(permissions));

  EXPECT_EQ(net::OK, NavigateFromApi(blocked_url));
  EXPECT_EQ(blocked_url, web_contents()->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(AgentNavigationThrottleDisabledBrowserTest,
                       CancelsMidNavigationRedirectAndResponseWhenPaused) {
  const GURL start_url =
      embedded_test_server()->GetURL("start.example", "/empty.html");
  const GURL target_url =
      embedded_test_server()->GetURL("target.example", "/empty.html");
  const GURL redirect_url = embedded_test_server()->GetURL(
      "other.example", "/server-redirect?" + target_url.spec());

  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  Agent::Conversation::Permissions permissions;
  permissions.allowed_write_tabs = {active_tab_handle()};
  SetActiveTask(std::move(permissions));

  // Pausing after start cancels a subsequent redirect even with gating off.
  content::TestNavigationManager redirect_nav(web_contents(), redirect_url);
  StartNavigationFromApi(redirect_url);
  ASSERT_TRUE(redirect_nav.WaitForRequestStart());
  ASSERT_TRUE(service()->PauseTabActuation(active_tab_handle()));
  redirect_nav.ResumeNavigation();
  EXPECT_FALSE(redirect_nav.WaitForRequestRedirected());
  ASSERT_TRUE(redirect_nav.WaitForNavigationFinished());
  EXPECT_FALSE(redirect_nav.was_committed());
  EXPECT_EQ(start_url, web_contents()->GetLastCommittedURL());

  ASSERT_TRUE(service()->ResumeTabActuation(active_tab_handle()));

  // Pausing after start also cancels a direct navigation before commit.
  content::TestNavigationManager response_nav(web_contents(), target_url);
  StartNavigationFromApi(target_url);
  ASSERT_TRUE(response_nav.WaitForRequestStart());
  ASSERT_TRUE(service()->PauseTabActuation(active_tab_handle()));
  response_nav.ResumeNavigation();
  EXPECT_FALSE(response_nav.WaitForResponse());
  ASSERT_TRUE(response_nav.WaitForNavigationFinished());
  EXPECT_FALSE(response_nav.was_committed());
  EXPECT_EQ(start_url, web_contents()->GetLastCommittedURL());
  EXPECT_FALSE(web_contents()->GetPrimaryMainFrame()->IsErrorDocument());
}

}  // namespace
}  // namespace agents
