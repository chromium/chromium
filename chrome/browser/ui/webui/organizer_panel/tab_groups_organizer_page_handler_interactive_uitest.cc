// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/organizer_panel/tab_groups_organizer_page_handler.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/uuid.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/organizer/organizer_panel_controller.h"
#include "chrome/browser/ui/tabs/organizer/organizer_panel_utils.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/saved_tab_group_metrics.h"
#include "chrome/browser/ui/tabs/tab_group_deletion_dialog_controller.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/bookmarks/saved_tab_groups/saved_tab_group_tabs_menu_model.h"
#include "chrome/browser/ui/webui/organizer_panel/tab_groups.mojom.h"
#include "chrome/browser/ui/webui/organizer_panel/tab_groups_organizer_page_handler_test_support.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "components/saved_tab_groups/public/saved_tab_group.h"
#include "components/saved_tab_groups/public/saved_tab_group_tab.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/saved_tab_groups/public/utils.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_id.h"
#include "content/public/test/browser_test.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/menu/menu_types.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace {

using TabGroupsOrganizerPageHandlerInteractiveUiTest =
    TabGroupsOrganizerPageHandlerTestBase;

IN_PROC_BROWSER_TEST_F(TabGroupsOrganizerPageHandlerInteractiveUiTest,
                       ShowContextMenu) {
  tab_groups::TabGroupSyncService* service = sync_service();
  ASSERT_TRUE(service);

  base::Uuid id = base::Uuid::GenerateRandomV4();
  tab_groups::SavedTabGroupTab tab(GURL("https://www.google.com"), u"Google",
                                   id, /*position=*/0);
  tab_groups::SavedTabGroup group(u"Group 1",
                                  tab_groups::TabGroupColorId::kBlue, {tab},
                                  /*position=*/std::nullopt, id);
  service->AddGroup(group);

  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  FakeTabGroupsOrganizerPage page;
  mojo::Remote<organizer_panel::mojom::TabGroupsOrganizerPageHandler>
      handler_remote;
  TabGroupsOrganizerPageHandler handler(
      handler_remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      browser()->GetTabStripModel()->GetActiveWebContents());

  base::HistogramTester histogram_tester;
  handler_remote->ShowContextMenu(id.AsLowercaseString(),
                                  gfx::Rect(10, 20, 30, 40), base::DoNothing());
  handler_remote.FlushForTesting();
  EXPECT_TRUE(handler.IsContextMenuRunningForTesting());
  histogram_tester.ExpectUniqueSample(
      "TabGroups.ContextMenu.Accessed",
      tab_groups::saved_tab_groups::metrics::SavedTabGroupOpenedSubmenuDesktop::
          kOrganizerPanel,
      1);
}

