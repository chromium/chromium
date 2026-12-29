// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_navigation_throttle.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_navigation_review.h"
#include "chrome/browser/agents/agent_pane_host.h"
#include "chrome/browser/agents/agent_pane_manager.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/extensions/api/side_panel/side_panel_api.h"
#include "chrome/browser/extensions/api/tabs/tabs_api.h"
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
#include "extensions/test/extension_test_message_listener.h"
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

  net::Error NavigateViaTabsUpdate(const extensions::Extension& ext,
                                   content::WebContents* contents,
                                   const GURL& url) {
    content::TestNavigationObserver observer(
        contents, content::MessageLoopRunner::QuitMode::IMMEDIATE,
        /*ignore_uncommitted_navigations=*/false);
    const int tab_id = extensions::ExtensionTabUtil::GetTabId(contents);
    auto fn = base::MakeRefCounted<extensions::TabsUpdateFunction>();
    fn->set_extension(&ext);
    if (!extensions::api_test_utils::RunFunction(
            fn,
            base::StringPrintf(R"([%d, {"url": "%s"}])", tab_id,
                               url.spec().c_str()),
            profile())) {
      // Synchronous throttle cancellation (e.g. while actuation is paused)
      // causes `TabsUpdateFunction` to return "Navigation rejected.".
      EXPECT_EQ("Navigation rejected.", fn->GetError());
      return net::ERR_ABORTED;
    }
    observer.Wait();
    return observer.last_net_error_code();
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

IN_PROC_BROWSER_TEST_F(AgentNavigationThrottleBrowserTest,
                       ProfileOriginSettingsOverrideApiAndRendererNavigations) {
  const GURL start_url =
      embedded_test_server()->GetURL("start.example", "/empty.html");
  const GURL always_allowed_url =
      embedded_test_server()->GetURL("always-allowed.example", "/empty.html");
  const GURL always_disallowed_url = embedded_test_server()->GetURL(
      "always-disallowed.example", "/empty.html");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  ASSERT_TRUE(prefs::AddAlwaysAllowedOrigin(
      prefs, url::Origin::Create(always_allowed_url)));
  ASSERT_TRUE(prefs::AddAlwaysDisallowedOrigin(
      prefs, url::Origin::Create(always_disallowed_url)));

  Agent::Conversation::Permissions permissions;
  permissions.allowed_write_tabs = {active_tab_handle()};
  SetActiveTask(std::move(permissions));

  // Always-allowed origin bypasses gating even without auto-approve.
  EXPECT_EQ(net::OK, NavigateFromApi(always_allowed_url));
  EXPECT_EQ(always_allowed_url, web_contents()->GetLastCommittedURL());

  // With auto-approve disabled, always-disallowed blocks both API and renderer
  // navigations.
  EXPECT_EQ(net::ERR_ABORTED, NavigateFromApi(always_disallowed_url));
  EXPECT_FALSE(content::NavigateToURLFromRenderer(web_contents(),
                                                  always_disallowed_url));
  EXPECT_EQ(always_allowed_url, web_contents()->GetLastCommittedURL());

  // For now, auto-approve (YOLO) mode overrides always-disallowed origins.
  service()->SetAutoApprovePermissions(true);
  EXPECT_EQ(net::OK, NavigateFromApi(always_disallowed_url));
  EXPECT_EQ(always_disallowed_url, web_contents()->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(AgentNavigationThrottleBrowserTest,
                       PerAgentOriginSettingsRespectHigherLayers) {
  const GURL start_url =
      embedded_test_server()->GetURL("start.example", "/empty.html");
  const GURL agent_allowed_url =
      embedded_test_server()->GetURL("agent-allowed.example", "/empty.html");
  const GURL agent_disallowed_url =
      embedded_test_server()->GetURL("agent-disallowed.example", "/empty.html");
  const GURL chrome_denied_url =
      embedded_test_server()->GetURL("chrome-denied.example", "/empty.html");
  const GURL policy_denied_url =
      embedded_test_server()->GetURL("policy-denied.example", "/empty.html");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  Agent::Conversation::Permissions permissions;
  permissions.allowed_write_tabs = {active_tab_handle()};
  SetActiveTask(std::move(permissions));

  ASSERT_TRUE(service()->SetAgentOriginSettings(
      "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
      std::vector<url::Origin>{url::Origin::Create(agent_allowed_url),
                               url::Origin::Create(chrome_denied_url),
                               url::Origin::Create(policy_denied_url)},
      std::vector<url::Origin>{url::Origin::Create(agent_disallowed_url)}));
  service()->SetEnterprisePolicyDisallowedOriginsForTesting(
      {url::Origin::Create(policy_denied_url)});
  service()->SetChromeNavigationPolicyCallbackForTesting(
      base::BindLambdaForTesting(
          [&](const NavigationReviewRequest& req,
              base::OnceCallback<void(NavigationReviewDecision)> cb) {
            if (url::Origin::Create(req.destination_url) ==
                url::Origin::Create(chrome_denied_url)) {
              std::move(cb).Run(NavigationReviewDecision::kDeny);
              return;
            }
            std::move(cb).Run(NavigationReviewDecision::kAllow);
          }));

  // Enterprise policy, Chrome policy, and per-agent disallow all block.
  EXPECT_EQ(net::ERR_ABORTED, NavigateFromApi(policy_denied_url));
  EXPECT_EQ(net::ERR_ABORTED, NavigateFromApi(chrome_denied_url));
  EXPECT_EQ(net::ERR_ABORTED, NavigateFromApi(agent_disallowed_url));
  EXPECT_EQ(start_url, web_contents()->GetLastCommittedURL());

  // Per-agent always-allowed permits navigation once Chrome policy allows.
  EXPECT_EQ(net::OK, NavigateFromApi(agent_allowed_url));
  EXPECT_EQ(agent_allowed_url, web_contents()->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(AgentNavigationThrottleBrowserTest,
                       ChromePolicyStubDenyAndPromptGateNavigations) {
  const GURL start_url =
      embedded_test_server()->GetURL("start.example", "/empty.html");
  const GURL denied_url =
      embedded_test_server()->GetURL("policy-deny.example", "/empty.html");
  const GURL prompt_allow_url =
      embedded_test_server()->GetURL("policy-prompt-ok.example", "/empty.html");
  const GURL prompt_deny_url =
      embedded_test_server()->GetURL("policy-prompt-no.example", "/empty.html");
  const GURL omnibox_url =
      embedded_test_server()->GetURL("omnibox.example", "/empty.html");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  Agent::Conversation::Permissions permissions;
  permissions.allowed_write_tabs = {active_tab_handle()};
  SetActiveTask(std::move(permissions));

  int policy_calls = 0;
  service()->SetChromeNavigationPolicyCallbackForTesting(
      base::BindLambdaForTesting(
          [&](const NavigationReviewRequest& request,
              base::OnceCallback<void(NavigationReviewDecision)> callback) {
            ++policy_calls;
            const std::string_view host = request.destination_url.host();
            if (host == "policy-deny.example") {
              std::move(callback).Run(NavigationReviewDecision::kDeny);
            } else if (host == "policy-prompt-ok.example" ||
                       host == "policy-prompt-no.example") {
              std::move(callback).Run(NavigationReviewDecision::kPrompt);
            } else {
              std::move(callback).Run(NavigationReviewDecision::kAllow);
            }
          }));

  service()->SetNavigationPermissionBannerCallback(
      base::BindLambdaForTesting([&](const NavigationReviewRequest& request,
                                     base::OnceCallback<void(bool)> callback) {
        std::move(callback).Run(request.destination_url.host() ==
                                "policy-prompt-ok.example");
        return base::OnceClosure();
      }));

  // Chrome policy deny blocks both API and renderer navigations.
  EXPECT_EQ(net::ERR_ABORTED, NavigateFromApi(denied_url));
  EXPECT_FALSE(content::NavigateToURLFromRenderer(web_contents(), denied_url));

  // Chrome policy prompt denies when banner returns false.
  EXPECT_FALSE(
      content::NavigateToURLFromRenderer(web_contents(), prompt_deny_url));

  // Chrome policy prompt allows when banner returns true and caches kUser
  // provenance on the active task.
  EXPECT_TRUE(
      content::NavigateToURLFromRenderer(web_contents(), prompt_allow_url));
  EXPECT_EQ(prompt_allow_url, web_contents()->GetLastCommittedURL());

  const int calls_after_prompt = policy_calls;
  EXPECT_EQ(net::OK, NavigateFromApi(embedded_test_server()->GetURL(
                         "policy-prompt-ok.example", "/empty.html?again=1")));
  EXPECT_EQ(calls_after_prompt, policy_calls);

  // Explicit omnibox navigation bypasses the throttle completely.
  EXPECT_EQ(net::OK,
            NavigateWithTransition(omnibox_url,
                                   ui::PageTransitionFromInt(
                                       ui::PAGE_TRANSITION_TYPED |
                                       ui::PAGE_TRANSITION_FROM_ADDRESS_BAR)));
  EXPECT_EQ(calls_after_prompt, policy_calls);
}

IN_PROC_BROWSER_TEST_F(
    AgentNavigationThrottleBrowserTest,
    AgentSelfCriticReviewsApiRendererAndRedirectNavigations) {
  ExtensionTestMessageListener ready_listener("critic-ready");
  auto dir = std::make_unique<extensions::TestExtensionDir>();
  dir->WriteManifest(R"({
    "name": "Self Critic Agent",
    "version": "1.0",
    "manifest_version": 3,
    "background": {"service_worker": "background.js"},
    "agent": {}
  })");
  dir->WriteFile(FILE_PATH_LITERAL("background.js"), R"(
    chrome.agent.onNavigationReviewRequested.addListener((request) => {
      const url = new URL(request.url);
      let decision = 'deny';
      if (url.hostname === 'critic-allow.example' && request.isApiInitiated) {
        decision = 'allow';
      } else if (url.hostname === 'critic-prompt-ok.example' ||
                 url.hostname === 'critic-prompt-no.example') {
        decision = 'prompt';
      } else if (url.hostname === 'redirect-deny.example' &&
                 request.isRedirect && request.isApiInitiated) {
        decision = 'deny';
      }
      chrome.agent.respondToNavigationReview(request.requestId, decision);
    });
    chrome.test.sendMessage('critic-ready');
  )");
  const extensions::Extension* ext = LoadExtension(dir->UnpackedPath());
  ASSERT_TRUE(ext);
  ASSERT_TRUE(ready_listener.WaitUntilSatisfied());

  const GURL start_url =
      embedded_test_server()->GetURL("start.example", "/empty.html");
  const GURL allow_url =
      embedded_test_server()->GetURL("critic-allow.example", "/empty.html");
  const GURL deny_url =
      embedded_test_server()->GetURL("critic-deny.example", "/empty.html");
  const GURL prompt_ok_url =
      embedded_test_server()->GetURL("critic-prompt-ok.example", "/empty.html");
  const GURL prompt_no_url =
      embedded_test_server()->GetURL("critic-prompt-no.example", "/empty.html");
  const GURL redirect_target =
      embedded_test_server()->GetURL("redirect-deny.example", "/empty.html");
  const GURL redirect_url = embedded_test_server()->GetURL(
      "critic-allow.example", "/server-redirect?" + redirect_target.spec());

  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  Agent::Conversation::Permissions permissions;
  permissions.allowed_write_tabs = {active_tab_handle()};
  ASSERT_NO_FATAL_FAILURE(
      StartTaskForExtension(ext->id(), std::move(permissions)));

  int banner_calls = 0;
  service()->SetNavigationPermissionBannerCallback(
      base::BindLambdaForTesting([&](const NavigationReviewRequest& request,
                                     base::OnceCallback<void(bool)> callback) {
        ++banner_calls;
        std::move(callback).Run(request.destination_url.host() ==
                                "critic-prompt-ok.example");
        return base::OnceClosure();
      }));

  // 1) Self-critic "allow" permits API navigation and grants kAgent origin.
  EXPECT_EQ(net::OK, NavigateFromApi(allow_url));
  EXPECT_EQ(allow_url, web_contents()->GetLastCommittedURL());

  // 2) Self-critic "deny" blocks renderer-initiated navigation.
  EXPECT_FALSE(content::NavigateToURLFromRenderer(web_contents(), deny_url));
  EXPECT_EQ(allow_url, web_contents()->GetLastCommittedURL());

  // 3) Self-critic "prompt" triggers Chrome permission banner stub.
  EXPECT_EQ(net::ERR_ABORTED, NavigateFromApi(prompt_no_url));
  EXPECT_EQ(1, banner_calls);
  EXPECT_TRUE(
      content::NavigateToURLFromRenderer(web_contents(), prompt_ok_url));
  EXPECT_EQ(2, banner_calls);
  EXPECT_EQ(prompt_ok_url, web_contents()->GetLastCommittedURL());

  // 4) Server redirect from allowed origin to denied origin is caught by
  // self-critic with `isRedirect: true`.
  EXPECT_EQ(net::ERR_ABORTED, NavigateFromApi(redirect_url));
  EXPECT_EQ(prompt_ok_url, web_contents()->GetLastCommittedURL());

  // 5) Verify provenance recorded in `GetTaskAllowedOrigins()`.
  std::optional<std::vector<AllowedOriginEntry>> allowed =
      service()->GetTaskAllowedOrigins(ext->id(), "conv-1");
  ASSERT_TRUE(allowed.has_value());
  ASSERT_EQ(2u, allowed->size());
  EXPECT_EQ(url::Origin::Create(allow_url), (*allowed)[0].origin);
  EXPECT_EQ(OriginPermissionSource::kAgent, (*allowed)[0].granted_by);
  EXPECT_EQ(url::Origin::Create(prompt_ok_url), (*allowed)[1].origin);
  EXPECT_EQ(OriginPermissionSource::kUser, (*allowed)[1].granted_by);

  // 6) Pausing actuation lets user renderer navigations proceed even to
  // origins the self-critic would deny.
  ASSERT_TRUE(service()->PauseTabActuation(active_tab_handle()));
  EXPECT_TRUE(content::NavigateToURLFromRenderer(web_contents(), deny_url));
  EXPECT_EQ(deny_url, web_contents()->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(AgentNavigationThrottleBrowserTest,
                       StoppingTaskBeforeRedirectDoesNotBlockPlainUserTab) {
  const GURL start_url =
      embedded_test_server()->GetURL("start.example", "/empty.html");
  const GURL disallowed_target = embedded_test_server()->GetURL(
      "always-disallowed.example", "/empty.html");
  const GURL redirect_url = embedded_test_server()->GetURL(
      "start.example", "/server-redirect?" + disallowed_target.spec());

  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  ASSERT_TRUE(prefs::AddAlwaysDisallowedOrigin(
      prefs, url::Origin::Create(disallowed_target)));

  Agent::Conversation::Permissions permissions;
  permissions.allowed_write_tabs = {active_tab_handle()};
  SetActiveTask(std::move(permissions));

  // Start a renderer-initiated navigation while the task owns the tab, then
  // stop the task before the server redirect to an always-disallowed origin.
  content::TestNavigationManager nav(web_contents(), redirect_url);
  EXPECT_TRUE(content::ExecJs(
      web_contents(),
      content::JsReplace("window.location.href = $1;", redirect_url.spec())));
  ASSERT_TRUE(nav.WaitForRequestStart());
  ASSERT_TRUE(
      service()->StopTask("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "conv-1"));
  nav.ResumeNavigation();
  ASSERT_TRUE(nav.WaitForNavigationFinished());
  EXPECT_TRUE(nav.was_committed());
  EXPECT_EQ(disallowed_target, web_contents()->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(
    AgentNavigationThrottleBrowserTest,
    ChromeTabsUpdateSetsIsApiInitiatedAndGatesWhenPausedOrNoListener) {
  const GURL start_url =
      embedded_test_server()->GetURL("start.example", "/empty.html");
  const GURL allow_url = embedded_test_server()->GetURL(
      "tabs-update-allow.example", "/empty.html");
  const GURL allow_url_2 = embedded_test_server()->GetURL(
      "tabs-update-allow-2.example", "/empty.html");
  const GURL deny_url =
      embedded_test_server()->GetURL("tabs-update-deny.example", "/empty.html");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  // 1) With no self-critic listener registered, `chrome.tabs.update()` is
  // treated as API-initiated (despite also being renderer-initiated) and
  // blocked rather than taking the non-API fallback.
  const extensions::Extension* no_listener_ext =
      LoadAgentExtension("No Listener Agent");
  ASSERT_TRUE(no_listener_ext);
  {
    Agent::Conversation::Permissions permissions;
    permissions.allowed_write_tabs = {active_tab_handle()};
    ASSERT_NO_FATAL_FAILURE(
        StartTaskForExtension(no_listener_ext->id(), std::move(permissions)));
  }
  EXPECT_EQ(net::ERR_ABORTED,
            NavigateViaTabsUpdate(*no_listener_ext, web_contents(), deny_url));
  EXPECT_EQ(start_url, web_contents()->GetLastCommittedURL());
  ASSERT_TRUE(service()->StopTask(no_listener_ext->id(), "conv-1"));

  // 2) With a self-critic listener, `chrome.tabs.update()` arrives with
  // `isApiInitiated === true` and is blocked while actuation is paused.
  ExtensionTestMessageListener ready_listener("tabs-update-critic-ready");
  auto dir = std::make_unique<extensions::TestExtensionDir>();
  dir->WriteManifest(R"({
    "name": "Tabs Update Critic Agent",
    "version": "1.0",
    "manifest_version": 3,
    "permissions": ["tabs"],
    "background": {"service_worker": "background.js"},
    "agent": {}
  })");
  dir->WriteFile(FILE_PATH_LITERAL("background.js"), R"(
    chrome.agent.onNavigationReviewRequested.addListener((request) => {
      const url = new URL(request.url);
      const allow = request.isApiInitiated === true &&
          (url.hostname === 'tabs-update-allow.example' ||
           url.hostname === 'tabs-update-allow-2.example');
      chrome.agent.respondToNavigationReview(
          request.requestId, allow ? 'allow' : 'deny');
    });
    chrome.test.sendMessage('tabs-update-critic-ready');
  )");
  const extensions::Extension* critic_ext = LoadExtension(dir->UnpackedPath());
  ASSERT_TRUE(critic_ext);
  ASSERT_TRUE(ready_listener.WaitUntilSatisfied());

  {
    Agent::Conversation::Permissions permissions;
    permissions.allowed_write_tabs = {active_tab_handle()};
    ASSERT_NO_FATAL_FAILURE(
        StartTaskForExtension(critic_ext->id(), std::move(permissions)));
  }

  EXPECT_EQ(net::OK,
            NavigateViaTabsUpdate(*critic_ext, web_contents(), allow_url));
  EXPECT_EQ(allow_url, web_contents()->GetLastCommittedURL());

  EXPECT_EQ(net::ERR_ABORTED,
            NavigateViaTabsUpdate(*critic_ext, web_contents(), deny_url));
  EXPECT_EQ(allow_url, web_contents()->GetLastCommittedURL());

  // Pausing actuation blocks `chrome.tabs.update()` while still allowing
  // regular user renderer navigations.
  ASSERT_TRUE(service()->PauseTabActuation(active_tab_handle()));
  EXPECT_EQ(net::ERR_ABORTED,
            NavigateViaTabsUpdate(*critic_ext, web_contents(), allow_url_2));
  EXPECT_EQ(allow_url, web_contents()->GetLastCommittedURL());
  EXPECT_TRUE(content::NavigateToURLFromRenderer(web_contents(), deny_url));
  EXPECT_EQ(deny_url, web_contents()->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(
    AgentNavigationThrottleBrowserTest,
    CobrowseSidePanelAndPaneInvokeChromePolicyAndSelfCritic) {
  ExtensionTestMessageListener ready_listener("cobrowse-critic-ready");
  auto dir = std::make_unique<extensions::TestExtensionDir>();
  dir->WriteManifest(R"({
    "name": "Cobrowse Critic Agent",
    "version": "1.0",
    "manifest_version": 3,
    "permissions": ["sidePanel"],
    "background": {"service_worker": "background.js"},
    "agent": {}
  })");
  dir->WriteFile(FILE_PATH_LITERAL("panel.html"), "<!doctype html>panel");
  dir->WriteFile(FILE_PATH_LITERAL("background.js"), R"(
    chrome.agent.onNavigationReviewRequested.addListener((request) => {
      const url = new URL(request.url);
      const allow = url.hostname === 'critic-allow.example' ||
                    url.hostname === 'critic-allow-2.example';
      chrome.agent.respondToNavigationReview(
          request.requestId, allow ? 'allow' : 'deny');
    });
    chrome.test.sendMessage('cobrowse-critic-ready');
  )");
  const extensions::Extension* ext = LoadExtension(dir->UnpackedPath());
  ASSERT_TRUE(ext);
  ASSERT_TRUE(ready_listener.WaitUntilSatisfied());

  const GURL start_url =
      embedded_test_server()->GetURL("start.example", "/empty.html");
  const GURL policy_deny_url =
      embedded_test_server()->GetURL("policy-deny.example", "/empty.html");
  const GURL critic_deny_url =
      embedded_test_server()->GetURL("critic-deny.example", "/empty.html");
  const GURL critic_allow_url =
      embedded_test_server()->GetURL("critic-allow.example", "/empty.html");
  const GURL critic_allow_url_2 =
      embedded_test_server()->GetURL("critic-allow-2.example", "/empty.html");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));
  tabs::TabInterface* tab = browser()->tab_strip_model()->GetActiveTab();

  Agent::Conversation::Permissions permissions;
  permissions.allowed_write_tabs = {tab->GetHandle()};
  ASSERT_NO_FATAL_FAILURE(
      StartTaskForExtension(ext->id(), std::move(permissions)));

  int policy_calls = 0;
  service()->SetChromeNavigationPolicyCallbackForTesting(
      base::BindLambdaForTesting(
          [&](const NavigationReviewRequest& request,
              base::OnceCallback<void(NavigationReviewDecision)> callback) {
            ++policy_calls;
            std::move(callback).Run(request.destination_url.host() ==
                                            "policy-deny.example"
                                        ? NavigationReviewDecision::kDeny
                                        : NavigationReviewDecision::kAllow);
          }));

  // 1) Legacy tab-scoped side panel does NOT bypass Chrome policy or the
  // agent self-critic when registered.
  ASSERT_NO_FATAL_FAILURE(OpenContextualPanel(*ext, tab));
  EXPECT_EQ(net::ERR_ABORTED, NavigateFromApi(policy_deny_url));
  EXPECT_EQ(1, policy_calls);
  EXPECT_EQ(net::ERR_ABORTED, NavigateFromApi(critic_deny_url));
  EXPECT_EQ(2, policy_calls);
  EXPECT_EQ(net::OK, NavigateFromApi(critic_allow_url));
  EXPECT_EQ(3, policy_calls);

  // 2) User-authorized `chrome.agent` co-browse pane also invokes Chrome
  // policy and the agent self-critic rather than bypassing them.
  SidePanelUI::From(browser())->Close(
      SidePanelEntryHideReason::kSidePanelClosed,
      /*suppress_animations=*/true);
  CreatePaneOptions pane_options;
  pane_options.url = GURL("chrome-extension://" + ext->id() + "/panel.html");
  pane_options.mode = AgentPaneMode::kCobrowse;
  pane_options.target_tabs = {tab->GetHandle()};
  pane_options.initiated_by_user_gesture = true;
  auto pane = service()->GetPaneManager()->CreatePane(ext->id(),
                                                      std::move(pane_options));
  ASSERT_TRUE(pane.has_value()) << pane.error();
  ASSERT_TRUE(SidePanelUI::From(browser())->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntryId::kAgentPane)));

  EXPECT_EQ(net::ERR_ABORTED, NavigateFromApi(policy_deny_url));
  EXPECT_EQ(4, policy_calls);
  EXPECT_EQ(net::ERR_ABORTED, NavigateFromApi(critic_deny_url));
  EXPECT_EQ(5, policy_calls);
  EXPECT_EQ(net::OK, NavigateFromApi(critic_allow_url_2));
  EXPECT_EQ(6, policy_calls);
}

IN_PROC_BROWSER_TEST_F(AgentNavigationThrottleBrowserTest,
                       V4TasksNavigationReview) {
  ExtensionTestMessageListener ready_listener("v4-critic-ready");
  auto dir = std::make_unique<extensions::TestExtensionDir>();
  dir->WriteManifest(R"({
    "name": "V4 Critic Agent",
    "version": "1.0",
    "manifest_version": 3,
    "background": {"service_worker": "background.js"},
    "agent": {}
  })");
  dir->WriteFile(FILE_PATH_LITERAL("background.js"), R"(
    const seen = [];
    // Legacy listener must be skipped when a v4 listener is registered.
    chrome.agent.onNavigationReviewRequested.addListener(() => {
      seen.push('legacy');
    });
    chrome.agent.tasks.onNavigationReviewRequested.addListener((request) => {
      const host = new URL(request.url).hostname;
      seen.push(`${host}:${request.initiator}`);
      const allow =
          request.taskId === 'conv-1' &&
          request.initiator === 'agent' &&
          host === 'v4-allow.example';
      chrome.agent.tasks.respondToNavigationReview(
          request.requestId, allow ? 'allow' : 'deny');
      if (host === 'script-deny.example') {
        chrome.test.sendMessage(`seen:${seen.join(',')}`);
      }
    });
    chrome.test.sendMessage('v4-critic-ready');
  )");
  const extensions::Extension* ext = LoadExtension(dir->UnpackedPath());
  ASSERT_TRUE(ext);
  ASSERT_TRUE(ready_listener.WaitUntilSatisfied());

  const GURL start_url =
      embedded_test_server()->GetURL("start.example", "/empty.html");
  const GURL allow_url =
      embedded_test_server()->GetURL("v4-allow.example", "/empty.html");
  const GURL deny_url =
      embedded_test_server()->GetURL("v4-deny.example", "/empty.html");
  const GURL script_deny_url =
      embedded_test_server()->GetURL("script-deny.example", "/empty.html");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  Agent::Conversation::Permissions permissions;
  permissions.allowed_write_tabs = {active_tab_handle()};
  ASSERT_NO_FATAL_FAILURE(
      StartTaskForExtension(ext->id(), std::move(permissions)));

  // V4 listener receives taskId + initiator='agent' and can allow/deny.
  EXPECT_EQ(net::OK, NavigateFromApi(allow_url));
  EXPECT_EQ(allow_url, web_contents()->GetLastCommittedURL());
  EXPECT_EQ(net::ERR_ABORTED, NavigateFromApi(deny_url));
  EXPECT_EQ(allow_url, web_contents()->GetLastCommittedURL());

  // Non-gesture page navigations report initiator='page' and can be denied.
  ExtensionTestMessageListener seen_listener(
      "seen:v4-allow.example:agent,v4-deny.example:agent,"
      "script-deny.example:page");
  EXPECT_FALSE(content::NavigateToURLFromRendererWithoutUserGesture(
      web_contents(), script_deny_url));
  EXPECT_TRUE(seen_listener.WaitUntilSatisfied());
  EXPECT_EQ(allow_url, web_contents()->GetLastCommittedURL());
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
