// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/app_menu/action_app_menu.h"

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/i18n/number_formatting.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/session_sync_service_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/recent_tabs_builder.h"
#include "chrome/browser/ui/tabs/recent_tabs_builder_test_helper.h"
#include "chrome/browser/ui/tabs/remote_tabs_menu_util.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toolbar/app_menu_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/app_menu/app_menu_drag_and_drop_delegate.h"
#include "chrome/browser/ui/views/app_menu/app_menu_search_bar_view.h"
#include "chrome/browser/ui/views/app_menu/recent_tabs_dynamic_menu.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/toolbar/app_menu_control.h"
#include "chrome/browser/ui/views/toolbar/browser_app_menu_button.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/user_education/user_education_service.h"
#include "chrome/browser/user_education/user_education_service_factory.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/test/bookmark_test_helpers.h"
#include "components/enterprise/isolated_mode/scoped_isolated_mode_override_for_testing.h"
#include "components/history/core/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync/base/features.h"
#include "components/sync/base/pref_names.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/engine/data_type_activation_response.h"
#include "components/sync/engine/data_type_processor.h"
#include "components/sync/model/data_type_activation_request.h"
#include "components/sync/model/data_type_controller_delegate.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/sync/test/mock_commit_queue.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_sessions/open_tabs_ui_delegate.h"
#include "components/sync_sessions/session_sync_prefs.h"
#include "components/sync_sessions/session_sync_service.h"
#include "components/user_education/common/user_education_data.h"
#include "components/user_education/common/user_education_storage_service.h"
#include "components/zoom/zoom_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_navigation_observer.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/actions/actions.h"
#include "ui/base/accelerators/menu_label_accelerator_util.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "ui/base/dragdrop/drop_target_event.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom.h"
#include "ui/base/dragdrop/os_exchange_data.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/menu_model.h"
#include "ui/compositor/layer_tree_owner.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/color_palette.h"
#include "ui/gfx/geometry/point.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/controls/menu/menu_item_view.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/menu/menu_separator.h"
#include "ui/views/controls/menu/submenu_view.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_utils.h"
#include "url/gurl.h"

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "chrome/browser/signin/cross_device_signin_promo_manager.h"
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

using ::testing::ElementsAre;
using ::testing::Property;

namespace {

views::MenuItemView* FindMenuItemByTitle(views::MenuItemView* parent,
                                         const std::u16string& title) {
  if (!parent || !parent->HasSubmenu()) {
    return nullptr;
  }
  for (views::MenuItemView* item : parent->GetSubmenu()->GetMenuItems()) {
    if (item->title() == title) {
      return item;
    }
  }
  return nullptr;
}

void SimulateBookmarkDragAndDrop(
    ActionAppMenu* menu,
    views::MenuItemView* source_item,
    views::MenuItemView* target_item,
    views::MenuDelegate::DropPosition drop_position) {
  ASSERT_TRUE(menu->CanDrag(source_item));
  EXPECT_NE(menu->GetDragOperations(source_item), ui::DragDropTypes::DRAG_NONE);

  ui::OSExchangeData drag_data;
  menu->WriteDragData(source_item, &drag_data);

  views::MenuItemView* target_parent = target_item->GetParentMenuItem();
  ASSERT_TRUE(target_parent);
  int formats = 0;
  std::set<ui::ClipboardFormatType> format_types;
  EXPECT_TRUE(menu->GetDropFormats(target_parent, &formats, &format_types));
  EXPECT_TRUE(menu->AreDropTypesRequired(target_parent));
  ASSERT_TRUE(menu->CanDrop(target_parent, drag_data));

  ui::DropTargetEvent target_event(drag_data, gfx::PointF(), gfx::PointF(),
                                   ui::DragDropTypes::DRAG_MOVE);
  EXPECT_EQ(menu->GetDropOperation(target_item, target_event, &drop_position),
            ui::mojom::DragOperation::kMove);

  views::View::DropCallback drop_cb =
      menu->GetDropCallback(target_item, drop_position, target_event);
  ui::mojom::DragOperation output_drag_op = ui::mojom::DragOperation::kNone;
  std::move(drop_cb).Run(target_event, output_drag_op,
                         /*drag_image_layer_owner=*/nullptr);
  EXPECT_EQ(output_drag_op, ui::mojom::DragOperation::kMove);
}

std::u16string GetSessionName(RecentTabsBuilderTestHelper& helper,
                              size_t session_index) {
  return u"session_name" +
         base::NumberToString16(helper.GetSessionID(session_index).id());
}

std::vector<std::u16string> GetItemsDepthFirst(actions::BaseAction* item) {
  std::vector<std::u16string> items;
  for (const auto& child : item->GetChildren().children()) {
    items.emplace_back(child->GetActionItem()->GetText());
    auto grandchildren = GetItemsDepthFirst(child.get());
    items.insert(items.end(), grandchildren.begin(), grandchildren.end());
  }
  return items;
}

class MockAppMenuHost : public AppMenuDragAndDropDelegate::Host {
 public:
  MOCK_METHOD(void,
              UpdateMenuItem,
              (actions::BaseAction*,
               actions::BaseAction*,
               actions::BaseAction*),
              (override));
  MOCK_METHOD(void, RebuildSubmenu, (actions::ActionId), (override));
  MOCK_METHOD(void, CloseMenu, (), (override));
};

}  // namespace

class ActionAppMenuBrowserTest : public InProcessBrowserTest {
 public:
  ActionAppMenuBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(features::kAppMenuGlowUp);
  }
  ~ActionAppMenuBrowserTest() override = default;

  AppMenuControl* GetMenuControl(
      BrowserWindowInterface* target_browser = nullptr) {
    return BrowserView::GetBrowserViewForBrowser(target_browser ? target_browser
                                                                : browser())
        ->toolbar_button_provider()
        ->GetAppMenuControl();
  }

  void SignIn() {
    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(browser()->GetProfile());
    if (!identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
      AccountInfo account_info = signin::MakePrimaryAccountAvailable(
          identity_manager, "test@gmail.com", signin::ConsentLevel::kSignin);
      // The history sync opt-in flow needs extended account info.
      signin::UpdateAccountInfoForAccount(
          identity_manager,
          signin::WithGeneratedUserInfo(account_info, "Test"));
    }
  }

  void SignInWithTabAndHistorySync() {
    SignIn();
    syncer::SyncUserSettings* user_settings =
        SyncServiceFactory::GetForProfile(browser()->GetProfile())
            ->GetUserSettings();
    user_settings->SetSelectedType(syncer::UserSelectableType::kTabs, true);
    user_settings->SetSelectedType(syncer::UserSelectableType::kHistory, true);
  }

  std::unique_ptr<syncer::DataTypeProcessor> StartSessionSync(
      bool complete_initial_sync = true) {
    SignInWithTabAndHistorySync();
    sync_sessions::SessionSyncService* session_sync_service =
        SessionSyncServiceFactory::GetForProfile(browser()->GetProfile());
    syncer::DataTypeActivationRequest activation_request;
    activation_request.cache_guid = "test_cache_guid";
    activation_request.error_handler = base::DoNothing();

    std::unique_ptr<syncer::DataTypeActivationResponse> activation_response;
    base::RunLoop loop;
    session_sync_service->GetControllerDelegate()->OnSyncStarting(
        activation_request,
        base::BindLambdaForTesting(
            [&](std::unique_ptr<syncer::DataTypeActivationResponse> response) {
              activation_response = std::move(response);
              loop.Quit();
            }));
    loop.Run();
    CHECK(activation_response);
    CHECK(activation_response->type_processor);
    std::unique_ptr<syncer::DataTypeProcessor> sync_processor =
        std::move(activation_response->type_processor);
    sync_processor->ConnectSync(
        std::make_unique<testing::NiceMock<syncer::MockCommitQueue>>());
    if (complete_initial_sync) {
      // Complete initial session sync with no foreign devices so
      // `OpenTabsUIDelegate` becomes available.
      RecentTabsBuilderTestHelper().ExportToSessionSync(sync_processor.get());
    }
    return sync_processor;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(ActionAppMenuBrowserTest, ShowActionAppMenu) {
  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);

  EXPECT_FALSE(menu_control->IsMenuShowing());
  EXPECT_FALSE(menu_control->GetActionAppMenuForTesting());

  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);

  EXPECT_TRUE(menu_control->IsMenuShowing());
  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);
  if (auto* menu_button = views::AsViewClass<BrowserAppMenuButton>(
          menu_control->GetFocusablePaneView())) {
    EXPECT_FALSE(menu_button->app_menu());
  }

  views::MenuItemView* root = action_menu->root_menu_item_for_testing();
  ASSERT_TRUE(root);

  // Verify that the Action items have been converted into visual menu items.
  views::MenuItemView* password_item =
      root->GetMenuItemByID(kActionPasswordsAndAutofillSubmenu);
  ASSERT_TRUE(password_item);

  views::MenuItemView* print_item = root->GetMenuItemByID(kActionPrint);
  ASSERT_TRUE(print_item);

  views::MenuItemView* block_item = root->GetSubmenu()->GetMenuItemAt(0);
  ASSERT_TRUE(block_item);

  // Check if the menu items have background styling
  EXPECT_TRUE(password_item->GetMenuItemBackground().has_value());
  EXPECT_TRUE(print_item->GetMenuItemBackground().has_value());

  menu_control->CloseMenu();
  EXPECT_FALSE(menu_control->IsMenuShowing());
}

IN_PROC_BROWSER_TEST_F(ActionAppMenuBrowserTest, ShowActionAppMenuDarkMode) {
  ThemeServiceFactory::GetForProfile(browser()->GetProfile())
      ->SetBrowserColorScheme(ThemeService::BrowserColorScheme::kDark);

  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);

  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu_control->IsMenuShowing());
  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);

  views::MenuItemView* root = action_menu->root_menu_item_for_testing();
  ASSERT_TRUE(root);
  ASSERT_TRUE(root->HasSubmenu());
  views::SubmenuView* submenu = root->GetSubmenu();
  const ui::ColorProvider* color_provider = submenu->GetColorProvider();
  ASSERT_TRUE(color_provider);

  for (views::MenuItemView* child : submenu->GetMenuItems()) {
    if (child->GetMenuItemBackground().has_value()) {
      ui::ColorId bg_id = child->GetMenuItemBackground()->background_color_id;
      SkColor bg_color = color_provider->GetColor(bg_id);
      EXPECT_NE(bg_color, gfx::kPlaceholderColor)
          << "Item with id " << child->GetCommand()
          << " has placeholder color red background!";
    }
  }

  menu_control->CloseMenu();
  EXPECT_FALSE(menu_control->IsMenuShowing());
}