IN_PROC_BROWSER_TEST_F(TabGroupsOrganizerPageHandlerInteractiveUiTest,
                       ShowContextMenuInvokesCallbackWhenBlockedByActiveMenu) {
  tab_groups::TabGroupSyncService* service = sync_service();
  ASSERT_TRUE(service);

  base::Uuid id = base::Uuid::GenerateRandomV4();
  tab_groups::SavedTabGroupTab tab(GURL("https://www.google.com"), u"Google",
                                   id, /*position=*/0);
  tab_groups::SavedTabGroup group(u"Group 1",
                                  tab_groups::TabGroupColorId::kBlue, {tab},
                                  /*position=*/std::nullopt, id);
  service->AddGroup(group);

  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  // Open an active menu on a separate widget so `MenuRunner::RunMenuAt()` in
  // `handler` cancels it and returns early without starting a new menu.
  views::Widget* browser_widget = views::Widget::GetTopLevelWidgetForNativeView(
      browser()->GetTabStripModel()->GetActiveWebContents()->GetNativeView());
  ASSERT_TRUE(browser_widget);

  views::Widget other_widget;
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_CONTROL);
  params.parent = browser_widget->GetNativeView();
  params.bounds = gfx::Rect(0, 0, 10, 10);
  other_widget.Init(std::move(params));

  ui::SimpleMenuModel other_menu_model(nullptr);
  other_menu_model.AddItem(1, u"Item");
  views::MenuRunner other_runner(
      &other_menu_model,
      views::MenuRunner::CONTEXT_MENU | views::MenuRunner::IS_NESTED);
  other_runner.RunMenuAt(&other_widget, nullptr, gfx::Rect(0, 0, 10, 10),
                         views::MenuAnchorPosition::kTopLeft,
                         ui::mojom::MenuSourceType::kMouse);
  ASSERT_TRUE(other_runner.IsRunning());

  FakeTabGroupsOrganizerPage page;
  mojo::Remote<organizer_panel::mojom::TabGroupsOrganizerPageHandler>
      handler_remote;
  TabGroupsOrganizerPageHandler handler(
      handler_remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      browser()->GetTabStripModel()->GetActiveWebContents());

  base::test::TestFuture<void> closed_future;
  handler_remote->ShowContextMenu(id.AsLowercaseString(),
                                  gfx::Rect(10, 20, 30, 40),
                                  closed_future.GetCallback());
  EXPECT_TRUE(closed_future.Wait());
  EXPECT_FALSE(other_runner.IsRunning());
  EXPECT_FALSE(handler.IsContextMenuRunningForTesting());
  EXPECT_EQ(handler.menu_model_for_testing(), nullptr);
}

