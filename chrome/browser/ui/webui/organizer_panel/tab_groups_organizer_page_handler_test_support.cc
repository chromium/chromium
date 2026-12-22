// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/organizer_panel/tab_groups_organizer_page_handler_test_support.h"

#include <utility>

#include "base/run_loop.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/tab_group_sync_service_initialized_observer.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "testing/gtest/include/gtest/gtest.h"

FakeTabGroupsOrganizerPage::FakeTabGroupsOrganizerPage() = default;
FakeTabGroupsOrganizerPage::~FakeTabGroupsOrganizerPage() = default;

mojo::PendingRemote<organizer_panel::mojom::TabGroupsOrganizerPage>
FakeTabGroupsOrganizerPage::BindAndPassRemote() {
  return receiver_.BindNewPipeAndPassRemote();
}

void FakeTabGroupsOrganizerPage::TabGroupAdded(
    organizer_panel::mojom::TabGroupPtr tab_group) {
  added_groups_.push_back(std::move(tab_group));
  if (added_quit_closure_ && added_groups_.size() >= expected_added_count_) {
    std::move(added_quit_closure_).Run();
  }
}

void FakeTabGroupsOrganizerPage::TabGroupRemoved(const std::string& id) {
  removed_group_ids_.push_back(id);
  if (removed_quit_closure_ &&
      removed_group_ids_.size() >= expected_removed_count_) {
    std::move(removed_quit_closure_).Run();
  }
}

void FakeTabGroupsOrganizerPage::TabGroupUpdated(
    organizer_panel::mojom::TabGroupPtr tab_group) {
  updated_groups_.push_back(std::move(tab_group));
  if (updated_quit_closure_ &&
      updated_groups_.size() >= expected_updated_count_) {
    std::move(updated_quit_closure_).Run();
  }
}

void FakeTabGroupsOrganizerPage::WaitForTabGroupAdded() {
  WaitForAddedCount(added_groups_.size() + 1);
}

void FakeTabGroupsOrganizerPage::WaitForAddedCount(size_t count) {
  if (added_groups_.size() >= count) {
    return;
  }
  expected_added_count_ = count;
  base::RunLoop run_loop;
  added_quit_closure_ = run_loop.QuitClosure();
  run_loop.Run();
}

void FakeTabGroupsOrganizerPage::WaitForTabGroupRemoved() {
  WaitForRemovedCount(removed_group_ids_.size() + 1);
}

void FakeTabGroupsOrganizerPage::WaitForRemovedCount(size_t count) {
  if (removed_group_ids_.size() >= count) {
    return;
  }
  expected_removed_count_ = count;
  base::RunLoop run_loop;
  removed_quit_closure_ = run_loop.QuitClosure();
  run_loop.Run();
}

void FakeTabGroupsOrganizerPage::WaitForTabGroupUpdated() {
  WaitForUpdatedCount(updated_groups_.size() + 1);
}

void FakeTabGroupsOrganizerPage::WaitForUpdatedCount(size_t count) {
  if (updated_groups_.size() >= count) {
    return;
  }
  expected_updated_count_ = count;
  base::RunLoop run_loop;
  updated_quit_closure_ = run_loop.QuitClosure();
  run_loop.Run();
}

void FakeTabGroupsOrganizerPage::FlushForTesting() {
  receiver_.FlushForTesting();
}

TabGroupsOrganizerPageHandlerTestBase::TabGroupsOrganizerPageHandlerTestBase() =
    default;

TabGroupsOrganizerPageHandlerTestBase::
    ~TabGroupsOrganizerPageHandlerTestBase() = default;

tab_groups::TabGroupSyncService*
TabGroupsOrganizerPageHandlerTestBase::sync_service() {
  return tab_groups::TabGroupSyncServiceFactory::GetForProfile(
      browser()->GetProfile());
}

void TabGroupsOrganizerPageHandlerTestBase::SetUpOnMainThread() {
  InProcessBrowserTest::SetUpOnMainThread();
  if (tab_groups::TabGroupSyncService* service = sync_service()) {
    tab_groups::TabGroupSyncServiceInitializedObserver observer(service);
    ASSERT_TRUE(observer.Wait());
  }
}