IN_PROC_BROWSER_TEST_F(ActionAppMenuBrowserTest, BookmarksDragAndDropReorder) {
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  bookmarks::test::WaitForBookmarkModelToLoad(model);
  const bookmarks::BookmarkNode* bb_node = model->bookmark_bar_node();
  const bookmarks::BookmarkNode* node_a =
      model->AddURL(bb_node, 0, u"Bookmark A", GURL("https://a.example.com"));
  const bookmarks::BookmarkNode* node_b =
      model->AddURL(bb_node, 1, u"Bookmark B", GURL("https://b.example.com"));

  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);
  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);

  views::MenuItemView* root = action_menu->root_menu_item_for_testing();
  views::MenuItemView* bookmarks_item =
      root->GetMenuItemByID(kActionBookmarksSubmenu);
  ASSERT_TRUE(bookmarks_item);
  action_menu->WillShowMenu(bookmarks_item);

  // Non-bookmark items cannot be dragged.
  views::MenuItemView* bookmark_this_tab =
      root->GetMenuItemByID(kActionBookmarkThisTab);
  ASSERT_TRUE(bookmark_this_tab);
  EXPECT_FALSE(action_menu->CanDrag(bookmark_this_tab));

  views::MenuItemView* item_a =
      FindMenuItemByTitle(bookmarks_item, u"Bookmark A");
  views::MenuItemView* item_b =
      FindMenuItemByTitle(bookmarks_item, u"Bookmark B");
  ASSERT_TRUE(item_a);
  ASSERT_TRUE(item_b);

  // Drag Bookmark B before Bookmark A.
  SimulateBookmarkDragAndDrop(action_menu, item_b, item_a,
                              views::MenuDelegate::DropPosition::kBefore);

  EXPECT_EQ(bb_node->children()[0], node_b);
  EXPECT_EQ(bb_node->children()[1], node_a);

  // Verify the live menu updated in place with Bookmark B before Bookmark A.
  views::MenuItemView* updated_b =
      FindMenuItemByTitle(bookmarks_item, u"Bookmark B");
  views::MenuItemView* updated_a =
      FindMenuItemByTitle(bookmarks_item, u"Bookmark A");
  ASSERT_TRUE(updated_b);
  ASSERT_TRUE(updated_a);
  EXPECT_LT(bookmarks_item->GetSubmenu()->GetIndexOf(updated_b),
            bookmarks_item->GetSubmenu()->GetIndexOf(updated_a));

  menu_control->CloseMenu();
}

IN_PROC_BROWSER_TEST_F(ActionAppMenuBrowserTest,
                       BookmarksDragAndDropToAndFromNestedFolder) {
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  bookmarks::test::WaitForBookmarkModelToLoad(model);
  const bookmarks::BookmarkNode* bb_node = model->bookmark_bar_node();
  const bookmarks::BookmarkNode* node_a =
      model->AddURL(bb_node, 0, u"Bookmark A", GURL("https://a.example.com"));
  const bookmarks::BookmarkNode* folder_b =
      model->AddFolder(bb_node, 1, u"Folder B");

  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);
  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);

  views::MenuItemView* root = action_menu->root_menu_item_for_testing();
  views::MenuItemView* bookmarks_item =
      root->GetMenuItemByID(kActionBookmarksSubmenu);
  ASSERT_TRUE(bookmarks_item);
  action_menu->WillShowMenu(bookmarks_item);

  views::MenuItemView* item_a =
      FindMenuItemByTitle(bookmarks_item, u"Bookmark A");
  views::MenuItemView* item_b =
      FindMenuItemByTitle(bookmarks_item, u"Folder B");
  ASSERT_TRUE(item_a);
  ASSERT_TRUE(item_b);

  // Drop Bookmark A onto empty Folder B.
  SimulateBookmarkDragAndDrop(action_menu, item_a, item_b,
                              views::MenuDelegate::DropPosition::kOn);
  ASSERT_EQ(folder_b->children().size(), 1u);
  EXPECT_EQ(folder_b->children()[0], node_a);

  // Verify Bookmark A now appears inside Folder B's submenu in the live menu.
  views::MenuItemView* updated_b =
      FindMenuItemByTitle(bookmarks_item, u"Folder B");
  ASSERT_TRUE(updated_b);
  views::MenuItemView* a_in_b = FindMenuItemByTitle(updated_b, u"Bookmark A");
  ASSERT_TRUE(a_in_b);

  // Drag Bookmark A back out of Folder B before Folder B.
  SimulateBookmarkDragAndDrop(action_menu, a_in_b, updated_b,
                              views::MenuDelegate::DropPosition::kBefore);
  EXPECT_TRUE(folder_b->children().empty());
  ASSERT_EQ(bb_node->children().size(), 2u);
  EXPECT_EQ(bb_node->children()[0], node_a);
  EXPECT_EQ(bb_node->children()[1], folder_b);

  menu_control->CloseMenu();
}

class ActionAppMenuWithSearchBrowserTest : public ActionAppMenuBrowserTest {
 public:
  ActionAppMenuWithSearchBrowserTest() {
    search_feature_list_.InitAndEnableFeature(features::kChroMenuSearch);
  }
  ~ActionAppMenuWithSearchBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList search_feature_list_;
};

IN_PROC_BROWSER_TEST_F(ActionAppMenuWithSearchBrowserTest,
                       ShowActionAppMenuWithSearch) {
  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);

  EXPECT_FALSE(menu_control->IsMenuShowing());
  EXPECT_FALSE(menu_control->GetActionAppMenuForTesting());

  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);

  EXPECT_TRUE(menu_control->IsMenuShowing());
  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);

  AppMenuSearchBarView* search_bar = action_menu->search_bar_for_testing();
  ASSERT_TRUE(search_bar);
  views::View* search_icon =
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          AppMenuSearchBarView::kSearchIconElementId,
          BrowserView::GetBrowserViewForBrowser(browser())
              ->GetElementContext());
  ASSERT_TRUE(search_icon);
  EXPECT_TRUE(search_icon->GetVisible());

  menu_control->CloseMenu();
  EXPECT_FALSE(menu_control->IsMenuShowing());
}

// A search query that appears only in an action's synonyms (never in a menu
// item title) and the action it is expected to surface.
struct SynonymSearchCase {
  std::u16string query;
  actions::ActionId action_id;
};

class ActionAppMenuSynonymSearchBrowserTest
    : public ActionAppMenuWithSearchBrowserTest,
      public testing::WithParamInterface<SynonymSearchCase> {};

// Searching for a synonym that does not appear in any menu item's title
// surfaces the action the synonym was registered for.
IN_PROC_BROWSER_TEST_P(ActionAppMenuSynonymSearchBrowserTest,
                       SearchMatchesActionSynonym) {
  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);

  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu_control->IsMenuShowing());
  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);

  AppMenuSearchBarView* search_bar = action_menu->search_bar_for_testing();
  ASSERT_TRUE(search_bar);
  views::MenuItemView* root = action_menu->root_menu_item_for_testing();
  ASSERT_TRUE(root);
  ASSERT_NE(root->GetMenuItemByID(kActionPrint), nullptr);

  search_bar->SetText(GetParam().query);

  EXPECT_NE(root->GetMenuItemByID(GetParam().action_id), nullptr);
  EXPECT_EQ(root->GetMenuItemByID(kActionPrint), nullptr);

  menu_control->CloseMenu();
  EXPECT_FALSE(menu_control->IsMenuShowing());
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ActionAppMenuSynonymSearchBrowserTest,
    testing::Values(
        SynonymSearchCase{u"vault", kActionShowPasswordManager},
        SynonymSearchCase{u"wallet", kActionShowPaymentMethods},
        SynonymSearchCase{u"zip", kActionShowContactInfo},
        SynonymSearchCase{u"yesterday", kActionShowHistory},
        SynonymSearchCase{u"star", kActionBookmarkThisTab},
        SynonymSearchCase{u"locate", kActionFind},
        SynonymSearchCase{u"adblock", kActionExtensionsSubmenuManageExtensions},
        SynonymSearchCase{u"toolbar", kActionBookmarkBarSubmenuAlwaysShow},
        SynonymSearchCase{u"open incognito window", kActionNewIncognitoWindow},
        SynonymSearchCase{u"magnify", kActionZoomPlus},
        SynonymSearchCase{u"zoom in", kActionZoomPlus},
        SynonymSearchCase{u"shrink", kActionZoomMinus},
        SynonymSearchCase{u"zoom out", kActionZoomMinus},
        SynonymSearchCase{u"maximize", kActionFullscreen},
        SynonymSearchCase{u"update", kActionAbout}));

#if !BUILDFLAG(IS_CHROMEOS)
// Profile-management and import actions are not shown in the app menu on
// ChromeOS.
INSTANTIATE_TEST_SUITE_P(
    NonChromeOS,
    ActionAppMenuSynonymSearchBrowserTest,
    testing::Values(SynonymSearchCase{u"friend", kActionOpenGuestProfile},
                    SynonymSearchCase{u"firefox", kActionImportSettings}));
#endif

class ActionAppMenuIsolatedModeSynonymSearchBrowserTest
    : public ActionAppMenuWithSearchBrowserTest {
 private:
  enterprise_isolated_mode::ScopedIsolatedModeOverrideForTesting
      scoped_isolated_mode_;
};

IN_PROC_BROWSER_TEST_F(ActionAppMenuIsolatedModeSynonymSearchBrowserTest,
                       SearchMatchesIsolatedWindowSynonym) {
  auto* root_action_item = BrowserActions::From(browser())->root_action_item();
  actions::ActionItem* isolated_action =
      actions::ActionManager::Get().FindAction(kActionNewIsolatedWindow,
                                               root_action_item);
  ASSERT_NE(isolated_action, nullptr) << "Isolated window action not found!";
  EXPECT_TRUE(isolated_action->GetEnabled());

  const auto& synonyms = isolated_action->GetSynonyms();
  EXPECT_TRUE(std::find(synonyms.begin(), synonyms.end(),
                        u"open incognito window") != synonyms.end());
}

