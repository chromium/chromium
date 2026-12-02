// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/bookmarks/saved_tab_groups/saved_tab_group_bar.h"

#include <memory>
#include <optional>
#include <vector>

#include "base/task/single_thread_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/uuid.h"
#include "chrome/browser/favicon/favicon_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/bookmarks/bookmark_utils_desktop.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/saved_tab_group_metrics.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/saved_tab_group_utils.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/tab_group_action_context_desktop.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/tab_group_sync_service_initialized_observer.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/bookmarks/bookmark_bar_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/bookmarks/common/bookmark_pref_names.h"
#include "components/data_sharing/public/features.h"
#include "components/prefs/pref_service.h"
#include "components/saved_tab_groups/internal/saved_tab_group_model.h"
#include "components/saved_tab_groups/internal/tab_group_sync_service_impl.h"
#include "components/saved_tab_groups/public/features.h"
#include "components/saved_tab_groups/public/saved_tab_group.h"
#include "components/saved_tab_groups/public/saved_tab_group_tab.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/saved_tab_groups/public/types.h"
#include "components/search/ntp_features.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_id.h"
#include "content/public/test/browser_test.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/animation/ink_drop_state.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/test/button_test_api.h"

namespace tab_groups {

class SavedTabGroupBarBrowserTestBase : public InProcessBrowserTest {
 public:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(WaitForTabGroupSyncServiceInitialized(
        TabGroupSyncServiceFactory::GetForProfile(browser()->GetProfile())));
  }

  void Wait() {
    // Post a dummy task in the current thread and wait for its completion so
    // that any already posted tasks are completed.
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }
};

class SavedTabGroupBarBrowserTest : public SavedTabGroupBarBrowserTestBase,
                                    public ::testing::WithParamInterface<bool> {
 public:
  SavedTabGroupBarBrowserTest() {
    if (GetParam()) {
      features_.InitWithFeatures(
          {data_sharing::features::kDataSharingFeature,
           features::kTabGroupsFocusing},
          {data_sharing::features::kDataSharingJoinOnly});
    } else {
      features_.InitWithFeatures(
          {features::kTabGroupsFocusing},
          {data_sharing::features::kDataSharingFeature,
           data_sharing::features::kDataSharingJoinOnly});
    }
  }

 private:
  base::test::ScopedFeatureList features_;
};

// Verifies that a saved group can be only be opened in the tabstrip once. If
// it is already open, we will find that group and focus it.
IN_PROC_BROWSER_TEST_P(SavedTabGroupBarBrowserTest,
                       ValidGroupIsOpenedInTabstripOnce) {
  TabGroupSyncService* service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(
          browser()->GetProfile());

  TabStripModel* model = browser()->GetTabStripModel();
  const TabGroupId group_id = model->AddToNewGroup({0});
  // Adding a new tab group posts a task. Wait for it to resolve.
  Wait();

  std::optional<SavedTabGroup> saved_group = service->GetGroup(group_id);
  ASSERT_TRUE(saved_group);
  EXPECT_EQ(group_id, saved_group->local_group_id());

  const int original_model_count = model->count();
  const base::Uuid guid = saved_group->saved_guid();
  std::optional<LocalTabGroupID> opened_group_id = service->OpenTabGroup(
      guid, std::make_unique<TabGroupActionContextDesktop>(
                browser(), OpeningSource::kOpenedFromRevisitUi));

  EXPECT_TRUE(opened_group_id.has_value());
  EXPECT_TRUE(model->group_model()->ContainsTabGroup(opened_group_id.value()));
  EXPECT_EQ(model->count(), original_model_count);
}

