// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_ORGANIZER_PANEL_TAB_GROUPS_ORGANIZER_PAGE_HANDLER_TEST_SUPPORT_H_
#define CHROME_BROWSER_UI_WEBUI_ORGANIZER_PANEL_TAB_GROUPS_ORGANIZER_PAGE_HANDLER_TEST_SUPPORT_H_

#include <cstddef>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "chrome/browser/ui/webui/organizer_panel/tab_groups.mojom.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"

namespace content {
class BrowserContext;
}  // namespace content

namespace tab_groups {
class TabGroupSyncService;
}  // namespace tab_groups

class FakeTabGroupsOrganizerPage
    : public organizer_panel::mojom::TabGroupsOrganizerPage {
 public:
  FakeTabGroupsOrganizerPage();
  ~FakeTabGroupsOrganizerPage() override;

  mojo::PendingRemote<organizer_panel::mojom::TabGroupsOrganizerPage>
  BindAndPassRemote();

  void TabGroupAdded(organizer_panel::mojom::TabGroupPtr tab_group) override;
  void TabGroupRemoved(const std::string& id) override;
  void TabGroupUpdated(organizer_panel::mojom::TabGroupPtr tab_group) override;

  void WaitForTabGroupAdded();
  void WaitForAddedCount(size_t count);
  void WaitForTabGroupRemoved();
  void WaitForRemovedCount(size_t count);
  void WaitForTabGroupUpdated();
  void WaitForUpdatedCount(size_t count);
  void FlushForTesting();

  const std::vector<organizer_panel::mojom::TabGroupPtr>& added_groups() const {
    return added_groups_;
  }
  const std::vector<std::string>& removed_group_ids() const {
    return removed_group_ids_;
  }
  const std::vector<organizer_panel::mojom::TabGroupPtr>& updated_groups()
      const {
    return updated_groups_;
  }

 private:
  mojo::Receiver<organizer_panel::mojom::TabGroupsOrganizerPage> receiver_{
      this};
  std::vector<organizer_panel::mojom::TabGroupPtr> added_groups_;
  std::vector<std::string> removed_group_ids_;
  std::vector<organizer_panel::mojom::TabGroupPtr> updated_groups_;
  base::OnceClosure added_quit_closure_;
  base::OnceClosure removed_quit_closure_;
  base::OnceClosure updated_quit_closure_;
  size_t expected_added_count_ = 0;
  size_t expected_removed_count_ = 0;
  size_t expected_updated_count_ = 0;
};

class TabGroupsOrganizerPageHandlerTestBase : public InProcessBrowserTest {
 public:
  TabGroupsOrganizerPageHandlerTestBase();
  ~TabGroupsOrganizerPageHandlerTestBase() override;

  tab_groups::TabGroupSyncService* sync_service();

  void SetUpOnMainThread() override;

 private:
  void RegisterFakeServices(content::BrowserContext* context);

  base::CallbackListSubscription dependency_manager_subscription_;
};

#endif  // CHROME_BROWSER_UI_WEBUI_ORGANIZER_PANEL_TAB_GROUPS_ORGANIZER_PAGE_HANDLER_TEST_SUPPORT_H_