// Activating a zoom in/out search result zooms the active tab, keeps the menu
// open, and updates that row's secondary title with the new zoom level.
IN_PROC_BROWSER_TEST_F(ActionAppMenuWithSearchBrowserTest,
                       ZoomSearchResultZoomsAndShowsNewLevel) {
  auto* const zoom_controller = zoom::ZoomController::FromWebContents(
      browser()->GetTabStripModel()->GetActiveWebContents());
  ASSERT_TRUE(zoom_controller);
  ASSERT_EQ(zoom_controller->GetZoomPercent(), 100);
  // The breadcrumb is the zoom submenu's text, without its mnemonic marker.
  const actions::ActionItem* const zoom_submenu =
      actions::ActionManager::Get().FindAction(
          kActionZoomSubmenu,
          BrowserActions::From(browser())->root_action_item());
  ASSERT_TRUE(zoom_submenu);
  const auto zoom_row_secondary_title = [&](int percent) {
    return l10n_util::GetStringFUTF16(
        IDS_APP_MENU_SEARCH_SECONDARY_TEXT_WITH_VALUE,
        std::u16string(zoom_submenu->GetText()), base::FormatPercent(percent));
  };

  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);
  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);
  action_menu->search_bar_for_testing()->SetText(u"Zoom");
  views::MenuItemView* root = action_menu->root_menu_item_for_testing();
  views::MenuItemView* zoom_in = root->GetMenuItemByID(kActionZoomPlus);
  views::MenuItemView* zoom_out = root->GetMenuItemByID(kActionZoomMinus);
  ASSERT_TRUE(zoom_in && zoom_out);
  // The level is shown as soon as the results appear, before any zoom change.
  EXPECT_EQ(zoom_in->secondary_title(), zoom_row_secondary_title(100));
  EXPECT_EQ(zoom_out->secondary_title(), zoom_row_secondary_title(100));

  // Activate the row as the user would with Enter.
  views::MenuController* controller = zoom_in->GetMenuController();
  ASSERT_TRUE(controller);
  controller->SelectItemAndOpenSubmenu(zoom_in);
  ui::KeyEvent enter(ui::EventType::kKeyPressed, ui::VKEY_RETURN, ui::EF_NONE);
  controller->OnWillDispatchKeyEvent(&enter);

  EXPECT_EQ(zoom_controller->GetZoomPercent(), 110);
  EXPECT_TRUE(menu_control->IsMenuShowing());
  ASSERT_EQ(root->GetMenuItemByID(kActionZoomPlus), zoom_in);
  EXPECT_EQ(controller->GetSelectedMenuItem(), zoom_in);
  EXPECT_EQ(zoom_in->secondary_title(), zoom_row_secondary_title(110));
  EXPECT_EQ(zoom_out->secondary_title(), zoom_row_secondary_title(110));

  menu_control->CloseMenu();
}

IN_PROC_BROWSER_TEST_F(ActionAppMenuWithSearchBrowserTest,
                       ShowActionAppMenuWithExtensionsSearchTwice) {
  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);

  EXPECT_FALSE(menu_control->IsMenuShowing());
  EXPECT_FALSE(menu_control->GetActionAppMenuForTesting());

  for (int i = 0; i < 2; ++i) {
    SCOPED_TRACE(i);
    menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
    ASSERT_TRUE(menu_control->IsMenuShowing());
    ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
    ASSERT_TRUE(action_menu);

    AppMenuSearchBarView* search_bar = action_menu->search_bar_for_testing();
    ASSERT_TRUE(search_bar);
    EXPECT_TRUE(search_bar->GetText().empty());
    views::MenuItemView* root = action_menu->root_menu_item_for_testing();
    ASSERT_TRUE(root);
    ASSERT_NE(root->GetMenuItemByID(kActionPrint), nullptr);

    search_bar->SetText(u"extensions");

    EXPECT_NE(root->GetMenuItemByID(kActionExtensionsSubmenuManageExtensions),
              nullptr);
    EXPECT_EQ(root->GetMenuItemByID(kActionPrint), nullptr);

    menu_control->CloseMenu();
    EXPECT_FALSE(menu_control->IsMenuShowing());
  }
}

IN_PROC_BROWSER_TEST_F(ActionAppMenuWithSearchBrowserTest,
                       SettingsSearchRowOpensSettingsSearch) {
  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);
  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);
  views::MenuItemView* root = action_menu->root_menu_item_for_testing();
  ASSERT_TRUE(root);

  // The query needs escaping both as a menu label and as a URL parameter.
  action_menu->search_bar_for_testing()->SetText(u"  site & data  ");
  views::MenuItemView* settings_search_item = FindMenuItemByTitle(
      root, ui::EscapeMenuLabelAmpersands(l10n_util::GetStringFUTF16(
                IDS_APP_MENU_SEARCH_IN_SETTINGS, u"site & data")));
  ASSERT_TRUE(settings_search_item);
  EXPECT_EQ(root->GetSubmenu()->GetMenuItems().back(), settings_search_item);

  const GURL expected_url("chrome://settings/?search=site+%26+data");
  content::TestNavigationObserver navigation_observer(expected_url);
  navigation_observer.StartWatchingNewWebContents();
  navigation_observer.WatchExistingWebContents();
  base::HistogramTester histogram_tester;
  action_menu->ExecuteCommand(settings_search_item->GetCommand(),
                              /*mouse_event_flags=*/0);
  menu_control->CloseMenu();
  navigation_observer.Wait();

  EXPECT_EQ(browser()
                ->GetTabStripModel()
                ->GetActiveWebContents()
                ->GetLastCommittedURL(),
            expected_url);
  histogram_tester.ExpectUniqueSample("WrenchMenu.MenuAction",
                                      MENU_ACTION_SEARCH_IN_SETTINGS, 1);
  histogram_tester.ExpectTotalCount("WrenchMenu.TimeToAction.SearchInSettings",
                                    1);
}

class ActionAppMenuWithOtherDeviceTabsBrowserTest
    : public ActionAppMenuBrowserTest {
 public:
  explicit ActionAppMenuWithOtherDeviceTabsBrowserTest(
      bool enable_cross_device_signin = true) {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
    feature_list_.InitWithFeatureStates(
        {{syncer::kCrossDeviceTabsInAppMenu, true},
         { switches::kCrossDeviceSigninFromDesktop,
           enable_cross_device_signin }});
#else
    feature_list_.InitAndEnableFeature(syncer::kCrossDeviceTabsInAppMenu);
#endif
  }

  void SetSessionVisibility(RecentTabsBuilderTestHelper& helper,
                            size_t session_index,
                            sync_sessions::SessionVisibility visibility) {
    const std::string session_tag =
        "session_tag" +
        base::NumberToString(helper.GetSessionID(session_index).id());
    sync_sessions::SessionSyncPrefs(browser()->GetProfile()->GetPrefs())
        .SetSessionVisibility(session_tag, visibility);
  }

  // Returns the New badge storage, with the profile moved past the new-profile
  // grace period that suppresses New badges.
  user_education::UserEducationStorageService& GetNewBadgeStorage() {
    auto& storage = UserEducationServiceFactory::GetForBrowserContext(
                        browser()->GetProfile())
                        ->user_education_storage_service();
    storage.set_profile_creation_time_for_testing(base::Time::Now() -
                                                  base::Days(30));
    return storage;
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class ActionAppMenuWithoutOtherDeviceTabsBrowserTest
    : public ActionAppMenuBrowserTest {
 public:
  ActionAppMenuWithoutOtherDeviceTabsBrowserTest() {
    feature_list_.InitAndDisableFeature(syncer::kCrossDeviceTabsInAppMenu);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ActionAppMenuWithOtherDeviceTabsBrowserTest,
                       BuildOtherDeviceTabsActions) {
  std::unique_ptr<syncer::DataTypeProcessor> sync_processor =
      StartSessionSync();

  const base::Time now = base::Time::Now();
  RecentTabsBuilderTestHelper helper;
  helper.AddSession();
  helper.AddWindow(0);
  helper.AddTabWithInfo(0, 0, now - base::Minutes(10), u"Older");
  helper.AddTabWithInfo(0, 0, now - base::Minutes(5), u"Newest");
  helper.AddSession();
  helper.AddWindow(1);
  helper.AddTabWithInfo(1, 0, now - base::Minutes(20), u"Oldest");
  helper.ExportToSessionSync(sync_processor.get());

  testing::NiceMock<MockAppMenuHost> host;
  RecentTabsDynamicMenu dynamic_menu(browser(), &host);
  std::unique_ptr<actions::ActionItem> root =
      actions::ActionItem::Builder().Build();
  dynamic_menu.BuildOtherDeviceTabsActions(root.get());

  EXPECT_THAT(GetItemsDepthFirst(root.get()),
              ElementsAre(GetSessionName(helper, 0), u"Newest", u"Older", u"",
                          GetSessionName(helper, 1), u"Oldest"));

  const std::vector<RecentTabItem> items =
      RecentTabsBuilder::BuildOtherDeviceTabs(browser());
  ASSERT_FALSE(items.empty());
  const GURL expected_url = items.back().url();

  const int initial_tab_count = browser()->GetTabStripModel()->count();
  base::UserActionTester user_action_tester;
  // Invoke the "Oldest" tab on the second device.
  ASSERT_EQ(6u, root->GetChildren().children().size());
  root->GetChildren().children()[5]->GetActionItem()->InvokeAction();
  EXPECT_EQ(initial_tab_count + 1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(
      expected_url,
      browser()->GetTabStripModel()->GetActiveWebContents()->GetVisibleURL());
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "WrenchMenu_OpenRecentTabFromDevice"));
}

IN_PROC_BROWSER_TEST_F(ActionAppMenuWithOtherDeviceTabsBrowserTest,
                       OtherDeviceTabsSubmenu) {
  std::unique_ptr<syncer::DataTypeProcessor> sync_processor =
      StartSessionSync();

  const base::Time now = base::Time::Now();
  RecentTabsBuilderTestHelper helper;
  helper.AddSession();
  helper.AddWindow(0);
  helper.AddTabWithInfo(0, 0, now - base::Minutes(5), u"Remote Tab");
  helper.ExportToSessionSync(sync_processor.get());

  const std::vector<RecentTabItem> items =
      RecentTabsBuilder::BuildOtherDeviceTabs(browser());
  ASSERT_EQ(2u, items.size());
  const GURL expected_url = items[1].url();

  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);

  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);

  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);

  views::MenuItemView* root = action_menu->root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* other_device_tabs_item =
      root->GetMenuItemByID(kActionOtherDeviceTabsSubmenu);
  ASSERT_TRUE(other_device_tabs_item);
  EXPECT_TRUE(other_device_tabs_item->GetVisible());
  EXPECT_TRUE(other_device_tabs_item->GetEnabled());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_OTHER_DEVICE_TABS_MENU),
            other_device_tabs_item->title());
  EXPECT_FALSE(other_device_tabs_item->GetIcon().IsEmpty());
  EXPECT_TRUE(other_device_tabs_item->HasSubmenu());
  EXPECT_EQ(AppMenuModel::kOtherDeviceTabsMenuItem,
            other_device_tabs_item->GetProperty(views::kElementIdentifierKey));

  // Exercise dynamic submenu population via WillShowMenu.
  action_menu->WillShowMenu(other_device_tabs_item);
  EXPECT_TRUE(other_device_tabs_item->HasSubmenu());

  views::MenuItemView* recent_tabs_item =
      root->GetMenuItemByID(kActionRecentTabsSubmenu);
  ASSERT_TRUE(recent_tabs_item);

  views::MenuItemView* downloads_item =
      root->GetMenuItemByID(kActionShowDownloadsPage);
  ASSERT_TRUE(downloads_item);

  views::SubmenuView* submenu = root->GetSubmenu();
  std::optional<size_t> recent_tabs_index =
      submenu->GetIndexOf(recent_tabs_item);
  std::optional<size_t> other_device_tabs_index =
      submenu->GetIndexOf(other_device_tabs_item);
  std::optional<size_t> downloads_index = submenu->GetIndexOf(downloads_item);

  ASSERT_TRUE(recent_tabs_index.has_value());
  ASSERT_TRUE(other_device_tabs_index.has_value());
  ASSERT_TRUE(downloads_index.has_value());

  EXPECT_EQ(recent_tabs_index.value() + 1, other_device_tabs_index.value());
  EXPECT_EQ(other_device_tabs_index.value() + 1, downloads_index.value());

  views::MenuItemView* tab_item =
      FindMenuItemByTitle(other_device_tabs_item, u"Remote Tab");
  ASSERT_TRUE(tab_item);

  const int initial_tab_count = browser()->GetTabStripModel()->count();
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  action_menu->ExecuteCommand(tab_item->GetCommand(), 0);

  EXPECT_EQ(initial_tab_count + 1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(
      expected_url,
      browser()->GetTabStripModel()->GetActiveWebContents()->GetVisibleURL());
  histogram_tester.ExpectBucketCount("WrenchMenu.MenuAction",
                                     MENU_ACTION_OTHER_DEVICE_TAB, 1);
  histogram_tester.ExpectTotalCount(
      "WrenchMenu.TimeToAction.OpenOtherDeviceTab", 1);
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "WrenchMenu_OpenRecentTabFromDevice"));

  menu_control->CloseMenu();
}