IN_PROC_BROWSER_TEST_P(SavedTabGroupBarBrowserTest,
                       DeletedSavedTabGroupDoesNotOpen) {
  TabGroupSyncService* service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(
          browser()->GetProfile());
  TabStripModel* model = browser()->GetTabStripModel();
  const TabGroupId group_id = model->AddToNewGroup({0});
  Wait();

  std::optional<SavedTabGroup> saved_group = service->GetGroup(group_id);
  ASSERT_TRUE(saved_group);
  EXPECT_EQ(group_id, saved_group->local_group_id());

  const base::Uuid guid = saved_group->saved_guid();
  // Close and delete the group.
  model->CloseAllTabsInGroup(group_id);
  service->RemoveGroup(guid);

  // Attempt to reopen, it should not open.
  std::optional<LocalTabGroupID> opened_group_id = service->OpenTabGroup(
      guid, std::make_unique<TabGroupActionContextDesktop>(
                browser(), OpeningSource::kOpenedFromRevisitUi));

  EXPECT_FALSE(opened_group_id);
}

IN_PROC_BROWSER_TEST_P(SavedTabGroupBarBrowserTest,
                       SavedTabGroupLoadStoredEntries) {
  ASSERT_TRUE(SavedTabGroupUtils::IsEnabledForProfile(browser()->GetProfile()));
  const SavedTabGroupBar* saved_tab_group_bar =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->bookmark_bar()
          ->saved_tab_group_bar();
  EXPECT_EQ(0, saved_tab_group_bar->GetNumberOfVisibleGroups());

  // Create 1 pinned group
  base::Uuid group_guid = base::Uuid::GenerateRandomV4();
  SavedTabGroup group{
      u"group_title", TabGroupColorId::kGrey, {}, 0, group_guid};
  SavedTabGroupTab tab{GURL("https://www.zombo.com"), u"tab_title", group_guid,
                       0};
  group.AddTabFromSync(std::move(tab));

  TabGroupSyncService* service =
      TabGroupSyncServiceFactory::GetForProfile(browser()->GetProfile());
  service->AddGroup(std::move(group));
  // Wait until the add group task resolves.
  Wait();

  EXPECT_EQ(1, saved_tab_group_bar->GetNumberOfVisibleGroups());
}

IN_PROC_BROWSER_TEST_P(SavedTabGroupBarBrowserTest, SavedTabGroupAdded) {
  ASSERT_TRUE(SavedTabGroupUtils::IsEnabledForProfile(browser()->GetProfile()));
  TabGroupSyncService* service =
      TabGroupSyncServiceFactory::GetForProfile(browser()->GetProfile());

  // Create 1 pinned group
  base::Uuid pinned_group_guid = base::Uuid::GenerateRandomV4();
  SavedTabGroup pinned_group{
      u"group_title", TabGroupColorId::kGrey, {}, 1, pinned_group_guid};
  SavedTabGroupTab pinned_tab{GURL("https://www.zombo.com"), u"tab_title",
                              pinned_group_guid, 0};
  pinned_group.AddTabFromSync(std::move(pinned_tab));
  service->AddGroup(std::move(pinned_group));

  // Create 1 unpinned group.
  base::Uuid unpinned_group_guid = base::Uuid::GenerateRandomV4();
  SavedTabGroup unpinned_group{u"group_title",
                               TabGroupColorId::kGrey,
                               {},
                               std::nullopt,
                               unpinned_group_guid};
  SavedTabGroupTab unpinned_tab{GURL("https://www.zombo.com"), u"tab_title",
                                unpinned_group_guid, 0};
  unpinned_group.AddTabFromSync(std::move(unpinned_tab));
  service->AddGroup(std::move(unpinned_group));

  // Wait until the add group tasks have resolved.
  Wait();

  const SavedTabGroupBar* saved_tab_group_bar =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->bookmark_bar()
          ->saved_tab_group_bar();
  EXPECT_EQ(1, saved_tab_group_bar->GetNumberOfVisibleGroups());
  EXPECT_EQ(service->GetAllGroups().size(), 2u);
}

