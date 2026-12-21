// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/saved_tab_groups/saved_tab_group_web_contents_listener.h"

#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_tab_state.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/saved_tab_groups/internal/saved_tab_group_model.h"
#include "components/saved_tab_groups/internal/tab_group_sync_service_impl.h"
#include "components/saved_tab_groups/public/features.h"
#include "components/saved_tab_groups/public/saved_tab_group.h"
#include "components/saved_tab_groups/public/saved_tab_group_tab.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/page_transition_types.h"

namespace {

constexpr char kFirstURL[] = "https://url1.com";
constexpr char kSecondURL[] = "https://url2.com";
constexpr char kThirdURL[] = "https://url3.com";

}  // anonymous namespace

class SavedTabGroupWebContentsListenerBrowserTest
    : public InProcessBrowserTest {
 public:
  void SetUpOnMainThread() override {
    test_tab_ = tab_strip_model()->GetTabForWebContents(
        chrome::AddAndReturnTabAt(browser(), GURL(kFirstURL), -1, true));
    WaitForNavigationCompleted();

    content::RunAllTasksUntilIdle();
  }

  void TearDownOnMainThread() override {
    test_tab_ = nullptr;
    tab_strip_model()->CloseAllTabs();
  }

  void Wait() {
    // Post a dummy task in the current thread and wait for its completion so
    // that any already posted tasks are completed.
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  void WaitForNavigationCompleted() {
    if (test_tab_->GetContents()->IsLoading()) {
      content::TestNavigationObserver navigation_observer(
          test_tab_->GetContents());
      navigation_observer.Wait();
    } else {
    }
  }

  void SaveGroup() {
    local_group_id_ = tab_strip_model()->AddToNewGroup(
        {tab_strip_model()->GetIndexOfTab(test_tab_)});

    tab_groups::SavedTabGroupModel* model = saved_tab_group_model();

    ASSERT_TRUE(model);
    ASSERT_TRUE(local_group_id_.has_value());

    const tab_groups::SavedTabGroup* group =
        model->Get(local_group_id_.value());
    ASSERT_TRUE(group);
    ASSERT_EQ(1u, group->saved_tabs().size());

    // Since we have just one tab in the group, we can retrieve it
    const tab_groups::SavedTabGroupTab& tab = group->saved_tabs()[0];
    saved_tab_guid_ = tab.saved_tab_guid();
  }

  void AttemptNavigationFromSync(const GURL& url) {
    ASSERT_FALSE(test_tab_->GetContents()->IsLoading());

    tab_groups::SavedTabGroupModel* stg_model = saved_tab_group_model();
    ASSERT_TRUE(stg_model);

    ASSERT_TRUE(local_group_id_.has_value());
    const tab_groups::SavedTabGroup* group =
        stg_model->Get(local_group_id_.value());
    ASSERT_TRUE(group);

    // Retrieve the existing tab using the saved_tab_guid_
    ASSERT_TRUE(saved_tab_guid_.has_value());
    const tab_groups::SavedTabGroupTab* existing_tab =
        group->GetTab(saved_tab_guid_.value());
    ASSERT_TRUE(existing_tab);

    // Create a new SavedTabGroupTab representing the remote update
    tab_groups::SavedTabGroupTab remote_tab = *existing_tab;

    // Update the URL to simulate the sync change.
    remote_tab.SetURL(url);

    // Merge the remote tab into the model
    const tab_groups::SavedTabGroupTab* merged_tab =
        stg_model->MergeRemoteTab(remote_tab);
    ASSERT_TRUE(merged_tab);

    // The TabGroupSyncService may post tasks to perform actions on observers.
    Wait();

    // After the task is posted, also verify that the webcontents completed
    // loading.
    WaitForNavigationCompleted();
  }

  GURL CurrentTabURL() {
    return test_tab_->GetContents()->GetLastCommittedURL();
  }

 protected:
  TabStripModel* tab_strip_model() { return browser()->tab_strip_model(); }
  Profile* profile() { return browser()->GetProfile(); }
  tab_groups::SavedTabGroupModel* saved_tab_group_model() {
    tab_groups::TabGroupSyncService* service =
        tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile());
    EXPECT_TRUE(service);

    auto* service_impl =
        static_cast<tab_groups::TabGroupSyncServiceImpl*>(service);
    return service_impl->GetModel();
  }

  raw_ptr<tabs::TabInterface> test_tab_;
  std::optional<tab_groups::TabGroupId> local_group_id_;
  std::optional<base::Uuid> saved_tab_guid_;
};

IN_PROC_BROWSER_TEST_F(SavedTabGroupWebContentsListenerBrowserTest,
                       NavigatesFromSync) {
  SaveGroup();

  EXPECT_EQ(GURL(kFirstURL), CurrentTabURL());
  AttemptNavigationFromSync(GURL(kSecondURL));
  EXPECT_EQ(GURL(kSecondURL), CurrentTabURL());

  AttemptNavigationFromSync(GURL(kThirdURL));
  EXPECT_EQ(GURL(kThirdURL), CurrentTabURL());
}