IN_PROC_BROWSER_TEST_F(ActionAppMenuWithOtherDeviceTabsBrowserTest,
                       OtherDeviceTabsSubmenuMoreTabsFlyout) {
  std::unique_ptr<syncer::DataTypeProcessor> sync_processor =
      StartSessionSync();

  const base::Time now = base::Time::Now();
  RecentTabsBuilderTestHelper helper;
  helper.AddSession();
  helper.AddWindow(0);
  for (int i = 0; i < 12; ++i) {
    helper.AddTabWithInfo(0, 0, now - base::Minutes(i),
                          u"Tab " + base::NumberToString16(i));
  }
  helper.ExportToSessionSync(sync_processor.get());
  const GURL expected_url = RecentTabsBuilder::BuildOtherDeviceTabs(browser())
                                .back()
                                .children()[1]
                                .url();

  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);
  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);
  views::MenuItemView* other_device_tabs_item =
      action_menu->root_menu_item_for_testing()->GetMenuItemByID(
          kActionOtherDeviceTabsSubmenu);
  ASSERT_TRUE(other_device_tabs_item);
  action_menu->WillShowMenu(other_device_tabs_item);

  // A single device shows 10 tabs inline and the other 2 in a flyout.
  EXPECT_TRUE(FindMenuItemByTitle(other_device_tabs_item, u"Tab 9"));
  EXPECT_FALSE(FindMenuItemByTitle(other_device_tabs_item, u"Tab 10"));
  views::MenuItemView* flyout_item = FindMenuItemByTitle(
      other_device_tabs_item,
      l10n_util::GetPluralStringFUTF16(IDS_OTHER_DEVICE_TABS_SEE_MORE_TABS, 2));
  ASSERT_TRUE(flyout_item);
  EXPECT_EQ(remote_tabs_menu_util::GetDeviceFormFactorIcon(
                syncer::DeviceInfo::FormFactor::kDesktop),
            flyout_item->GetIcon());
  ASSERT_TRUE(flyout_item->HasSubmenu());
  EXPECT_EQ(2u, flyout_item->GetSubmenu()->GetMenuItems().size());
  EXPECT_TRUE(FindMenuItemByTitle(flyout_item, u"Tab 10"));
  views::MenuItemView* tab_item = FindMenuItemByTitle(flyout_item, u"Tab 11");
  ASSERT_TRUE(tab_item);

  const int initial_tab_count = browser()->GetTabStripModel()->count();
  base::HistogramTester histogram_tester;
  action_menu->ExecuteCommand(tab_item->GetCommand(), 0);
  EXPECT_EQ(initial_tab_count + 1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(
      expected_url,
      browser()->GetTabStripModel()->GetActiveWebContents()->GetVisibleURL());
  histogram_tester.ExpectBucketCount("WrenchMenu.MenuAction",
                                     MENU_ACTION_OTHER_DEVICE_TAB, 1);

  menu_control->CloseMenu();
}

IN_PROC_BROWSER_TEST_F(ActionAppMenuWithOtherDeviceTabsBrowserTest,
                       OtherDeviceTabsSubmenuLiveRebuildCrossingCapThresholds) {
  std::unique_ptr<syncer::DataTypeProcessor> sync_processor =
      StartSessionSync();

  const base::Time now = base::Time::Now();
  RecentTabsBuilderTestHelper helper;
  auto add_device = [&](int device_index, int base_minutes_ago) {
    helper.AddSession();
    helper.AddWindow(device_index);
    for (int i = 0; i < 12; ++i) {
      helper.AddTabWithInfo(device_index, 0,
                            now - base::Minutes(base_minutes_ago + i),
                            u"D" + base::NumberToString16(device_index) +
                                u" Tab " + base::NumberToString16(i));
    }
  };

  add_device(/*device_index=*/0, /*base_minutes_ago=*/60);
  helper.ExportToSessionSync(sync_processor.get());

  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);
  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);
  views::MenuItemView* other_device_tabs_item =
      action_menu->root_menu_item_for_testing()->GetMenuItemByID(
          kActionOtherDeviceTabsSubmenu);
  ASSERT_TRUE(other_device_tabs_item);
  action_menu->WillShowMenu(other_device_tabs_item);

  auto find_flyouts = [&](int hidden_tab_count) {
    const std::u16string label = l10n_util::GetPluralStringFUTF16(
        IDS_OTHER_DEVICE_TABS_SEE_MORE_TABS, hidden_tab_count);
    std::vector<views::MenuItemView*> flyouts;
    for (views::MenuItemView* item :
         other_device_tabs_item->GetSubmenu()->GetMenuItems()) {
      if (item->title() == label) {
        flyouts.push_back(item);
      }
    }
    return flyouts;
  };

  // 1 device: 10 inline tabs + 2-tab flyout.
  EXPECT_TRUE(FindMenuItemByTitle(other_device_tabs_item, u"D0 Tab 9"));
  EXPECT_FALSE(FindMenuItemByTitle(other_device_tabs_item, u"D0 Tab 10"));
  std::vector<views::MenuItemView*> flyouts = find_flyouts(2);
  ASSERT_EQ(1u, flyouts.size());
  ASSERT_TRUE(flyouts[0]->HasSubmenu());
  EXPECT_EQ(2u, flyouts[0]->GetSubmenu()->GetMenuItems().size());
  EXPECT_TRUE(FindMenuItemByTitle(flyouts[0], u"D0 Tab 10"));

  // Add a second device with 12 tabs live (crossing the 1 -> 2 cap threshold:
  // 5 inline tabs + 7-tab flyout per device).
  add_device(/*device_index=*/1, /*base_minutes_ago=*/40);
  helper.ExportToSessionSync(sync_processor.get());

  EXPECT_TRUE(FindMenuItemByTitle(other_device_tabs_item, u"D1 Tab 4"));
  EXPECT_FALSE(FindMenuItemByTitle(other_device_tabs_item, u"D1 Tab 5"));
  EXPECT_TRUE(FindMenuItemByTitle(other_device_tabs_item, u"D0 Tab 4"));
  EXPECT_FALSE(FindMenuItemByTitle(other_device_tabs_item, u"D0 Tab 5"));
  EXPECT_TRUE(find_flyouts(2).empty());
  flyouts = find_flyouts(7);
  ASSERT_EQ(2u, flyouts.size());
  ASSERT_TRUE(flyouts[0]->HasSubmenu());
  EXPECT_EQ(7u, flyouts[0]->GetSubmenu()->GetMenuItems().size());
  EXPECT_TRUE(FindMenuItemByTitle(flyouts[0], u"D1 Tab 5"));
  ASSERT_TRUE(flyouts[1]->HasSubmenu());
  EXPECT_EQ(7u, flyouts[1]->GetSubmenu()->GetMenuItems().size());
  EXPECT_TRUE(FindMenuItemByTitle(flyouts[1], u"D0 Tab 5"));

  // Add two more devices with 12 tabs each live (crossing the 2 -> 4 cap
  // threshold: 3 inline tabs + 9-tab flyout per device).
  add_device(/*device_index=*/2, /*base_minutes_ago=*/20);
  add_device(/*device_index=*/3, /*base_minutes_ago=*/0);
  helper.ExportToSessionSync(sync_processor.get());

  for (int d = 0; d < 4; ++d) {
    const std::u16string prefix = u"D" + base::NumberToString16(d) + u" Tab ";
    EXPECT_TRUE(FindMenuItemByTitle(other_device_tabs_item, prefix + u"2"));
    EXPECT_FALSE(FindMenuItemByTitle(other_device_tabs_item, prefix + u"3"));
  }
  EXPECT_TRUE(find_flyouts(7).empty());
  flyouts = find_flyouts(9);
  ASSERT_EQ(4u, flyouts.size());
  for (size_t i = 0; i < 4; ++i) {
    ASSERT_TRUE(flyouts[i]->HasSubmenu());
    EXPECT_EQ(9u, flyouts[i]->GetSubmenu()->GetMenuItems().size());
    const std::u16string first_overflow_tab =
        u"D" + base::NumberToString16(3 - i) + u" Tab 3";
    EXPECT_TRUE(FindMenuItemByTitle(flyouts[i], first_overflow_tab));
  }

  views::MenuItemView* flyout_tab =
      FindMenuItemByTitle(flyouts[0], u"D3 Tab 3");
  ASSERT_TRUE(flyout_tab);
  const int initial_tab_count = browser()->GetTabStripModel()->count();
  action_menu->ExecuteCommand(flyout_tab->GetCommand(), 0);
  EXPECT_EQ(initial_tab_count + 1, browser()->GetTabStripModel()->count());

  // Shrink back from 4 -> 1 device live: returns to 10 inline + 2-tab flyout.
  sync_sessions::OpenTabsUIDelegate* open_tabs =
      SessionSyncServiceFactory::GetForProfile(browser()->GetProfile())
          ->GetOpenTabsUIDelegate();
  ASSERT_TRUE(open_tabs);
  for (int device_index : {3, 2, 1}) {
    open_tabs->DeleteForeignSession(
        "session_tag" +
        base::NumberToString(helper.GetSessionID(device_index).id()));
  }

  EXPECT_TRUE(FindMenuItemByTitle(other_device_tabs_item, u"D0 Tab 9"));
  EXPECT_FALSE(FindMenuItemByTitle(other_device_tabs_item, u"D0 Tab 10"));
  EXPECT_FALSE(FindMenuItemByTitle(other_device_tabs_item, u"D1 Tab 0"));
  EXPECT_TRUE(find_flyouts(9).empty());
  flyouts = find_flyouts(2);
  ASSERT_EQ(1u, flyouts.size());
  ASSERT_TRUE(flyouts[0]->HasSubmenu());
  EXPECT_EQ(2u, flyouts[0]->GetSubmenu()->GetMenuItems().size());
  views::MenuItemView* final_flyout_tab =
      FindMenuItemByTitle(flyouts[0], u"D0 Tab 10");
  ASSERT_TRUE(final_flyout_tab);
  action_menu->ExecuteCommand(final_flyout_tab->GetCommand(), 0);
  EXPECT_EQ(initial_tab_count + 2, browser()->GetTabStripModel()->count());

  menu_control->CloseMenu();
}

