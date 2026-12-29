// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_headless_tab_manager.h"

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/run_until.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/permissions/permission_request_manager.h"
#include "components/permissions/request_type.h"
#include "components/permissions/test/mock_permission_request.h"
#include "components/tabs/public/tab_interface.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/common/extension_id.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace agents {
namespace {

constexpr char kAgentId[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";

using AgentHeadlessTabManagerBrowserTest = InProcessBrowserTest;

IN_PROC_BROWSER_TEST_F(AgentHeadlessTabManagerBrowserTest,
                       AdoptRemovesModalDialogManagerAndSuppressesPermissions) {
  ASSERT_TRUE(AddTabAtIndex(1, GURL("about:blank"), ui::PAGE_TRANSITION_TYPED));
  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetTabAtIndex(1);
  ASSERT_NE(nullptr, tab);
  content::WebContents* web_contents = tab->GetContents();
  ASSERT_NE(nullptr, web_contents);
  ASSERT_NE(nullptr, web_modal::WebContentsModalDialogManager::FromWebContents(
                         web_contents));

  permissions::PermissionRequestManager* permission_manager =
      permissions::PermissionRequestManager::FromWebContents(web_contents);
  ASSERT_NE(nullptr, permission_manager);

  permissions::MockPermissionRequest::MockPermissionRequestState
      in_progress_state;
  permission_manager->AddRequest(
      web_contents->GetPrimaryMainFrame(),
      std::make_unique<permissions::MockPermissionRequest>(
          GURL("https://example.com"), permissions::RequestType::kNotifications,
          in_progress_state.GetWeakPtr()));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return permission_manager->IsRequestInProgress(); }));

  AgentHeadlessTabManager manager(
      browser()->GetProfile(),
      base::BindRepeating([](const extensions::ExtensionId&, std::string_view) {
        return true;
      }),
      base::BindRepeating([](const extensions::ExtensionId&, std::string_view,
                             tabs::TabHandle) { return true; }),
      base::DoNothing(), base::DoNothing(), base::DoNothing());

  auto adopted = manager.AdoptFromTab(kAgentId, "t1", tab->GetHandle());
  ASSERT_TRUE(adopted.has_value()) << adopted.error();
  EXPECT_EQ(nullptr, web_modal::WebContentsModalDialogManager::FromWebContents(
                         web_contents));
  EXPECT_TRUE(in_progress_state.cancelled);
  EXPECT_FALSE(permission_manager->IsRequestInProgress());

  permissions::MockPermissionRequest::MockPermissionRequestState
      suppressed_state;
  permission_manager->AddRequest(
      web_contents->GetPrimaryMainFrame(),
      std::make_unique<permissions::MockPermissionRequest>(
          GURL("https://example.com"), permissions::RequestType::kNotifications,
          suppressed_state.GetWeakPtr()));
  EXPECT_TRUE(suppressed_state.cancelled);
  EXPECT_FALSE(permission_manager->IsRequestInProgress());

  PromoteHeadlessTabOptions options;
  options.window = browser();
  auto promoted = manager.ToTab(kAgentId, adopted->id, options);
  ASSERT_TRUE(promoted.has_value()) << promoted.error();

  web_modal::WebContentsModalDialogManager* restored_dialog_manager =
      web_modal::WebContentsModalDialogManager::FromWebContents(web_contents);
  ASSERT_NE(nullptr, restored_dialog_manager);
  EXPECT_NE(nullptr, restored_dialog_manager->delegate());

  permissions::MockPermissionRequest::MockPermissionRequestState restored_state;
  permission_manager->AddRequest(
      web_contents->GetPrimaryMainFrame(),
      std::make_unique<permissions::MockPermissionRequest>(
          GURL("https://example.com"), permissions::RequestType::kNotifications,
          restored_state.GetWeakPtr()));
  EXPECT_FALSE(restored_state.cancelled);
}

IN_PROC_BROWSER_TEST_F(AgentHeadlessTabManagerBrowserTest,
                       WindowOpenLoadsSiblingHeadlessTab) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL opener_url = embedded_test_server()->GetURL("/title1.html");
  const GURL popup_url = embedded_test_server()->GetURL("/title2.html");
  const GURL noopener_url =
      embedded_test_server()->GetURL("/title2.html?noopener=1");

  AgentHeadlessTabManager manager(
      browser()->GetProfile(),
      base::BindRepeating([](const extensions::ExtensionId&, std::string_view) {
        return true;
      }),
      base::BindRepeating([](const extensions::ExtensionId&, std::string_view,
                             tabs::TabHandle) { return true; }),
      base::DoNothing(), base::DoNothing(), base::DoNothing());

  auto parent = manager.Create(kAgentId, "t1");
  ASSERT_TRUE(parent.has_value()) << parent.error();
  content::WebContents* parent_wc = manager.GetWebContents(parent->id);
  ASSERT_NE(nullptr, parent_wc);
  ASSERT_TRUE(content::NavigateToURL(parent_wc, opener_url));

  auto expect_sibling_loads = [&](const std::string& script,
                                  size_t expected_count,
                                  const GURL& expected_url) {
    ASSERT_TRUE(content::ExecJs(parent_wc, script));
    ASSERT_TRUE(base::test::RunUntil([&] {
      return manager.Query(kAgentId, "t1").size() == expected_count;
    }));
    const std::vector<AgentHeadlessTabInfo> tabs =
        manager.Query(kAgentId, "t1");
    content::WebContents* child_wc = manager.GetWebContents(tabs.back().id);
    ASSERT_NE(nullptr, child_wc);
    EXPECT_TRUE(child_wc->IsAudioMuted());
    ASSERT_TRUE(base::test::RunUntil([&] {
      return !child_wc->IsLoading() &&
             child_wc->GetLastCommittedURL() == expected_url;
    }));
    EXPECT_EQ(u"Title Of Awesomeness", child_wc->GetTitle());
  };

  expect_sibling_loads(
      content::JsReplace("window.open($1, '_blank');", popup_url.spec()), 2u,
      popup_url);
  expect_sibling_loads(
      content::JsReplace("window.open($1, '_blank', 'noopener');",
                         noopener_url.spec()),
      3u, noopener_url);
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
}

}  // namespace
}  // namespace agents