IN_PROC_BROWSER_TEST_F(SavedTabGroupWebContentsListenerBrowserTest,
                       KeywordNavigationClearsTabState) {
  SaveGroup();

  // 1. Simulate a navigation from sync to set up a "restricted" tab state.
  // This likely creates the TabGroupSyncTabState.
  AttemptNavigationFromSync(GURL(kSecondURL));

  // Verify the tab state exists.
  ASSERT_TRUE(TabGroupSyncTabState::FromWebContents(test_tab_->GetContents()));

  // 2. Perform a browser-initiated navigation with PAGE_TRANSITION_KEYWORD
  // and no user gesture.
  content::NavigationController::LoadURLParams params((GURL(kThirdURL)));
  params.transition_type = ui::PAGE_TRANSITION_KEYWORD;
  params.has_user_gesture = false;

  content::TestNavigationObserver navigation_observer(test_tab_->GetContents());
  test_tab_->GetContents()->GetController().LoadURLWithParams(params);
  navigation_observer.Wait();

  // 3. Verify that the tab state WAS cleared.
  // In the old code, KEYWORD (9) would have matched RELOAD (8) & mask,
  // returning false and failing to clear the state.
  // With the fix, it correctly identifies it as NOT a reload and clears it.
  EXPECT_FALSE(TabGroupSyncTabState::FromWebContents(test_tab_->GetContents()));
}

IN_PROC_BROWSER_TEST_F(SavedTabGroupWebContentsListenerBrowserTest,
                       ReloadNavigationDoesNotClearTabState) {
  SaveGroup();

  // 1. Simulate a navigation from sync.
  AttemptNavigationFromSync(GURL(kSecondURL));

  ASSERT_TRUE(TabGroupSyncTabState::FromWebContents(test_tab_->GetContents()));

  // 2. Perform a browser-initiated navigation with PAGE_TRANSITION_RELOAD.
  content::NavigationController::LoadURLParams params((GURL(kSecondURL)));
  params.transition_type = ui::PAGE_TRANSITION_RELOAD;
  params.has_user_gesture = false;

  content::TestNavigationObserver navigation_observer(test_tab_->GetContents());
  test_tab_->GetContents()->GetController().LoadURLWithParams(params);
  navigation_observer.Wait();

  // 3. Verify that the tab state was NOT cleared.
  EXPECT_TRUE(TabGroupSyncTabState::FromWebContents(test_tab_->GetContents()));
}

// Regression test for crbug.com/379723704: NavigateToUrlInternal() should not
// crash if the tab is not currently associated with a SavedTabGroup.
IN_PROC_BROWSER_TEST_F(SavedTabGroupWebContentsListenerBrowserTest,
                       NavigateToUrlDoesNotCrashWhenNotInSavedGroup) {
  auto* listener =
      tab_groups::SavedTabGroupWebContentsListener::From(test_tab_);
  ASSERT_TRUE(listener);

  // `test_tab_` is not in any saved tab group.
  EXPECT_EQ(GURL(kFirstURL), CurrentTabURL());
  listener->NavigateToUrlForTest(GURL(kSecondURL));
  WaitForNavigationCompleted();
  EXPECT_EQ(GURL(kFirstURL), CurrentTabURL());
}

// Regression test for crbug.com/379723704: NavigateToUrlInternal() should not
// crash if the local tab is in a group that exists in SavedTabGroupModel, but
// the tab itself is not found in the SavedTabGroup.
IN_PROC_BROWSER_TEST_F(SavedTabGroupWebContentsListenerBrowserTest,
                       NavigateToUrlDoesNotCrashWhenTabMissingFromSavedGroup) {
  SaveGroup();

  // Add a second tab to the browser so the saved group stays non-empty when we
  // remove `saved_tab_guid_` from the model directly.
  tabs::TabInterface* second_tab = tab_strip_model()->GetTabForWebContents(
      chrome::AddAndReturnTabAt(browser(), GURL(kSecondURL), -1, false));
  tab_strip_model()->AddToExistingGroup(
      {tab_strip_model()->GetIndexOfTab(second_tab)}, local_group_id_.value());

  tab_groups::SavedTabGroupModel* model = saved_tab_group_model();
  const tab_groups::SavedTabGroup* group = model->Get(local_group_id_.value());
  ASSERT_TRUE(group);
  model->RemoveTabFromGroupLocally(group->saved_guid(),
                                   saved_tab_guid_.value());

  auto* listener =
      tab_groups::SavedTabGroupWebContentsListener::From(test_tab_);
  ASSERT_TRUE(listener);

  listener->NavigateToUrlForTest(GURL(kThirdURL));
  WaitForNavigationCompleted();
  EXPECT_EQ(GURL(kFirstURL), CurrentTabURL());
}