IN_PROC_BROWSER_TEST_F(ActionAppMenuWithOtherDeviceTabsBrowserTest,
                       OtherDeviceTabsSubmenuDeviceWithoutTabs) {
  std::unique_ptr<syncer::DataTypeProcessor> sync_processor =
      StartSessionSync();

  const base::Time now = base::Time::Now();
  RecentTabsBuilderTestHelper helper;
  helper.AddSession();
  helper.AddWindow(0);
  helper.AddSession();
  helper.AddWindow(1);
  helper.AddTabWithInfo(1, 0, now - base::Minutes(5), u"Remote Tab");
  helper.ExportToSessionSync(sync_processor.get());

  const std::u16string empty_state_label = l10n_util::GetStringFUTF16(
      IDS_OTHER_DEVICE_TABS_NO_OPEN_TABS, GetSessionName(helper, 0));

  testing::NiceMock<MockAppMenuHost> host;
  RecentTabsDynamicMenu dynamic_menu(browser(), &host);
  std::unique_ptr<actions::ActionItem> action_root =
      actions::ActionItem::Builder().Build();
  dynamic_menu.BuildOtherDeviceTabsActions(action_root.get());
  EXPECT_THAT(GetItemsDepthFirst(action_root.get()),
              ElementsAre(empty_state_label, u"", GetSessionName(helper, 1),
                          u"Remote Tab"));

  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);
  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);
  views::MenuItemView* other_device_tabs_item =
      action_menu->root_menu_item_for_testing()->GetMenuItemByID(
          kActionOtherDeviceTabsSubmenu);
  ASSERT_TRUE(other_device_tabs_item);
  action_menu->WillShowMenu(other_device_tabs_item);

  std::vector<std::u16string> titles;
  for (views::MenuItemView* item :
       other_device_tabs_item->GetSubmenu()->GetMenuItems()) {
    titles.push_back(item->title());
  }
  EXPECT_THAT(titles, ElementsAre(empty_state_label, GetSessionName(helper, 1),
                                  u"Remote Tab"));

  views::MenuItemView* empty_state_item =
      FindMenuItemByTitle(other_device_tabs_item, empty_state_label);
  ASSERT_TRUE(empty_state_item);
  EXPECT_EQ(views::MenuItemView::Type::kTitle, empty_state_item->GetType());
  EXPECT_FALSE(empty_state_item->GetEnabled());

  menu_control->CloseMenu();
}

IN_PROC_BROWSER_TEST_F(ActionAppMenuWithOtherDeviceTabsBrowserTest,
                       OtherDeviceTabsSubmenuIncognito) {
  SignIn();
  AppMenuControl* menu_control = GetMenuControl(CreateIncognitoBrowser());
  ASSERT_TRUE(menu_control);

  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);

  views::MenuItemView* root = action_menu->root_menu_item_for_testing();
  ASSERT_TRUE(root);
  EXPECT_EQ(nullptr, root->GetMenuItemByID(kActionOtherDeviceTabsSubmenu));

  menu_control->CloseMenu();
}

IN_PROC_BROWSER_TEST_F(ActionAppMenuWithOtherDeviceTabsBrowserTest,
                       OtherDeviceTabsSubmenuHiddenWhenSignedOut) {
  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);

  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);
  EXPECT_EQ(nullptr, action_menu->root_menu_item_for_testing()->GetMenuItemByID(
                         kActionOtherDeviceTabsSubmenu));
  menu_control->CloseMenu();

  SignInWithTabAndHistorySync();
  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
  action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);
  EXPECT_NE(nullptr, action_menu->root_menu_item_for_testing()->GetMenuItemByID(
                         kActionOtherDeviceTabsSubmenu));
  menu_control->CloseMenu();
}

IN_PROC_BROWSER_TEST_F(ActionAppMenuWithOtherDeviceTabsBrowserTest,
                       OtherDeviceTabsSubmenuHiddenWhenNotEligible) {
  SignInWithTabAndHistorySync();
  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);

  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
  EXPECT_NE(nullptr, menu_control->GetActionAppMenuForTesting()
                         ->root_menu_item_for_testing()
                         ->GetMenuItemByID(kActionOtherDeviceTabsSubmenu));
  menu_control->CloseMenu();

  PrefService* pref_service = browser()->GetProfile()->GetPrefs();
  pref_service->SetBoolean(prefs::kSavingBrowserHistoryDisabled, true);
  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
  EXPECT_EQ(nullptr, menu_control->GetActionAppMenuForTesting()
                         ->root_menu_item_for_testing()
                         ->GetMenuItemByID(kActionOtherDeviceTabsSubmenu));
  menu_control->CloseMenu();

  pref_service->SetBoolean(prefs::kSavingBrowserHistoryDisabled, false);
  pref_service->SetBoolean(syncer::prefs::internal::kSyncManaged, true);
  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
  EXPECT_EQ(nullptr, menu_control->GetActionAppMenuForTesting()
                         ->root_menu_item_for_testing()
                         ->GetMenuItemByID(kActionOtherDeviceTabsSubmenu));
  menu_control->CloseMenu();
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
IN_PROC_BROWSER_TEST_F(ActionAppMenuWithOtherDeviceTabsBrowserTest,
                       OtherDeviceTabsSubmenuLocalHistorySyncOff) {
  SignIn();

  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);
  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);

  views::MenuItemView* other_device_tabs_item =
      action_menu->root_menu_item_for_testing()->GetMenuItemByID(
          kActionOtherDeviceTabsSubmenu);
  ASSERT_TRUE(other_device_tabs_item);
  action_menu->WillShowMenu(other_device_tabs_item);

  const std::u16string expected_header = l10n_util::GetStringUTF16(
      IDS_SEND_TAB_TO_SELF_NO_OTHER_DEVICE_FOUND_TITLE);
  const std::u16string expected_action =
      l10n_util::GetStringUTF16(IDS_OTHER_DEVICE_TABS_SYNC_HISTORY);

  views::SubmenuView* submenu = other_device_tabs_item->GetSubmenu();
  ASSERT_TRUE(submenu);
  ASSERT_EQ(2u, submenu->GetMenuItems().size());

  views::MenuItemView* header_item = submenu->GetMenuItemAt(0);
  EXPECT_EQ(expected_header, header_item->title());
  EXPECT_EQ(views::MenuItemView::Type::kTitle, header_item->GetType());
  EXPECT_FALSE(header_item->GetEnabled());

  views::MenuItemView* sync_history_item = submenu->GetMenuItemAt(1);
  EXPECT_EQ(expected_action, sync_history_item->title());
  EXPECT_TRUE(sync_history_item->GetEnabled());
  EXPECT_FALSE(sync_history_item->GetIcon().IsEmpty());

  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  action_menu->ExecuteCommand(sync_history_item->GetCommand(), 0);
  menu_control->CloseMenu();

  histogram_tester.ExpectBucketCount(
      "WrenchMenu.MenuAction", MENU_ACTION_OTHER_DEVICE_TABS_SYNC_HISTORY, 1);
  histogram_tester.ExpectTotalCount(
      "WrenchMenu.TimeToAction.OtherDeviceTabsSyncHistory", 1);
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "Signin_Signin_FromOtherDeviceTabsMenu"));
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