IN_PROC_BROWSER_TEST_P(SavedTabGroupBarBrowserTest,
                       EmptySavedTabGroupDoesntDisplay) {
  ASSERT_TRUE(SavedTabGroupUtils::IsEnabledForProfile(browser()->GetProfile()));
  const SavedTabGroupBar* saved_tab_group_bar =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->bookmark_bar()
          ->saved_tab_group_bar();
  EXPECT_EQ(0, saved_tab_group_bar->GetNumberOfVisibleGroups());

  // Create an empty group.
  base::Uuid group_guid = base::Uuid::GenerateRandomV4();
  SavedTabGroup group{
      u"group_title", TabGroupColorId::kGrey, {}, 0, group_guid};

  TabGroupSyncService* service =
      TabGroupSyncServiceFactory::GetForProfile(browser()->GetProfile());
  service->AddGroup(std::move(group));
  Wait();

  EXPECT_EQ(0, saved_tab_group_bar->GetNumberOfVisibleGroups());
}

// Disabled since it does not work for trybots but helps test performance
// issues.
IN_PROC_BROWSER_TEST_P(SavedTabGroupBarBrowserTest,
                       DISABLED_LargeNumberOfSavedTabGroups) {
  constexpr int kLargeGroupCount = 1000;
  constexpr int kLargeTabInGroupCount = 1000;

  TabGroupSyncService* service =
      TabGroupSyncServiceFactory::GetForProfile(browser()->GetProfile());
  auto* service_impl = static_cast<TabGroupSyncServiceImpl*>(service);
  SavedTabGroupModel* model = service_impl->GetModel();
  for (int i = 0; i < kLargeGroupCount; i++) {
    base::Uuid group_guid = base::Uuid::GenerateRandomV4();
    SavedTabGroup group(u"Group Title", TabGroupColorId::kGrey, {}, 0,
                        group_guid);
    for (int j = 0; j < kLargeTabInGroupCount; j++) {
      GURL url("https://www.example.com");
      SavedTabGroupTab tab(url, u"Tab Title", group_guid, j);
      tab.SetFavicon(favicon::GetDefaultFavicon());
      group.AddTabFromSync(std::move(tab));
    }
    model->AddedFromSync(std::move(group));
  }

  Wait();

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  auto* bookmark_bar = browser_view->bookmark_bar();
  const SavedTabGroupBar* saved_tab_group_bar =
      bookmark_bar->saved_tab_group_bar();
  EXPECT_EQ(100, saved_tab_group_bar->GetNumberOfVisibleGroups());
}

INSTANTIATE_TEST_SUITE_P(SavedTabGroupBar,
                         SavedTabGroupBarBrowserTest,
                         testing::Bool());

class SavedTabGroupBarNtpSimplificationBrowserTest
    : public SavedTabGroupBarBrowserTestBase {
 public:
  SavedTabGroupBarNtpSimplificationBrowserTest() {
    features_.InitWithFeatures({data_sharing::features::kDataSharingFeature,
                                ntp_features::kNtpSimplificationBookmarkBar},
                               {data_sharing::features::kDataSharingJoinOnly});
  }

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(SavedTabGroupBarNtpSimplificationBrowserTest,
                       UpdateBookmarkBarVisibilityOnEverythingButtonPressed) {
  ASSERT_TRUE(SavedTabGroupUtils::IsEnabledForProfile(browser()->GetProfile()));
  SavedTabGroupBar* saved_tab_group_bar = const_cast<SavedTabGroupBar*>(
      BrowserView::GetBrowserViewForBrowser(browser())
          ->bookmark_bar()
          ->saved_tab_group_bar());

  base::Uuid group_guid = base::Uuid::GenerateRandomV4();
  SavedTabGroup group{
      u"group_title", TabGroupColorId::kGrey, {}, 0, group_guid};
  SavedTabGroupTab tab{GURL("https://www.google.com"), u"tab_title", group_guid,
                       0};
  group.AddTabFromSync(std::move(tab));

  TabGroupSyncService* service =
      TabGroupSyncServiceFactory::GetForProfile(browser()->GetProfile());
  service->AddGroup(std::move(group));
  Wait();

  EXPECT_EQ(1, saved_tab_group_bar->GetNumberOfVisibleGroups());

  const int overflow_preferred_width =
      saved_tab_group_bar->everything_menu_button()
          ->GetPreferredSize()
          .width() +
      SavedTabGroupBar::kBetweenElementSpacing;

  saved_tab_group_bar->SetBounds(0, 0, overflow_preferred_width + 1, 100);
  ASSERT_TRUE(saved_tab_group_bar->IsOverflowButtonVisible());

  EXPECT_TRUE(
      browser()
          ->GetProfile()
          ->GetPrefs()
          ->FindPreference(bookmarks::prefs::kBookmarkBarVisibilityState)
          ->IsDefaultValue());

  views::test::ButtonTestApi(views::AsViewClass<views::Button>(
                                 saved_tab_group_bar->everything_menu_button()))
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), base::TimeTicks(),
                                  ui::EF_LEFT_MOUSE_BUTTON, 0));

  EXPECT_FALSE(
      browser()
          ->GetProfile()
          ->GetPrefs()
          ->FindPreference(bookmarks::prefs::kBookmarkBarVisibilityState)
          ->IsDefaultValue());
}