class TabGroupsOrganizerPageHandlerContextMenuUiTest
    : public TabGroupsOrganizerPageHandlerTestBase {
 public:
  TabGroupsOrganizerPageHandlerContextMenuUiTest() {
    scoped_feature_list_.InitWithFeatures(
        {features::kTabGroupsFocusing, organizer_panel::kOrganizerPanel}, {});
  }

  std::optional<size_t> GetIndexOfElementId(tab_groups::STGTabsMenuModel* model,
                                            ui::ElementIdentifier id) {
    for (size_t i = 0; i < model->GetItemCount(); ++i) {
      if (model->GetElementIdentifierAt(i) == id) {
        return i;
      }
    }
    return std::nullopt;
  }

  // Ensures the target browser is OS-active and any scheduled Views layout and
  // panel focus change settle before opening a context menu.
  [[nodiscard]] testing::AssertionResult PrepareOrganizerPanel(
      BrowserWindowInterface* target_browser,
      content::WebContents* tab_to_activate = nullptr) {
    if (!ui_test_utils::BringBrowserWindowToFront(target_browser)) {
      return testing::AssertionFailure()
             << "Failed to bring browser window to front.";
    }
    if (tab_to_activate) {
      TabStripModel* const tab_strip_model = target_browser->GetTabStripModel();
      const int tab_index =
          tab_strip_model->GetIndexOfWebContents(tab_to_activate);
      if (tab_index == TabStripModel::kNoTab) {
        return testing::AssertionFailure()
               << "Target tab not found in tab strip.";
      }
      tab_strip_model->ActivateTabAt(tab_index);
    }
    OrganizerPanelController* const organizer_controller =
        OrganizerPanelController::From(target_browser);
    if (!organizer_controller) {
      return testing::AssertionFailure() << "Missing OrganizerPanelController.";
    }
    organizer_controller->SetOrganizerVisible(true, /*immediate=*/true);
    RunScheduledLayouts();
    if (!organizer_controller->IsOrganizerPanelVisible()) {
      return testing::AssertionFailure()
             << "Organizer panel closed unexpectedly after layout.";
    }
    return testing::AssertionSuccess();
  }

  base::Uuid AddSavedGroup(const std::u16string& title = u"Test Group") {
    tab_groups::TabGroupSyncService* const service = sync_service();
    CHECK(service);
    base::Uuid group_guid = base::Uuid::GenerateRandomV4();
    tab_groups::SavedTabGroupTab tab(GURL("about:blank"), u"Blank", group_guid,
                                     /*position=*/0);
    tab_groups::SavedTabGroup group(title, tab_groups::TabGroupColorId::kGrey,
                                    {tab}, /*position=*/std::nullopt,
                                    group_guid);
    service->AddGroup(group);
    return group_guid;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(TabGroupsOrganizerPageHandlerContextMenuUiTest,
                       ContextMenuActionsClosePanel) {
  tab_groups::TabGroupSyncService* service = sync_service();
  ASSERT_TRUE(service);

  OrganizerPanelController* organizer_controller =
      OrganizerPanelController::From(browser());
  ASSERT_TRUE(organizer_controller);

  // Add a second tab so moving/closing groups leaves at least one tab.
  ASSERT_TRUE(AddTabAtIndex(0, GURL("about:blank"), ui::PAGE_TRANSITION_LINK));
  // Host the handler in an ungrouped tab so that none of the group actions
  // below (e.g. closing the group) destroy the WebContents it points to.
  content::WebContents* host_contents =
      browser()->GetTabStripModel()->GetWebContentsAt(0);

  base::Uuid group_guid = base::Uuid::GenerateRandomV4();
  tab_groups::SavedTabGroupTab tab(GURL("about:blank"), u"Blank", group_guid,
                                   /*position=*/0);
  tab_groups::SavedTabGroup group(u"Test Group",
                                  tab_groups::TabGroupColorId::kGrey, {tab},
                                  /*position=*/std::nullopt, group_guid);
  service->AddGroup(group);

  auto activate_item_and_expect_panel_closed =
      [&](ui::ElementIdentifier element_id) {
        // Host the handler in the active ungrouped tab so closing the group
        // doesn't free it. Skip while focused, since that would exit focus.
        TabStripModel* tab_strip_model = browser()->GetTabStripModel();
        content::WebContents* tab_to_activate =
            tab_strip_model->GetFocusedGroup().has_value() ? nullptr
                                                           : host_contents;
        ASSERT_TRUE(PrepareOrganizerPanel(browser(), tab_to_activate));

        FakeTabGroupsOrganizerPage page;
        mojo::Remote<organizer_panel::mojom::TabGroupsOrganizerPageHandler>
            handler_remote;
        TabGroupsOrganizerPageHandler handler(
            handler_remote.BindNewPipeAndPassReceiver(),
            page.BindAndPassRemote(), tab_strip_model->GetActiveWebContents());

        handler_remote->ShowContextMenu(group_guid.AsLowercaseString(),
                                        gfx::Rect(10, 20, 30, 40),
                                        base::DoNothing());
        handler_remote.FlushForTesting();
        ASSERT_TRUE(handler.IsContextMenuRunningForTesting());

        tab_groups::STGTabsMenuModel* model = handler.menu_model_for_testing();
        ASSERT_TRUE(model);

        std::optional<size_t> index = GetIndexOfElementId(model, element_id);
        ASSERT_TRUE(index.has_value());
        model->ActivatedAt(index.value());
        EXPECT_FALSE(organizer_controller->IsOrganizerPanelVisible());
        RunScheduledLayouts();
      };

  // Open URL in tab.
  activate_item_and_expect_panel_closed(tab_groups::STGTabsMenuModel::kTab);

  // Open group in browser (group starts closed).
  activate_item_and_expect_panel_closed(
      tab_groups::STGTabsMenuModel::kOpenGroup);

  // Focus group.
  activate_item_and_expect_panel_closed(
      tab_groups::STGTabsMenuModel::kToggleGroupFocusStateMenuItem);
  EXPECT_TRUE(browser()->GetTabStripModel()->GetFocusedGroup().has_value());

  // Unfocus group.
  activate_item_and_expect_panel_closed(
      tab_groups::STGTabsMenuModel::kToggleGroupFocusStateMenuItem);
  EXPECT_FALSE(browser()->GetTabStripModel()->GetFocusedGroup().has_value());

  // Close group.
  activate_item_and_expect_panel_closed(
      tab_groups::STGTabsMenuModel::kCloseGroup);

  // Open/Move group to new window.
  activate_item_and_expect_panel_closed(
      tab_groups::STGTabsMenuModel::kMoveGroupToNewWindowMenuItem);
}

IN_PROC_BROWSER_TEST_F(TabGroupsOrganizerPageHandlerContextMenuUiTest,
                       ContextMenuDeleteGroupKeepsPanelOpen) {
  if (tab_groups::DeletionDialogController::From(browser())) {
    tab_groups::DeletionDialogController::From(browser())
        ->SetPrefsPreventShowingDialogForTesting(
            /*should_prevent_dialog=*/true);
  }

  tab_groups::TabGroupSyncService* service = sync_service();
  ASSERT_TRUE(service);

  OrganizerPanelController* organizer_controller =
      OrganizerPanelController::From(browser());
  ASSERT_TRUE(organizer_controller);

  base::Uuid group_guid = base::Uuid::GenerateRandomV4();
  tab_groups::SavedTabGroupTab tab(GURL("about:blank"), u"Blank", group_guid,
                                   /*position=*/0);
  tab_groups::SavedTabGroup group(u"Test Group",
                                  tab_groups::TabGroupColorId::kGrey, {tab},
                                  /*position=*/std::nullopt, group_guid);
  service->AddGroup(group);

  ASSERT_TRUE(PrepareOrganizerPanel(browser()));

  FakeTabGroupsOrganizerPage page;
  mojo::Remote<organizer_panel::mojom::TabGroupsOrganizerPageHandler>
      handler_remote;
  TabGroupsOrganizerPageHandler handler(
      handler_remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      browser()->GetTabStripModel()->GetActiveWebContents());

  handler_remote->ShowContextMenu(group_guid.AsLowercaseString(),
                                  gfx::Rect(10, 20, 30, 40), base::DoNothing());
  handler_remote.FlushForTesting();
  ASSERT_TRUE(handler.IsContextMenuRunningForTesting());

  tab_groups::STGTabsMenuModel* model = handler.menu_model_for_testing();
  ASSERT_TRUE(model);

  std::optional<size_t> delete_index = GetIndexOfElementId(
      model, tab_groups::STGTabsMenuModel::kDeleteGroupMenuItem);
  ASSERT_TRUE(delete_index.has_value());
  model->ActivatedAt(delete_index.value());

  EXPECT_TRUE(organizer_controller->IsOrganizerPanelVisible());
  EXPECT_FALSE(service->GetGroup(group_guid).has_value());
}

IN_PROC_BROWSER_TEST_F(TabGroupsOrganizerPageHandlerContextMenuUiTest,
                       CloseMetricsRecordedForTabGroupActions) {
  base::HistogramTester histogram_tester;
  tab_groups::TabGroupSyncService* service = sync_service();
  ASSERT_TRUE(service);

  OrganizerPanelController* organizer_controller =
      OrganizerPanelController::From(browser());
  ASSERT_TRUE(organizer_controller);

  ASSERT_TRUE(AddTabAtIndex(0, GURL("about:blank"), ui::PAGE_TRANSITION_LINK));
  content::WebContents* host_contents =
      browser()->GetTabStripModel()->GetWebContentsAt(0);

  base::Uuid group_guid = base::Uuid::GenerateRandomV4();
  tab_groups::SavedTabGroupTab tab(GURL("about:blank"), u"Blank", group_guid,
                                   /*position=*/0);
  tab_groups::SavedTabGroup group(u"Test Group",
                                  tab_groups::TabGroupColorId::kGrey, {tab},
                                  /*position=*/std::nullopt, group_guid);
  service->AddGroup(group);

  FakeTabGroupsOrganizerPage page;
  mojo::Remote<organizer_panel::mojom::TabGroupsOrganizerPageHandler>
      handler_remote;
  TabGroupsOrganizerPageHandler handler(
      handler_remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      host_contents);

  // CreateNewTabGroup closes the panel and records kCreateTabGroup.
  ASSERT_TRUE(PrepareOrganizerPanel(browser()));
  handler_remote->CreateNewTabGroup();
  handler_remote.FlushForTesting();
  EXPECT_FALSE(organizer_controller->IsOrganizerPanelVisible());
  RunScheduledLayouts();
  histogram_tester.ExpectBucketCount("Tabs.Organizer.CloseAction",
                                     OrganizerPanelCloseAction::kCreateTabGroup,
                                     1);

  // OpenTabGroup records kOpenTabGroup when the panel closes.
  ASSERT_TRUE(PrepareOrganizerPanel(browser(), host_contents));
  handler_remote->OpenTabGroup(group_guid.AsLowercaseString(),
                               base::DoNothing());
  handler_remote.FlushForTesting();
  if (organizer_controller->IsOrganizerPanelVisible()) {
    organizer_controller->SetOrganizerVisible(false, /*immediate=*/true);
  }
  RunScheduledLayouts();
  histogram_tester.ExpectBucketCount("Tabs.Organizer.CloseAction",
                                     OrganizerPanelCloseAction::kOpenTabGroup,
                                     1);

  // ShowContextMenu + activating a command closes the panel and records
  // kOpenTabGroupMenu.
  ASSERT_TRUE(PrepareOrganizerPanel(browser(), host_contents));
  handler_remote->ShowContextMenu(group_guid.AsLowercaseString(),
                                  gfx::Rect(10, 20, 30, 40), base::DoNothing());
  handler_remote.FlushForTesting();
  ASSERT_TRUE(handler.IsContextMenuRunningForTesting());
  tab_groups::STGTabsMenuModel* model = handler.menu_model_for_testing();
  ASSERT_TRUE(model);
  std::optional<size_t> tab_index =
      GetIndexOfElementId(model, tab_groups::STGTabsMenuModel::kTab);
  ASSERT_TRUE(tab_index.has_value());
  model->ActivatedAt(tab_index.value());
  EXPECT_FALSE(organizer_controller->IsOrganizerPanelVisible());
  histogram_tester.ExpectBucketCount(
      "Tabs.Organizer.CloseAction",
      OrganizerPanelCloseAction::kOpenTabGroupMenu, 1);
}

IN_PROC_BROWSER_TEST_F(TabGroupsOrganizerPageHandlerContextMenuUiTest,
                       ShowContextMenuInIncognito) {
  BrowserWindowInterface* const incognito_browser = CreateIncognitoBrowser();
  ASSERT_TRUE(incognito_browser);
  ASSERT_TRUE(AddTabAtIndexToBrowser(incognito_browser, 1, GURL("about:blank"),
                                     ui::PAGE_TRANSITION_LINK, true));

  TabStripModel* const tsm = incognito_browser->GetTabStripModel();
  ASSERT_EQ(2, tsm->count());
  const tab_groups::TabGroupId local_id = tsm->AddToNewGroup({0});

  ASSERT_TRUE(PrepareOrganizerPanel(incognito_browser));
  OrganizerPanelController* const organizer_controller =
      OrganizerPanelController::From(incognito_browser);
  ASSERT_TRUE(organizer_controller);
  content::WebContents* const host_contents =
      organizer_controller->web_contents();
  ASSERT_TRUE(host_contents);

  FakeTabGroupsOrganizerPage page;
  mojo::Remote<organizer_panel::mojom::TabGroupsOrganizerPageHandler>
      handler_remote;
  TabGroupsOrganizerPageHandler handler(
      handler_remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      host_contents);

  base::test::TestFuture<std::vector<organizer_panel::mojom::TabGroupPtr>>
      groups_future;
  handler_remote->GetTabGroups(groups_future.GetCallback());
  const std::vector<organizer_panel::mojom::TabGroupPtr>& returned_groups =
      groups_future.Get();
  ASSERT_EQ(1u, returned_groups.size());
  EXPECT_EQ(returned_groups[0]->id,
            tab_groups::LocalTabGroupIDToString(local_id));

  handler_remote->ShowContextMenu(returned_groups[0]->id,
                                  gfx::Rect(10, 20, 30, 40), base::DoNothing());
  handler_remote.FlushForTesting();
  ASSERT_TRUE(handler.IsContextMenuRunningForTesting());

  tab_groups::STGTabsMenuModel* const model = handler.menu_model_for_testing();
  ASSERT_TRUE(model);
  EXPECT_FALSE(GetIndexOfElementId(
                   model, tab_groups::STGTabsMenuModel::kDeleteGroupMenuItem)
                   .has_value());
  EXPECT_FALSE(GetIndexOfElementId(
                   model, tab_groups::STGTabsMenuModel::kLeaveGroupMenuItem)
                   .has_value());

  std::optional<size_t> close_index =
      GetIndexOfElementId(model, tab_groups::STGTabsMenuModel::kCloseGroup);
  ASSERT_TRUE(close_index.has_value());
  model->ActivatedAt(close_index.value());
  EXPECT_FALSE(tsm->group_model()->ContainsTabGroup(local_id));
  EXPECT_FALSE(organizer_controller->IsOrganizerPanelVisible());
}

IN_PROC_BROWSER_TEST_F(TabGroupsOrganizerPageHandlerContextMenuUiTest,
                       ShowContextMenuForUnsavedGroupInRegularProfile) {
  tab_groups::TabGroupSyncService* const service = sync_service();
  ASSERT_TRUE(service);

  TabStripModel* const tsm = browser()->GetTabStripModel();
  const tab_groups::TabGroupId local_id = tsm->AddToNewGroup({0});
  service->RemoveGroup(local_id);
  ASSERT_FALSE(service->GetGroup(local_id).has_value());

  ASSERT_TRUE(PrepareOrganizerPanel(browser()));
  OrganizerPanelController* const organizer_controller =
      OrganizerPanelController::From(browser());
  ASSERT_TRUE(organizer_controller);

  FakeTabGroupsOrganizerPage page;
  mojo::Remote<organizer_panel::mojom::TabGroupsOrganizerPageHandler>
      handler_remote;
  TabGroupsOrganizerPageHandler handler(
      handler_remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      organizer_controller->web_contents());

  handler_remote->ShowContextMenu(tab_groups::LocalTabGroupIDToString(local_id),
                                  gfx::Rect(10, 20, 30, 40), base::DoNothing());
  handler_remote.FlushForTesting();
  ASSERT_TRUE(handler.IsContextMenuRunningForTesting());

  tab_groups::STGTabsMenuModel* const model = handler.menu_model_for_testing();
  ASSERT_TRUE(model);
  EXPECT_TRUE(
      GetIndexOfElementId(model, tab_groups::STGTabsMenuModel::kCloseGroup)
          .has_value());
  EXPECT_FALSE(GetIndexOfElementId(
                   model, tab_groups::STGTabsMenuModel::kDeleteGroupMenuItem)
                   .has_value());
  EXPECT_FALSE(GetIndexOfElementId(
                   model, tab_groups::STGTabsMenuModel::kLeaveGroupMenuItem)
                   .has_value());
}

IN_PROC_BROWSER_TEST_F(TabGroupsOrganizerPageHandlerContextMenuUiTest,
                       HidesContextMenuWhenOrganizerPanelCloses) {
  tab_groups::TabGroupSyncService* const service = sync_service();
  ASSERT_TRUE(service);

  base::Uuid group_guid = base::Uuid::GenerateRandomV4();
  tab_groups::SavedTabGroupTab tab(GURL("about:blank"), u"Blank", group_guid,
                                   /*position=*/0);
  tab_groups::SavedTabGroup group(u"Test Group",
                                  tab_groups::TabGroupColorId::kGrey, {tab},
                                  /*position=*/std::nullopt, group_guid);
  service->AddGroup(group);

  ASSERT_TRUE(PrepareOrganizerPanel(browser()));
  OrganizerPanelController* const organizer_controller =
      OrganizerPanelController::From(browser());
  ASSERT_TRUE(organizer_controller);

  FakeTabGroupsOrganizerPage page;
  mojo::Remote<organizer_panel::mojom::TabGroupsOrganizerPageHandler>
      handler_remote;
  TabGroupsOrganizerPageHandler handler(
      handler_remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      organizer_controller->web_contents());

  base::test::TestFuture<void> menu_closed_future;
  handler_remote->ShowContextMenu(group_guid.AsLowercaseString(),
                                  gfx::Rect(10, 20, 30, 40),
                                  menu_closed_future.GetCallback());
  handler_remote.FlushForTesting();
  ASSERT_TRUE(handler.IsContextMenuRunningForTesting());

  organizer_controller->SetOrganizerVisible(false, /*immediate=*/true);
  EXPECT_TRUE(menu_closed_future.Wait());
  EXPECT_FALSE(handler.IsContextMenuRunningForTesting());
  EXPECT_EQ(nullptr, handler.menu_model_for_testing());
}

IN_PROC_BROWSER_TEST_F(TabGroupsOrganizerPageHandlerContextMenuUiTest,
                       DoesNotShowContextMenuWhenOrganizerPanelClosed) {
  base::HistogramTester histogram_tester;
  const base::Uuid group_guid = AddSavedGroup();

  ASSERT_TRUE(PrepareOrganizerPanel(browser()));
  OrganizerPanelController* const organizer_controller =
      OrganizerPanelController::From(browser());
  ASSERT_TRUE(organizer_controller);

  FakeTabGroupsOrganizerPage page;
  mojo::Remote<organizer_panel::mojom::TabGroupsOrganizerPageHandler>
      handler_remote;
  TabGroupsOrganizerPageHandler handler(
      handler_remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      organizer_controller->web_contents());

  organizer_controller->SetOrganizerVisible(false, /*immediate=*/true);
  ASSERT_FALSE(organizer_controller->IsOrganizerPanelVisible());

  base::test::TestFuture<void> menu_closed_future;
  handler_remote->ShowContextMenu(group_guid.AsLowercaseString(),
                                  gfx::Rect(10, 20, 30, 40),
                                  menu_closed_future.GetCallback());
  EXPECT_TRUE(menu_closed_future.Wait());
  EXPECT_FALSE(handler.IsContextMenuRunningForTesting());
  EXPECT_EQ(nullptr, handler.menu_model_for_testing());
  histogram_tester.ExpectTotalCount("TabGroups.ContextMenu.Accessed", 0);
}

IN_PROC_BROWSER_TEST_F(TabGroupsOrganizerPageHandlerContextMenuUiTest,
                       CancelsContextMenuWhenHandlerDestroyed) {
  const base::Uuid group_guid = AddSavedGroup();

  ASSERT_TRUE(PrepareOrganizerPanel(browser()));
  OrganizerPanelController* const organizer_controller =
      OrganizerPanelController::From(browser());
  ASSERT_TRUE(organizer_controller);

  FakeTabGroupsOrganizerPage page;
  mojo::Remote<organizer_panel::mojom::TabGroupsOrganizerPageHandler>
      handler_remote;
  auto handler = std::make_unique<TabGroupsOrganizerPageHandler>(
      handler_remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      organizer_controller->web_contents());

  base::test::TestFuture<void> menu_closed_future;
  handler_remote->ShowContextMenu(group_guid.AsLowercaseString(),
                                  gfx::Rect(10, 20, 30, 40),
                                  menu_closed_future.GetCallback());
  handler_remote.FlushForTesting();
  ASSERT_TRUE(handler->IsContextMenuRunningForTesting());

  handler.reset();
  EXPECT_TRUE(menu_closed_future.Wait());

  // Hiding the panel afterwards should not hit a stale subscription.
  organizer_controller->SetOrganizerVisible(false, /*immediate=*/true);
}

IN_PROC_BROWSER_TEST_F(TabGroupsOrganizerPageHandlerContextMenuUiTest,
                       ReplacesRunningContextMenuOnSecondShowContextMenu) {
  const base::Uuid first_group_guid = AddSavedGroup(u"First Group");
  const base::Uuid second_group_guid = AddSavedGroup(u"Second Group");

  ASSERT_TRUE(PrepareOrganizerPanel(browser()));
  OrganizerPanelController* const organizer_controller =
      OrganizerPanelController::From(browser());
  ASSERT_TRUE(organizer_controller);

  FakeTabGroupsOrganizerPage page;
  mojo::Remote<organizer_panel::mojom::TabGroupsOrganizerPageHandler>
      handler_remote;
  TabGroupsOrganizerPageHandler handler(
      handler_remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      organizer_controller->web_contents());

  base::test::TestFuture<void> first_menu_closed_future;
  handler_remote->ShowContextMenu(first_group_guid.AsLowercaseString(),
                                  gfx::Rect(10, 20, 30, 40),
                                  first_menu_closed_future.GetCallback());
  handler_remote.FlushForTesting();
  ASSERT_TRUE(handler.IsContextMenuRunningForTesting());
  ASSERT_TRUE(handler.menu_model_for_testing());
  EXPECT_EQ(first_group_guid, handler.menu_model_for_testing()->sync_id());

  base::test::TestFuture<void> second_menu_closed_future;
  handler_remote->ShowContextMenu(second_group_guid.AsLowercaseString(),
                                  gfx::Rect(10, 20, 30, 40),
                                  second_menu_closed_future.GetCallback());
  EXPECT_TRUE(first_menu_closed_future.Wait());
  EXPECT_FALSE(second_menu_closed_future.IsReady());
  EXPECT_TRUE(handler.IsContextMenuRunningForTesting());
  ASSERT_TRUE(handler.menu_model_for_testing());
  EXPECT_EQ(second_group_guid, handler.menu_model_for_testing()->sync_id());

  organizer_controller->SetOrganizerVisible(false, /*immediate=*/true);
  EXPECT_TRUE(second_menu_closed_future.Wait());
  EXPECT_FALSE(handler.IsContextMenuRunningForTesting());
  EXPECT_EQ(nullptr, handler.menu_model_for_testing());
}

IN_PROC_BROWSER_TEST_F(
    TabGroupsOrganizerPageHandlerContextMenuUiTest,
    CloseCallbackRunsAfterMenuStopsRunningAndSupportsHandlerDestroy) {
  const base::Uuid group_guid = AddSavedGroup();

  ASSERT_TRUE(PrepareOrganizerPanel(browser()));
  OrganizerPanelController* const organizer_controller =
      OrganizerPanelController::From(browser());
  ASSERT_TRUE(organizer_controller);

  FakeTabGroupsOrganizerPage page;
  mojo::Remote<organizer_panel::mojom::TabGroupsOrganizerPageHandler>
      handler_remote;
  auto handler = std::make_unique<TabGroupsOrganizerPageHandler>(
      handler_remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      organizer_controller->web_contents());

  bool callback_ran = false;
  handler->ShowContextMenu(
      group_guid.AsLowercaseString(), gfx::Rect(10, 20, 30, 40),
      base::BindLambdaForTesting([&]() {
        callback_ran = true;
        EXPECT_FALSE(handler->IsContextMenuRunningForTesting());
        EXPECT_EQ(nullptr, handler->menu_model_for_testing());
        handler.reset();
      }));
  ASSERT_TRUE(handler->IsContextMenuRunningForTesting());

  organizer_controller->SetOrganizerVisible(false, /*immediate=*/true);
  EXPECT_TRUE(callback_ran);
  EXPECT_EQ(nullptr, handler);
}

}  // namespace