IN_PROC_BROWSER_TEST_F(ActionAppMenuWithOtherDeviceTabsBrowserTest,
                       OtherDeviceTabsMiddleClickKeepsMenuOpen) {
  std::unique_ptr<syncer::DataTypeProcessor> sync_processor =
      StartSessionSync();

  const base::Time now = base::Time::Now();
  RecentTabsBuilderTestHelper helper;
  helper.AddSession();
  helper.AddWindow(0);
  // Add enough tabs (> kMaxInlineTabsSingleDevice) so that the device has both
  // inline tabs and a "More tabs" overflow submenu.
  for (int i = 0; i < 12; ++i) {
    helper.AddTabWithInfo(0, 0, now - base::Minutes(20 - i),
                          u"Remote Tab " + base::NumberToString16(i));
  }
  helper.ExportToSessionSync(sync_processor.get());

  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);
  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);

  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);
  views::MenuItemView* other_device_tabs_item =
      action_menu->root_menu_item_for_testing()->GetMenuItemByID(
          kActionOtherDeviceTabsSubmenu);
  ASSERT_TRUE(other_device_tabs_item);
  action_menu->WillShowMenu(other_device_tabs_item);

  views::MenuItemView* inline_tab_item =
      FindMenuItemByTitle(other_device_tabs_item, u"Remote Tab 11");
  ASSERT_TRUE(inline_tab_item);

  auto make_mouse_release = [](int flags, int changed_flags) {
    return ui::MouseEvent(ui::EventType::kMouseReleased, gfx::Point(),
                          gfx::Point(), base::TimeTicks(), flags,
                          changed_flags);
  };
  const ui::MouseEvent middle_click = make_mouse_release(
      ui::EF_MIDDLE_MOUSE_BUTTON, ui::EF_MIDDLE_MOUSE_BUTTON);
  const ui::MouseEvent shift_middle_click =
      make_mouse_release(ui::EF_MIDDLE_MOUSE_BUTTON | ui::EF_SHIFT_DOWN,
                         ui::EF_MIDDLE_MOUSE_BUTTON);
  const ui::MouseEvent left_click =
      make_mouse_release(ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);

  EXPECT_TRUE(action_menu->IsTriggerableEvent(inline_tab_item, middle_click));
  EXPECT_TRUE(action_menu->ShouldExecuteCommandWithoutClosingMenu(
      inline_tab_item->GetCommand(), middle_click));
  EXPECT_FALSE(action_menu->ShouldExecuteCommandWithoutClosingMenu(
      inline_tab_item->GetCommand(), shift_middle_click));
  EXPECT_FALSE(action_menu->ShouldExecuteCommandWithoutClosingMenu(
      inline_tab_item->GetCommand(), left_click));

  // Middle-clicking the remote tab opens it in the background (without
  // switching away from the currently active WebContents).
  const int initial_tab_count = browser()->GetTabStripModel()->count();
  content::WebContents* const initial_active_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  action_menu->ExecuteCommand(inline_tab_item->GetCommand(),
                              ui::EF_MIDDLE_MOUSE_BUTTON);
  EXPECT_TRUE(menu_control->IsMenuShowing());
  EXPECT_EQ(initial_tab_count + 1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(initial_active_contents,
            browser()->GetTabStripModel()->GetActiveWebContents());

  // Overflow tabs inside the "More tabs" flyout also support middle-click,
  // while the flyout item itself does not.
  views::MenuItemView* more_tabs_item = nullptr;
  for (views::MenuItemView* item :
       other_device_tabs_item->GetSubmenu()->GetMenuItems()) {
    if (item->HasSubmenu()) {
      more_tabs_item = item;
      break;
    }
  }
  ASSERT_TRUE(more_tabs_item);
  EXPECT_FALSE(action_menu->ShouldExecuteCommandWithoutClosingMenu(
      more_tabs_item->GetCommand(), middle_click));

  views::MenuItemView* overflow_tab_item =
      FindMenuItemByTitle(more_tabs_item, u"Remote Tab 0");
  ASSERT_TRUE(overflow_tab_item);
  EXPECT_TRUE(action_menu->IsTriggerableEvent(overflow_tab_item, middle_click));
  EXPECT_TRUE(action_menu->ShouldExecuteCommandWithoutClosingMenu(
      overflow_tab_item->GetCommand(), middle_click));

  menu_control->CloseMenu();
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
IN_PROC_BROWSER_TEST_F(ActionAppMenuWithOtherDeviceTabsBrowserTest,
                       OtherDeviceTabsSubmenuZeroOtherDevices) {
  std::unique_ptr<syncer::DataTypeProcessor> sync_processor =
      StartSessionSync();

  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);
  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);

  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);
  views::MenuItemView* other_device_tabs_item =
      action_menu->root_menu_item_for_testing()->GetMenuItemByID(
          kActionOtherDeviceTabsSubmenu);
  ASSERT_TRUE(other_device_tabs_item);
  action_menu->WillShowMenu(other_device_tabs_item);

  const std::u16string expected_header = l10n_util::GetStringUTF16(
      IDS_SEND_TAB_TO_SELF_NO_OTHER_DEVICE_FOUND_TITLE);
  const std::u16string expected_action =
      l10n_util::GetStringUTF16(IDS_SEND_TAB_TO_SELF_SIGN_IN_ON_PHONE);

  views::SubmenuView* submenu = other_device_tabs_item->GetSubmenu();
  ASSERT_TRUE(submenu);
  ASSERT_THAT(
      submenu->GetMenuItems(),
      ElementsAre(Property(&views::MenuItemView::title, expected_header),
                  Property(&views::MenuItemView::title, expected_action)));

  views::MenuItemView* header_item = submenu->GetMenuItemAt(0);
  EXPECT_EQ(views::MenuItemView::Type::kTitle, header_item->GetType());
  EXPECT_FALSE(header_item->GetEnabled());

  views::MenuItemView* sign_in_item = submenu->GetMenuItemAt(1);
  EXPECT_TRUE(sign_in_item->GetEnabled());
  EXPECT_FALSE(sign_in_item->GetIcon().IsEmpty());

  base::HistogramTester histogram_tester;
  action_menu->ExecuteCommand(sign_in_item->GetCommand(), 0);
  menu_control->CloseMenu();

  histogram_tester.ExpectBucketCount(
      "WrenchMenu.MenuAction", MENU_ACTION_OTHER_DEVICE_TABS_SIGN_IN_ON_PHONE,
      1);
  histogram_tester.ExpectTotalCount(
      "WrenchMenu.TimeToAction.OtherDeviceTabsSignInOnPhone", 1);
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.OpenedQrCodeBubble",
      CrossDeviceSigninPromoEntryPoint::kOtherDeviceTabsMenu, 1);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return IsCrossDeviceSigninPromoBubbleOpen(browser()->GetProfile());
  }));
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

IN_PROC_BROWSER_TEST_F(ActionAppMenuWithOtherDeviceTabsBrowserTest,
                       OtherDeviceTabsSubmenuLoadingState) {
  std::unique_ptr<syncer::DataTypeProcessor> sync_processor =
      StartSessionSync(/*complete_initial_sync=*/false);
  ASSERT_EQ(nullptr,
            SessionSyncServiceFactory::GetForProfile(browser()->GetProfile())
                ->GetOpenTabsUIDelegate());

  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);
  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);

  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);
  views::MenuItemView* other_device_tabs_item =
      action_menu->root_menu_item_for_testing()->GetMenuItemByID(
          kActionOtherDeviceTabsSubmenu);
  ASSERT_TRUE(other_device_tabs_item);
  action_menu->WillShowMenu(other_device_tabs_item);

  views::SubmenuView* submenu = other_device_tabs_item->GetSubmenu();
  ASSERT_TRUE(submenu);
  EXPECT_EQ(1u, submenu->children().size());
  ASSERT_THAT(
      submenu->GetMenuItems(),
      ElementsAre(Property(&views::MenuItemView::title,
                           l10n_util::GetStringUTF16(IDS_HISTORY_LOADING))));
  views::MenuItemView* loading_item = submenu->GetMenuItemAt(0);
  EXPECT_EQ(views::MenuItemView::Type::kTitle, loading_item->GetType());
  EXPECT_FALSE(loading_item->GetEnabled());

  // Once initial sync completes with no other devices, the submenu updates live
  // from the loading placeholder to the empty state.
  RecentTabsBuilderTestHelper().ExportToSessionSync(sync_processor.get());
  submenu = other_device_tabs_item->GetSubmenu();
  ASSERT_TRUE(submenu);
  std::vector<std::u16string> expected_titles = {l10n_util::GetStringUTF16(
      IDS_SEND_TAB_TO_SELF_NO_OTHER_DEVICE_FOUND_TITLE)};
  if (switches::IsCrossDeviceSigninFromDesktopEnabled()) {
    expected_titles.push_back(
        l10n_util::GetStringUTF16(IDS_SEND_TAB_TO_SELF_SIGN_IN_ON_PHONE));
  }
  EXPECT_EQ(expected_titles.size(), submenu->children().size());
  std::vector<std::u16string> actual_titles;
  for (views::MenuItemView* item : submenu->GetMenuItems()) {
    actual_titles.push_back(item->title());
  }
  EXPECT_THAT(actual_titles, testing::ElementsAreArray(expected_titles));

  menu_control->CloseMenu();
}

class ActionAppMenuWithOtherDeviceTabsCrossDeviceSigninOffBrowserTest
    : public ActionAppMenuWithOtherDeviceTabsBrowserTest {
 public:
  ActionAppMenuWithOtherDeviceTabsCrossDeviceSigninOffBrowserTest()
      : ActionAppMenuWithOtherDeviceTabsBrowserTest(
            /*enable_cross_device_signin=*/false) {
    visibility_feature_.InitAndEnableFeature(
        syncer::kDeviceTabVisibilitySettings);
  }

 private:
  base::test::ScopedFeatureList visibility_feature_;
};

IN_PROC_BROWSER_TEST_F(
    ActionAppMenuWithOtherDeviceTabsCrossDeviceSigninOffBrowserTest,
    OtherDeviceTabsSubmenuZeroOtherDevicesWithoutSignInPrompt) {
  ASSERT_FALSE(switches::IsCrossDeviceSigninFromDesktopEnabled());
  std::unique_ptr<syncer::DataTypeProcessor> sync_processor =
      StartSessionSync();

  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);
  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);

  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);
  views::MenuItemView* other_device_tabs_item =
      action_menu->root_menu_item_for_testing()->GetMenuItemByID(
          kActionOtherDeviceTabsSubmenu);
  ASSERT_TRUE(other_device_tabs_item);
  action_menu->WillShowMenu(other_device_tabs_item);

  const std::u16string expected_header = l10n_util::GetStringUTF16(
      IDS_SEND_TAB_TO_SELF_NO_OTHER_DEVICE_FOUND_TITLE);
  views::SubmenuView* submenu = other_device_tabs_item->GetSubmenu();
  ASSERT_TRUE(submenu);
  EXPECT_EQ(1u, submenu->children().size());
  ASSERT_THAT(
      submenu->GetMenuItems(),
      ElementsAre(Property(&views::MenuItemView::title, expected_header)));
  views::MenuItemView* header_item = submenu->GetMenuItemAt(0);
  EXPECT_EQ(views::MenuItemView::Type::kTitle, header_item->GetType());
  EXPECT_FALSE(header_item->GetEnabled());

  menu_control->CloseMenu();
}

