// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/agent_permission_prompt/agent_permission_prompt_ui.h"

#include <string>
#include <utility>
#include <vector>

#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/unguessable_token.h"
#include "chrome/browser/agents/permissions/chrome_permission_prompt_state.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/webui/agent_permission_prompt/agent_permission_prompt.mojom.h"
#include "chrome/common/agents/permissions/mojom/chrome_permission.mojom.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace {

class AgentPermissionPromptUIEnabledBrowserTest : public InProcessBrowserTest {
 public:
  AgentPermissionPromptUIEnabledBrowserTest() {
    feature_list_.InitWithFeatures(
        {features::kAgents, features::kAgentsPermissionElement}, {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class AgentPermissionPromptUIDisabledBrowserTest : public InProcessBrowserTest {
 public:
  AgentPermissionPromptUIDisabledBrowserTest() {
    feature_list_.InitWithFeatures({features::kAgents},
                                   {features::kAgentsPermissionElement});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class AgentPermissionPromptUIAgentsDisabledBrowserTest
    : public InProcessBrowserTest {
 public:
  AgentPermissionPromptUIAgentsDisabledBrowserTest() {
    feature_list_.InitWithFeatures({features::kAgentsPermissionElement},
                                   {features::kAgents});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(AgentPermissionPromptUIEnabledBrowserTest,
                       LoadsPlaceholderPage) {
  AgentPermissionPromptUIConfig config;
  EXPECT_TRUE(config.IsWebUIEnabled(GetProfile()));
  EXPECT_FALSE(config.IsWebUIEnabled(nullptr));
  EXPECT_FALSE(config.IsWebUIEnabled(
      GetProfile()->GetPrimaryOTRProfile(/*create_if_needed=*/true)));

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(
      web_contents, GURL(chrome::kChromeUIAgentPermissionPromptURL)));
  EXPECT_FALSE(web_contents->GetPrimaryMainFrame()->IsErrorDocument());

  content::WebUI* web_ui = web_contents->GetWebUI();
  ASSERT_TRUE(web_ui);
  ASSERT_TRUE(web_ui->GetController());
  EXPECT_TRUE(web_ui->GetController()->GetAs<AgentPermissionPromptUI>());
  EXPECT_EQ("complete", content::EvalJs(web_contents, "document.readyState"));

  // Explicit /index.html also serves the placeholder document.
  ASSERT_TRUE(content::NavigateToURL(
      web_contents,
      GURL(std::string(chrome::kChromeUIAgentPermissionPromptURL) +
           "index.html")));
  EXPECT_FALSE(web_contents->GetPrimaryMainFrame()->IsErrorDocument());
  EXPECT_EQ("complete", content::EvalJs(web_contents, "document.readyState"));
}

class FakeAgentPermissionPromptPage
    : public agent_permission_prompt::mojom::Page {
 public:
  // agent_permission_prompt::mojom::Page:
  void OnPromptStateChanged(
      agent_permission_prompt::mojom::PromptStatePtr state) override {
    last_state_ = std::move(state);
    ++update_count_;
  }

  agent_permission_prompt::mojom::PromptStatePtr last_state_;
  int update_count_ = 0;
};

IN_PROC_BROWSER_TEST_F(AgentPermissionPromptUIEnabledBrowserTest,
                       PageHandlerBindsStateAndForwardsDecisions) {
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  const int tab_id = extensions::ExtensionTabUtil::GetTabId(web_contents);
  const base::UnguessableToken token = base::UnguessableToken::Create();
  agents::ChromePermissionPromptState::CreateForWebContents(web_contents,
                                                            token);
  auto* state =
      agents::ChromePermissionPromptState::FromWebContents(web_contents);
  ASSERT_TRUE(state);

  auto request = agents::mojom::ChromePermissionRequest::New();
  request->read_tab_ids = {tab_id};
  request->origins.push_back(url::Origin::Create(GURL("https://example.com")));
  state->UpdateRequest("ext-id", "Test Agent", std::move(request));

  ASSERT_TRUE(content::NavigateToURL(
      web_contents, GURL(chrome::kChromeUIAgentPermissionPromptURL)));

  ASSERT_TRUE(web_contents->GetWebUI());
  ASSERT_TRUE(web_contents->GetWebUI()->GetController());
  auto* ui = web_contents->GetWebUI()
                 ->GetController()
                 ->GetAs<AgentPermissionPromptUI>();
  ASSERT_TRUE(ui);

  mojo::Remote<agent_permission_prompt::mojom::PageHandlerFactory> factory;
  ui->BindInterface(factory.BindNewPipeAndPassReceiver());

  FakeAgentPermissionPromptPage page;
  mojo::Receiver<agent_permission_prompt::mojom::Page> page_receiver(&page);
  mojo::Remote<agent_permission_prompt::mojom::PageHandler> handler;
  factory->CreatePageHandler(page_receiver.BindNewPipeAndPassRemote(),
                             handler.BindNewPipeAndPassReceiver());

  base::test::TestFuture<agent_permission_prompt::mojom::PromptStatePtr>
      state_future;
  handler->GetState(state_future.GetCallback());
  const auto& prompt_state = state_future.Get();
  ASSERT_TRUE(prompt_state);
  EXPECT_EQ(prompt_state->request_id, 1u);
  EXPECT_EQ(prompt_state->requester, "Test Agent");
  ASSERT_EQ(prompt_state->read_tabs.size(), 1u);
  EXPECT_EQ(prompt_state->read_tabs[0]->tab_id, tab_id);
  ASSERT_EQ(prompt_state->origins.size(), 1u);
  EXPECT_EQ(prompt_state->origins[0]->origin, "https://example.com");
  EXPECT_EQ(prompt_state->origins[0]->display_label, "example.com");

  // Stale request_id is ignored.
  handler->Approve(/*request_id=*/999,
                   agent_permission_prompt::mojom::ApprovedPermissions::New());
  handler.FlushForTesting();
  EXPECT_EQ(state->last_decision(),
            agents::ChromePermissionPromptState::Decision::kNone);

  handler->SetPreferredSize(gfx::Size(320, 240));
  handler->Approve(prompt_state->request_id,
                   agent_permission_prompt::mojom::ApprovedPermissions::New());
  handler.FlushForTesting();
  EXPECT_EQ(state->preferred_overlay_size(), gfx::Size(320, 240));
  EXPECT_EQ(state->last_decision(),
            agents::ChromePermissionPromptState::Decision::kAllowed);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return page.last_state_ &&
           page.last_state_->last_decision ==
               agent_permission_prompt::mojom::Decision::kAllowed;
  }));

  // Repeat decision on the same request is ignored (single-shot).
  handler->Deny(prompt_state->request_id);
  handler.FlushForTesting();
  EXPECT_EQ(state->last_decision(),
            agents::ChromePermissionPromptState::Decision::kAllowed);

  // A new request bumps request_id and allows Deny().
  auto second_request = agents::mojom::ChromePermissionRequest::New();
  second_request->origins.push_back(
      url::Origin::Create(GURL("http://insecure.test")));
  state->UpdateRequest("ext-id", "Test Agent", std::move(second_request));
  ASSERT_EQ(state->request_id(), 2u);
  handler->Deny(/*request_id=*/1);
  handler.FlushForTesting();
  EXPECT_EQ(state->last_decision(),
            agents::ChromePermissionPromptState::Decision::kNone);
  handler->Deny(/*request_id=*/2);
  handler.FlushForTesting();
  EXPECT_EQ(state->last_decision(),
            agents::ChromePermissionPromptState::Decision::kDenied);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return page.last_state_ &&
           page.last_state_->last_decision ==
               agent_permission_prompt::mojom::Decision::kDenied;
  }));
}

IN_PROC_BROWSER_TEST_F(AgentPermissionPromptUIAgentsDisabledBrowserTest,
                       BlockedWhenAgentsFeatureDisabled) {
  AgentPermissionPromptUIConfig config;
  EXPECT_FALSE(config.IsWebUIEnabled(GetProfile()));
}

IN_PROC_BROWSER_TEST_F(AgentPermissionPromptUIEnabledBrowserTest,
                       FrontendRendersPromptAndHandlesAllowDeny) {
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  const int tab_id = extensions::ExtensionTabUtil::GetTabId(web_contents);
  const base::UnguessableToken token = base::UnguessableToken::Create();
  agents::ChromePermissionPromptState::CreateForWebContents(web_contents,
                                                            token);
  auto* state =
      agents::ChromePermissionPromptState::FromWebContents(web_contents);
  ASSERT_TRUE(state);

  auto request = agents::mojom::ChromePermissionRequest::New();
  request->actuate_tab_ids = {tab_id};
  request->origins.push_back(url::Origin::Create(GURL("https://example.com")));
  state->UpdateRequest("ext-id", "Test Agent", std::move(request));

  ASSERT_TRUE(content::NavigateToURL(
      web_contents, GURL(chrome::kChromeUIAgentPermissionPromptURL)));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(
               web_contents,
               "(() => {"
               "  const app = "
               "document.querySelector('agent-permission-prompt-app');"
               "  const sr = app && app.shadowRoot;"
               "  if (!sr) return false;"
               "  const title = "
               "sr.querySelector('#dialog-title')?.textContent?.trim();"
               "  const select = sr.querySelector('.mode-select')?.value;"
               "  const origin = "
               "sr.querySelector('.origin-label')?.textContent?.trim();"
               "  return title === 'Test Agent wants to' && select === "
               "'actuate' && origin === 'example.com';"
               "})()")
        .ExtractBool();
  }));

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !state->preferred_overlay_size().IsEmpty(); }));

  ASSERT_TRUE(
      content::ExecJs(web_contents,
                      "document.querySelector('agent-permission-prompt-app')"
                      "  .shadowRoot.querySelector('#allow-btn').click();"));
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return state->last_decision() ==
           agents::ChromePermissionPromptState::Decision::kAllowed;
  }));

  // Updating with a new request resets the decision, preserves http:// scheme,
  // and re-enables Deny.
  auto request2 = agents::mojom::ChromePermissionRequest::New();
  request2->origins.push_back(
      url::Origin::Create(GURL("http://insecure.test")));
  state->UpdateRequest("ext-id", "Test Agent", std::move(request2));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(
               web_contents,
               "(() => {"
               "  const sr = "
               "document.querySelector('agent-permission-prompt-app')?."
               "shadowRoot;"
               "  const origin = "
               "sr?.querySelector('.origin-label')?.textContent?.trim();"
               "  const denyBtn = sr?.querySelector('#deny-btn');"
               "  return origin === 'http://insecure.test' && Boolean(denyBtn) "
               "&& !denyBtn.disabled;"
               "})()")
        .ExtractBool();
  }));

  ASSERT_TRUE(
      content::ExecJs(web_contents,
                      "document.querySelector('agent-permission-prompt-app')"
                      "  .shadowRoot.querySelector('#deny-btn').click();"));
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return state->last_decision() ==
           agents::ChromePermissionPromptState::Decision::kDenied;
  }));
}

IN_PROC_BROWSER_TEST_F(AgentPermissionPromptUIDisabledBrowserTest,
                       BlockedWhenFeatureDisabled) {
  AgentPermissionPromptUIConfig config;
  EXPECT_FALSE(config.IsWebUIEnabled(GetProfile()));

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  EXPECT_FALSE(content::NavigateToURL(
      web_contents, GURL(chrome::kChromeUIAgentPermissionPromptURL)));
  EXPECT_TRUE(web_contents->GetPrimaryMainFrame()->IsErrorDocument());
  EXPECT_EQ(nullptr, web_contents->GetWebUI());
}

}  // namespace
