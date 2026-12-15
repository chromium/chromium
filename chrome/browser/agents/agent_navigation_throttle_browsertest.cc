// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_navigation_throttle.h"

#include <utility>
#include <vector>

#include "base/test/scoped_feature_list.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/base/net_errors.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace agents {
namespace {

class AgentNavigationThrottleBrowserTest : public InProcessBrowserTest {
 protected:
  AgentNavigationThrottleBrowserTest() {
    feature_list_.InitWithFeatures(
        {features::kAgents, features::kAgentsOriginGating}, {});
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    InProcessBrowserTest::SetUpOnMainThread();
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

  net::Error NavigateWithTransition(const GURL& url,
                                    ui::PageTransition transition) {
    content::TestNavigationObserver observer(
        web_contents(), content::MessageLoopRunner::QuitMode::IMMEDIATE,
        /*ignore_uncommitted_navigations=*/false);
    content::NavigationController::LoadURLParams params(url);
    params.transition_type = transition;
    web_contents()->GetController().LoadURLWithParams(params);
    observer.Wait();
    return observer.last_net_error_code();
  }

  void StartNavigationFromApi(const GURL& url) {
    content::NavigationController::LoadURLParams params(url);
    params.transition_type = ui::PageTransitionFromInt(
        ui::PAGE_TRANSITION_TYPED | ui::PAGE_TRANSITION_FROM_API);
    web_contents()->GetController().LoadURLWithParams(params);
  }

  net::Error NavigateFromApi(const GURL& url) {
    return NavigateWithTransition(
        url, ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                       ui::PAGE_TRANSITION_FROM_API));
  }

 private:
  base::test::ScopedFeatureList feature_list_;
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
