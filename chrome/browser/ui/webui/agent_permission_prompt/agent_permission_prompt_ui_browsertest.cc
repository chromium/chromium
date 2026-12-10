// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/agent_permission_prompt/agent_permission_prompt_ui.h"

#include <string>

#include "base/test/scoped_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {

class AgentPermissionPromptUIEnabledBrowserTest : public InProcessBrowserTest {
 public:
  AgentPermissionPromptUIEnabledBrowserTest() {
    feature_list_.InitAndEnableFeature(features::kAgents);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class AgentPermissionPromptUIDisabledBrowserTest : public InProcessBrowserTest {
 public:
  AgentPermissionPromptUIDisabledBrowserTest() {
    feature_list_.InitAndDisableFeature(features::kAgents);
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