IN_PROC_BROWSER_TEST_F(ActionAppMenuWithOtherDeviceTabsBrowserTest,
                       OtherDeviceTabsNewBadgeShownAndUsedOnOpenTab) {
  auto& storage = GetNewBadgeStorage();
  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);

  // Hidden row (signed out): no impression is recorded.
  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
  menu_control->CloseMenu();
  EXPECT_EQ(
      0,
      storage.ReadNewBadgeData(syncer::kCrossDeviceTabsInAppMenu).show_count);

  std::unique_ptr<syncer::DataTypeProcessor> sync_processor =
      StartSessionSync();
  RecentTabsBuilderTestHelper helper;
  helper.AddSession();
  helper.AddWindow(0);
  helper.AddTabWithInfo(0, 0, base::Time::Now() - base::Minutes(5),
                        u"Remote Tab");
  helper.ExportToSessionSync(sync_processor.get());

  // Visible row: the badge is shown. Opening the submenu does not mark the
  // feature used; opening a tab does.
  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);
  views::MenuItemView* other_device_tabs_item =
      action_menu->root_menu_item_for_testing()->GetMenuItemByID(
          kActionOtherDeviceTabsSubmenu);
  ASSERT_TRUE(other_device_tabs_item);
  EXPECT_EQ(ui::NewBadgeType::kNew, other_device_tabs_item->new_badge_type());

  action_menu->WillShowMenu(other_device_tabs_item);
  EXPECT_EQ(
      0,
      storage.ReadNewBadgeData(syncer::kCrossDeviceTabsInAppMenu).used_count);

  views::MenuItemView* tab_item =
      FindMenuItemByTitle(other_device_tabs_item, u"Remote Tab");
  ASSERT_TRUE(tab_item);
  action_menu->ExecuteCommand(tab_item->GetCommand(), ui::EF_LEFT_MOUSE_BUTTON);
  menu_control->CloseMenu();

  EXPECT_EQ(
      1,
      storage.ReadNewBadgeData(syncer::kCrossDeviceTabsInAppMenu).used_count);
}

IN_PROC_BROWSER_TEST_F(ActionAppMenuWithoutOtherDeviceTabsBrowserTest,
                       OtherDeviceTabsSubmenuFlagOff) {
  SignIn();
  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);

  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);

  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);

  views::MenuItemView* root = action_menu->root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* other_device_tabs_item =
      root->GetMenuItemByID(kActionOtherDeviceTabsSubmenu);
  EXPECT_EQ(nullptr, other_device_tabs_item);

  views::MenuItemView* recent_tabs_item =
      root->GetMenuItemByID(kActionRecentTabsSubmenu);
  ASSERT_TRUE(recent_tabs_item);
  views::MenuItemView* downloads_item =
      root->GetMenuItemByID(kActionShowDownloadsPage);
  ASSERT_TRUE(downloads_item);

  views::SubmenuView* submenu = root->GetSubmenu();
  std::optional<size_t> recent_tabs_index =
      submenu->GetIndexOf(recent_tabs_item);
  std::optional<size_t> downloads_index = submenu->GetIndexOf(downloads_item);
  ASSERT_TRUE(recent_tabs_index.has_value());
  ASSERT_TRUE(downloads_index.has_value());
  EXPECT_EQ(recent_tabs_index.value() + 1, downloads_index.value());

  menu_control->CloseMenu();
}

class ActionAppMenuTabSearchPinningBrowserTest
    : public ActionAppMenuWithSearchBrowserTest {
 public:
  ActionAppMenuTabSearchPinningBrowserTest()
      : animation_mode_reset_(gfx::AnimationTestApi::SetRichAnimationRenderMode(
            gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED)) {}
  ~ActionAppMenuTabSearchPinningBrowserTest() override = default;

 private:
  gfx::AnimationTestApi::RenderModeResetter animation_mode_reset_;
};

IN_PROC_BROWSER_TEST_F(ActionAppMenuTabSearchPinningBrowserTest,
                       TabSearchRemainsInAppMenuAndSearchWhenUnpinned) {
  const ui::ElementContext context =
      BrowserView::GetBrowserViewForBrowser(browser())->GetElementContext();
  ASSERT_NE(views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
                kTabSearchButtonElementId, context, /*require_visible=*/true),
            nullptr);

  // Unpin tab search from the tab strip and verify its button hides without
  // hiding the shared ActionItem or removing it from the app menu.
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      prefs::kTabSearchPinnedToTabstrip, false);
  EXPECT_EQ(views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
                kTabSearchButtonElementId, context, /*require_visible=*/true),
            nullptr);

  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);
  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu_control->IsMenuShowing());
  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);

  views::MenuItemView* root = action_menu->root_menu_item_for_testing();
  ASSERT_TRUE(root);
  views::MenuItemView* more_tools_item =
      root->GetMenuItemByID(kActionDeveloperSubmenu);
  ASSERT_TRUE(more_tools_item);
  EXPECT_NE(more_tools_item->GetMenuItemByID(kActionTabSearch), nullptr);

  AppMenuSearchBarView* search_bar = action_menu->search_bar_for_testing();
  ASSERT_TRUE(search_bar);
  search_bar->SetText(l10n_util::GetStringUTF16(IDS_TAB_SEARCH_MENU));
  EXPECT_NE(root->GetMenuItemByID(kActionTabSearch), nullptr);

  menu_control->CloseMenu();
}

class ActionAppMenuWithDeviceVisibilityBrowserTest
    : public ActionAppMenuWithOtherDeviceTabsBrowserTest {
 public:
  ActionAppMenuWithDeviceVisibilityBrowserTest() {
    visibility_feature_.InitAndEnableFeature(
        syncer::kDeviceTabVisibilitySettings);
  }

 private:
  base::test::ScopedFeatureList visibility_feature_;
};

class ActionAppMenuWithDeviceVisibilityFlagOffBrowserTest
    : public ActionAppMenuWithOtherDeviceTabsBrowserTest {
 public:
  ActionAppMenuWithDeviceVisibilityFlagOffBrowserTest() {
    visibility_feature_.InitAndDisableFeature(
        syncer::kDeviceTabVisibilitySettings);
  }

 private:
  base::test::ScopedFeatureList visibility_feature_;
};

IN_PROC_BROWSER_TEST_F(
    ActionAppMenuWithDeviceVisibilityBrowserTest,
    AllDevicesHiddenShowsNoDevicesListedAndUpdatesOnNewDevice) {
  std::unique_ptr<syncer::DataTypeProcessor> sync_processor =
      StartSessionSync();

  const base::Time now = base::Time::Now();
  RecentTabsBuilderTestHelper helper;
  helper.AddSession();
  helper.AddWindow(0);
  helper.AddTabWithInfo(0, 0, now - base::Minutes(5), u"Hidden Tab");
  helper.ExportToSessionSync(sync_processor.get());

  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);

  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
  EXPECT_NE(nullptr, menu_control->GetActionAppMenuForTesting()
                         ->root_menu_item_for_testing()
                         ->GetMenuItemByID(kActionOtherDeviceTabsSubmenu));
  menu_control->CloseMenu();

  // Hide the only device: the top-level row stays visible and the submenu
  // shows "No devices listed" and "Manage device tabs visibility".
  SetSessionVisibility(helper, 0, sync_sessions::SessionVisibility::kHidden);

  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);
  views::MenuItemView* other_device_tabs_item =
      action_menu->root_menu_item_for_testing()->GetMenuItemByID(
          kActionOtherDeviceTabsSubmenu);
  ASSERT_NE(nullptr, other_device_tabs_item);
  EXPECT_TRUE(other_device_tabs_item->GetEnabled());
  action_menu->WillShowMenu(other_device_tabs_item);
  views::SubmenuView* submenu = other_device_tabs_item->GetSubmenu();
  ASSERT_TRUE(submenu);
  ASSERT_EQ(2u, submenu->children().size());
  ASSERT_EQ(2u, submenu->GetMenuItems().size());
  EXPECT_EQ(views::MenuItemView::Type::kTitle,
            submenu->GetMenuItemAt(0)->GetType());
  EXPECT_FALSE(submenu->GetMenuItemAt(0)->GetEnabled());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_OTHER_DEVICE_TABS_NO_DEVICES_LISTED),
            submenu->GetMenuItemAt(0)->title());
  EXPECT_TRUE(submenu->GetMenuItemAt(1)->GetEnabled());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_OTHER_DEVICE_TABS_MANAGE_VISIBILITY),
            submenu->GetMenuItemAt(1)->title());
  EXPECT_FALSE(submenu->GetMenuItemAt(1)->GetIcon().IsEmpty());
  menu_control->CloseMenu();

  // Adding a new non-hidden device replaces the all-hidden placeholder with
  // the visible device.
  helper.AddSession();
  helper.AddWindow(1);
  helper.AddTabWithInfo(1, 0, now - base::Minutes(1), u"Visible Tab");
  helper.ExportToSessionSync(sync_processor.get());

  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
  action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);
  other_device_tabs_item =
      action_menu->root_menu_item_for_testing()->GetMenuItemByID(
          kActionOtherDeviceTabsSubmenu);
  ASSERT_NE(nullptr, other_device_tabs_item);
  action_menu->WillShowMenu(other_device_tabs_item);
  EXPECT_TRUE(FindMenuItemByTitle(other_device_tabs_item, u"Visible Tab"));
  EXPECT_FALSE(FindMenuItemByTitle(other_device_tabs_item, u"Hidden Tab"));
  EXPECT_FALSE(FindMenuItemByTitle(
      other_device_tabs_item,
      l10n_util::GetStringUTF16(IDS_OTHER_DEVICE_TABS_NO_DEVICES_LISTED)));
  menu_control->CloseMenu();
}

IN_PROC_BROWSER_TEST_F(ActionAppMenuWithDeviceVisibilityFlagOffBrowserTest,
                       FlagOffIgnoresHiddenVisibilityPrefs) {
  std::unique_ptr<syncer::DataTypeProcessor> sync_processor =
      StartSessionSync();

  const base::Time now = base::Time::Now();
  RecentTabsBuilderTestHelper helper;
  helper.AddSession();
  helper.AddWindow(0);
  helper.AddTabWithInfo(0, 0, now - base::Minutes(5), u"Remote Tab");
  helper.ExportToSessionSync(sync_processor.get());

  SetSessionVisibility(helper, 0, sync_sessions::SessionVisibility::kHidden);

  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);
  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);
  views::MenuItemView* other_device_tabs_item =
      action_menu->root_menu_item_for_testing()->GetMenuItemByID(
          kActionOtherDeviceTabsSubmenu);
  ASSERT_NE(nullptr, other_device_tabs_item);
  action_menu->WillShowMenu(other_device_tabs_item);
  EXPECT_TRUE(FindMenuItemByTitle(other_device_tabs_item, u"Remote Tab"));
  menu_control->CloseMenu();
}