IN_PROC_BROWSER_TEST_F(SavedTabGroupBarNtpSimplificationBrowserTest,
                       UpdateBookmarkBarVisibilityOnTabGroupButtonPressed) {
  ASSERT_TRUE(SavedTabGroupUtils::IsEnabledForProfile(browser()->GetProfile()));
  SavedTabGroupBar* saved_tab_group_bar = const_cast<SavedTabGroupBar*>(
      BrowserView::GetBrowserViewForBrowser(browser())
          ->bookmark_bar()
          ->saved_tab_group_bar());

  base::Uuid group_guid = base::Uuid::GenerateRandomV4();
  SavedTabGroup group{
      u"group_title", TabGroupColorId::kGrey, {}, 0, group_guid};
  SavedTabGroupTab tab{GURL("https://www.google.com"), u"tab_title", group_guid,
                       0};
  group.AddTabFromSync(std::move(tab));

  TabGroupSyncService* service =
      TabGroupSyncServiceFactory::GetForProfile(browser()->GetProfile());
  service->AddGroup(std::move(group));
  Wait();

  ASSERT_EQ(1, saved_tab_group_bar->GetNumberOfVisibleGroups());

  EXPECT_TRUE(
      browser()
          ->GetProfile()
          ->GetPrefs()
          ->FindPreference(bookmarks::prefs::kBookmarkBarVisibilityState)
          ->IsDefaultValue());

  views::test::ButtonTestApi(
      views::AsViewClass<views::Button>(
          saved_tab_group_bar->GetSavedTabGroupButtons()[0]))
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), base::TimeTicks(),
                                  ui::EF_LEFT_MOUSE_BUTTON, 0));

  EXPECT_FALSE(
      browser()
          ->GetProfile()
          ->GetPrefs()
          ->FindPreference(bookmarks::prefs::kBookmarkBarVisibilityState)
          ->IsDefaultValue());
}

IN_PROC_BROWSER_TEST_P(SavedTabGroupBarBrowserTest,
                       OpenGroupFromBookmarksBarUnfocusesCurrentGroup) {
  TabStripModel* model = browser()->GetTabStripModel();
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
  ASSERT_EQ(2, model->count());

  const TabGroupId group1 = model->AddToNewGroup({0});
  const TabGroupId group2 = model->AddToNewGroup({1});
  Wait();

  TabGroupSyncService* service =
      TabGroupSyncServiceFactory::GetForProfile(browser()->GetProfile());

  std::optional<SavedTabGroup> saved_group1 = service->GetGroup(group1);
  std::optional<SavedTabGroup> saved_group2 = service->GetGroup(group2);
  ASSERT_TRUE(saved_group1.has_value());
  ASSERT_TRUE(saved_group2.has_value());

  // Focus Tab Group 1.
  model->EnterFocusMode(group1);
  EXPECT_EQ(group1, model->GetFocusedGroup());

  // Open Tab Group 2 via SavedTabGroupUtils (simulating opening from Bookmarks
  // Bar).
  SavedTabGroupUtils::OpenSavedTabGroup(browser(), saved_group2->saved_guid(),
                                        OpeningSource::kOpenedFromRevisitUi);

  EXPECT_FALSE(model->GetFocusedGroup().has_value());
  EXPECT_TRUE(model->GetActiveTab()->GetGroup().has_value());
  EXPECT_EQ(group2, model->GetActiveTab()->GetGroup().value());
}

