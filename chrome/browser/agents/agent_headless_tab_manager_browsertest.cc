// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_headless_tab_manager.h"

#include <memory>
#include <string>
#include <string_view>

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
#include "extensions/common/extension_id.h"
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

}  // namespace
}  // namespace agents