IN_PROC_BROWSER_TEST_F(ActionAppMenuWithDeviceVisibilityBrowserTest,
                       OtherDeviceTabsSubmenuManageDeviceTabsVisibility) {
  std::unique_ptr<syncer::DataTypeProcessor> sync_processor =
      StartSessionSync();

  const base::Time now = base::Time::Now();
  RecentTabsBuilderTestHelper helper;
  helper.AddSession();
  helper.AddWindow(0);
  helper.AddTabWithInfo(0, 0, now - base::Minutes(5), u"Remote Tab");
  helper.ExportToSessionSync(sync_processor.get());

  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);

  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);

  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);

  views::MenuItemView* other_device_tabs_item =
      action_menu->root_menu_item_for_testing()->GetMenuItemByID(
          kActionOtherDeviceTabsSubmenu);
  ASSERT_TRUE(other_device_tabs_item);
  action_menu->WillShowMenu(other_device_tabs_item);

  views::SubmenuView* submenu = other_device_tabs_item->GetSubmenu();
  ASSERT_TRUE(submenu);
  ASSERT_EQ(3u, submenu->GetMenuItems().size());
  ASSERT_EQ(4u, submenu->children().size());
  EXPECT_TRUE(views::IsViewClass<views::MenuSeparator>(submenu->children()[2]));

  views::MenuItemView* manage_item = submenu->GetMenuItemAt(2);
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_OTHER_DEVICE_TABS_MANAGE_VISIBILITY),
            manage_item->title());
  EXPECT_TRUE(manage_item->GetEnabled());
  EXPECT_FALSE(manage_item->GetIcon().IsEmpty());

  const GURL expected_url(chrome::kChromeUIDeviceTabVisibilitySettingsURL);
  content::TestNavigationObserver navigation_observer(expected_url);
  navigation_observer.StartWatchingNewWebContents();
  navigation_observer.WatchExistingWebContents();

  base::HistogramTester histogram_tester;
  action_menu->ExecuteCommand(manage_item->GetCommand(), 0);
  menu_control->CloseMenu();
  navigation_observer.Wait();

  EXPECT_EQ(expected_url, browser()
                              ->GetTabStripModel()
                              ->GetActiveWebContents()
                              ->GetLastCommittedURL());
  histogram_tester.ExpectBucketCount(
      "WrenchMenu.MenuAction", MENU_ACTION_OTHER_DEVICE_TABS_MANAGE_VISIBILITY,
      1);
  histogram_tester.ExpectTotalCount(
      "WrenchMenu.TimeToAction.OtherDeviceTabsManageVisibility", 1);
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
IN_PROC_BROWSER_TEST_F(
    ActionAppMenuWithDeviceVisibilityBrowserTest,
    OtherDeviceTabsSubmenuOmitsManageVisibilityWhenHistorySyncOff) {
  SignIn();

  testing::NiceMock<MockAppMenuHost> host;
  RecentTabsDynamicMenu dynamic_menu(browser(), &host);
  std::unique_ptr<actions::ActionItem> root =
      actions::ActionItem::Builder().Build();
  dynamic_menu.BuildOtherDeviceTabsActions(root.get());

  EXPECT_THAT(GetItemsDepthFirst(root.get()),
              ElementsAre(l10n_util::GetStringUTF16(
                              IDS_SEND_TAB_TO_SELF_NO_OTHER_DEVICE_FOUND_TITLE),
                          l10n_util::GetStringUTF16(
                              IDS_OTHER_DEVICE_TABS_SYNC_HISTORY)));
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

IN_PROC_BROWSER_TEST_F(
    ActionAppMenuWithDeviceVisibilityFlagOffBrowserTest,
    OtherDeviceTabsSubmenuOmitsManageVisibilityWhenFlagDisabled) {
  std::unique_ptr<syncer::DataTypeProcessor> sync_processor =
      StartSessionSync();

  const base::Time now = base::Time::Now();
  RecentTabsBuilderTestHelper helper;
  helper.AddSession();
  helper.AddWindow(0);
  helper.AddTabWithInfo(0, 0, now - base::Minutes(5), u"Remote Tab");
  helper.ExportToSessionSync(sync_processor.get());

  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);
  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);

  views::MenuItemView* other_device_tabs_item =
      action_menu->root_menu_item_for_testing()->GetMenuItemByID(
          kActionOtherDeviceTabsSubmenu);
  ASSERT_TRUE(other_device_tabs_item);
  action_menu->WillShowMenu(other_device_tabs_item);

  views::SubmenuView* submenu = other_device_tabs_item->GetSubmenu();
  ASSERT_TRUE(submenu);
  ASSERT_EQ(2u, submenu->children().size());
  ASSERT_EQ(2u, submenu->GetMenuItems().size());
  EXPECT_EQ(GetSessionName(helper, 0), submenu->GetMenuItemAt(0)->title());
  EXPECT_EQ(u"Remote Tab", submenu->GetMenuItemAt(1)->title());
  EXPECT_EQ(nullptr,
            FindMenuItemByTitle(other_device_tabs_item,
                                l10n_util::GetStringUTF16(
                                    IDS_OTHER_DEVICE_TABS_MANAGE_VISIBILITY)));

  menu_control->CloseMenu();
}

IN_PROC_BROWSER_TEST_F(ActionAppMenuWithoutOtherDeviceTabsBrowserTest,
                       RecentTabsRemoteTabMiddleClickClosesMenu) {
  std::unique_ptr<syncer::DataTypeProcessor> sync_processor =
      StartSessionSync();

  const base::Time now = base::Time::Now();
  RecentTabsBuilderTestHelper helper;
  helper.AddSession();
  helper.AddWindow(0);
  helper.AddTabWithInfo(0, 0, now - base::Minutes(5), u"Remote Tab");
  helper.ExportToSessionSync(sync_processor.get());

  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);
  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);

  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);
  views::MenuItemView* recent_tabs_item =
      action_menu->root_menu_item_for_testing()->GetMenuItemByID(
          kActionRecentTabsSubmenu);
  ASSERT_TRUE(recent_tabs_item);
  action_menu->WillShowMenu(recent_tabs_item);

  views::MenuItemView* device_item =
      FindMenuItemByTitle(recent_tabs_item, GetSessionName(helper, 0));
  ASSERT_TRUE(device_item);
  views::MenuItemView* remote_tab_item =
      FindMenuItemByTitle(device_item, u"Remote Tab");
  ASSERT_TRUE(remote_tab_item);

  const ui::MouseEvent middle_click(ui::EventType::kMouseReleased, gfx::Point(),
                                    gfx::Point(), base::TimeTicks(),
                                    ui::EF_MIDDLE_MOUSE_BUTTON,
                                    ui::EF_MIDDLE_MOUSE_BUTTON);
  EXPECT_FALSE(action_menu->ShouldExecuteCommandWithoutClosingMenu(
      remote_tab_item->GetCommand(), middle_click));

  menu_control->CloseMenu();
}

class ActionAppMenuWithOtherDeviceTabsAndSidePanelBrowserTest
    : public ActionAppMenuWithOtherDeviceTabsBrowserTest {
 public:
  ActionAppMenuWithOtherDeviceTabsAndSidePanelBrowserTest() {
    side_panel_feature_.InitAndEnableFeature(
        features::kTabsFromOtherDevicesSidePanel);
  }

 private:
  base::test::ScopedFeatureList side_panel_feature_;
};

IN_PROC_BROWSER_TEST_F(ActionAppMenuWithOtherDeviceTabsAndSidePanelBrowserTest,
                       OtherDeviceTabsSubmenuShowInSidePanel) {
  std::unique_ptr<syncer::DataTypeProcessor> sync_processor =
      StartSessionSync();

  const base::Time now = base::Time::Now();
  RecentTabsBuilderTestHelper helper;
  helper.AddSession();
  helper.AddWindow(0);
  helper.AddTabWithInfo(0, 0, now - base::Minutes(5), u"Remote Tab");
  helper.ExportToSessionSync(sync_processor.get());

  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);

  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);

  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);

  views::MenuItemView* other_device_tabs_item =
      action_menu->root_menu_item_for_testing()->GetMenuItemByID(
          kActionOtherDeviceTabsSubmenu);
  ASSERT_TRUE(other_device_tabs_item);
  action_menu->WillShowMenu(other_device_tabs_item);

  views::SubmenuView* submenu = other_device_tabs_item->GetSubmenu();
  ASSERT_TRUE(submenu);
  ASSERT_EQ(3u, submenu->GetMenuItems().size());
  ASSERT_EQ(4u, submenu->children().size());
  EXPECT_TRUE(views::IsViewClass<views::MenuSeparator>(submenu->children()[1]));

  views::MenuItemView* side_panel_item = submenu->GetMenuItemAt(0);
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_SIDE_PANEL_SHOW_TABS_FROM_OTHER_DEVICES),
      side_panel_item->title());
  EXPECT_TRUE(side_panel_item->GetEnabled());
  EXPECT_FALSE(side_panel_item->GetIcon().IsEmpty());

  views::MenuItemView* device_header = submenu->GetMenuItemAt(1);
  EXPECT_EQ(GetSessionName(helper, 0), device_header->title());
  EXPECT_EQ(views::MenuItemView::Type::kTitle, device_header->GetType());
  EXPECT_FALSE(device_header->GetEnabled());
  EXPECT_EQ(u"Remote Tab", submenu->GetMenuItemAt(2)->title());

  base::HistogramTester histogram_tester;
  action_menu->ExecuteCommand(side_panel_item->GetCommand(), 0);
  menu_control->CloseMenu();

  SidePanelUI* side_panel_ui = SidePanelUI::From(browser());
  ASSERT_NE(nullptr, side_panel_ui);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kTabsFromOtherDevices));
  }));
  histogram_tester.ExpectBucketCount(
      "WrenchMenu.MenuAction",
      MENU_ACTION_SHOW_TABS_FROM_OTHER_DEVICES_SIDE_PANEL, 1);
  histogram_tester.ExpectTotalCount(
      "WrenchMenu.TimeToAction.ShowTabsFromOtherDevicesSidePanel", 1);
  histogram_tester.ExpectUniqueSample("SidePanel.OpenTrigger",
                                      SidePanelOpenTrigger::kAppMenu, 1);
}