IN_PROC_BROWSER_TEST_P(
    SavedTabGroupBarBrowserTest,
    OpenClosedGroupFromBookmarksBarWhileFocusedUnfocusesCurrentGroup) {
  TabStripModel* model = browser()->GetTabStripModel();
  const TabGroupId group1 = model->AddToNewGroup({0});
  Wait();

  TabGroupSyncService* service =
      TabGroupSyncServiceFactory::GetForProfile(browser()->GetProfile());

  // Focus Tab Group 1.
  model->EnterFocusMode(group1);
  EXPECT_EQ(group1, model->GetFocusedGroup());

  // Create a saved tab group that is closed.
  base::Uuid closed_group_guid = base::Uuid::GenerateRandomV4();
  SavedTabGroup closed_group{
      u"closed_group", TabGroupColorId::kBlue, {}, 0, closed_group_guid};
  SavedTabGroupTab tab{GURL("https://www.google.com"), u"tab_title",
                       closed_group_guid, 0};
  closed_group.AddTabFromSync(std::move(tab));
  service->AddGroup(std::move(closed_group));
  Wait();

  // Open the closed saved group from Bookmarks Bar.
  SavedTabGroupUtils::OpenSavedTabGroup(browser(), closed_group_guid,
                                        OpeningSource::kOpenedFromRevisitUi);

  EXPECT_FALSE(model->GetFocusedGroup().has_value());
}

IN_PROC_BROWSER_TEST_P(SavedTabGroupBarBrowserTest,
                       SavedTabGroupButtonContextMenuHighlight) {
  SavedTabGroupBar* saved_tab_group_bar = const_cast<SavedTabGroupBar*>(
      BrowserView::GetBrowserViewForBrowser(browser())
          ->bookmark_bar()
          ->saved_tab_group_bar());

  TabStripModel* model = browser()->GetTabStripModel();
  model->AddToNewGroup({0});
  Wait();

  ASSERT_EQ(1, saved_tab_group_bar->GetNumberOfVisibleGroups());
  views::View* button = saved_tab_group_bar->GetSavedTabGroupButtons()[0];
  ASSERT_TRUE(button);

  // Verify the ink drop is not activated initially.
  ASSERT_NE(views::InkDropState::ACTIVATED,
            views::InkDrop::Get(button)->GetInkDrop()->GetTargetInkDropState());
  ASSERT_EQ(views::InkDropState::HIDDEN,
            views::InkDrop::Get(button)->GetInkDrop()->GetTargetInkDropState());

  base::HistogramTester histogram_tester;
  gfx::Point point;
  views::View::ConvertPointToScreen(button, &point);
  histogram_tester.ExpectTotalCount("TabGroups.ContextMenu.Accessed", 0);
  button->ShowContextMenu(point, ui::mojom::MenuSourceType::kMouse);
  histogram_tester.ExpectUniqueSample(
      "TabGroups.ContextMenu.Accessed",
      saved_tab_groups::metrics::SavedTabGroupOpenedSubmenuDesktop::
          kBookmarksBar,
      1);

  // AddAnchorHighlight() transitions the ink drop to ACTIVATED synchronously
  // when opening the menu; pumping a RunLoop here races with parallel
  // browser_tests processes stealing window activation and canceling the menu.
  views::MenuController* menu_controller =
      views::MenuController::GetActiveInstance();
  ASSERT_NE(nullptr, menu_controller);
  EXPECT_EQ(views::InkDropState::ACTIVATED,
            views::InkDrop::Get(button)->GetInkDrop()->GetTargetInkDropState());

  menu_controller->Cancel(views::MenuController::ExitType::kAll);
  EXPECT_THAT(
      views::InkDrop::Get(button)->GetInkDrop()->GetTargetInkDropState(),
      testing::AnyOf(views::InkDropState::DEACTIVATED,
                     views::InkDropState::HIDDEN));
}

}  // namespace tab_groups
