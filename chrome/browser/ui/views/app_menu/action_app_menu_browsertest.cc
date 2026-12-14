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
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/session_sync_service_factory.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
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
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/test/bookmark_test_helpers.h"
#include "components/enterprise/isolated_mode/scoped_isolated_mode_override_for_testing.h"
#include "components/history/core/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/sync/base/client_tag_hash.h"
#include "components/sync/base/data_type.h"
#include "components/sync/base/features.h"
#include "components/sync/base/pref_names.h"
#include "components/sync/engine/commit_and_get_updates_types.h"
#include "components/sync/engine/data_type_activation_response.h"
#include "components/sync/model/data_type_activation_request.h"
#include "components/sync/model/data_type_controller_delegate.h"
#include "components/sync/protocol/data_type_state.pb.h"
#include "components/sync/protocol/entity_data.h"
#include "components/sync/protocol/session_specifics.pb.h"
#include "components/sync/protocol/sync_enums.pb.h"
#include "components/sync/test/mock_commit_queue.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_sessions/open_tabs_ui_delegate.h"
#include "components/sync_sessions/session_store.h"
#include "components/sync_sessions/session_sync_service.h"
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
#include "ui/base/l10n/l10n_util.h"
#include "ui/compositor/layer_tree_owner.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/color_palette.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/controls/menu/menu_item_view.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/menu/submenu_view.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/test/widget_test_api.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_utils.h"

using ::testing::ElementsAre;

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

std::vector<std::u16string> GetSubmenuItemTitles(views::MenuItemView* parent) {
  std::vector<std::u16string> titles;
  for (views::MenuItemView* item : parent->GetSubmenu()->GetMenuItems()) {
    titles.push_back(item->title());
  }
  return titles;
}

void SendSessionSpecifics(
    syncer::DataTypeProcessor* sync_processor,
    const std::vector<sync_pb::SessionSpecifics>& specifics_list,
    base::Time timestamp,
    int& next_response_version) {
  syncer::UpdateResponseDataList updates;
  for (const auto& specifics : specifics_list) {
    syncer::EntityData entity;
    *entity.specifics.mutable_session() = specifics;
    entity.creation_time = timestamp;
    entity.modification_time = timestamp;
    entity.client_tag_hash = syncer::ClientTagHash::FromUnhashed(
        syncer::SESSIONS, sync_sessions::SessionStore::GetClientTag(specifics));
    entity.id = entity.client_tag_hash.value();

    syncer::UpdateResponseData update;
    update.entity = std::move(entity);
    update.response_version = next_response_version++;
    updates.push_back(std::move(update));
  }

  sync_pb::DataTypeState data_type_state;
  data_type_state.set_initial_sync_state(
      sync_pb::DataTypeState_InitialSyncState_INITIAL_SYNC_DONE);
  sync_processor->OnUpdateReceived(data_type_state, std::move(updates),
                                   /*gc_directive=*/std::nullopt);
  base::RunLoop().RunUntilIdle();
}

void SendEmptyOrSingleTabSession(syncer::DataTypeProcessor* sync_processor,
                                 const std::string& session_tag,
                                 const std::string& session_name,
                                 std::optional<std::string> tab_title,
                                 base::Time timestamp,
                                 int& next_response_version) {
  sync_pb::SessionSpecifics header_specifics;
  header_specifics.set_session_tag(session_tag);
  sync_pb::SessionHeader* header = header_specifics.mutable_header();
  header->set_device_type(sync_pb::SyncEnums_DeviceType_TYPE_CROS);
  header->set_device_form_factor(
      sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP);
  header->set_client_name(session_name);

  if (!tab_title.has_value()) {
    SendSessionSpecifics(sync_processor, {header_specifics}, timestamp,
                         next_response_version);
    return;
  }

  sync_pb::SessionWindow* window = header->add_window();
  window->set_window_id(1);
  window->set_selected_tab_index(0);
  window->set_browser_type(sync_pb::SyncEnums_BrowserType_TYPE_TABBED);
  window->add_tab(2);

  sync_pb::SessionSpecifics tab_specifics;
  tab_specifics.set_session_tag(session_tag);
  tab_specifics.set_tab_node_id(1);
  sync_pb::SessionTab* tab = tab_specifics.mutable_tab();
  tab->set_window_id(1);
  tab->set_tab_id(2);
  tab->set_current_navigation_index(0);
  sync_pb::TabNavigation* navigation = tab->add_navigation();
  navigation->set_virtual_url("https://example.com");
  navigation->set_title(*tab_title);
  navigation->set_page_transition(sync_pb::SyncEnums_PageTransition_TYPED);

  SendSessionSpecifics(sync_processor, {tab_specifics, header_specifics},
                       timestamp, next_response_version);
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
      signin::MakePrimaryAccountAvailable(identity_manager, "test@gmail.com",
                                          signin::ConsentLevel::kSignin);
    }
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

  EXPECT_EQ(bb_node->children()[0].get(), node_b);
  EXPECT_EQ(bb_node->children()[1].get(), node_a);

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
  EXPECT_EQ(folder_b->children()[0].get(), node_a);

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
  EXPECT_EQ(bb_node->children()[0].get(), node_a);
  EXPECT_EQ(bb_node->children()[1].get(), folder_b);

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
  ActionAppMenuWithOtherDeviceTabsBrowserTest() {
    feature_list_.InitAndEnableFeature(syncer::kCrossDeviceTabsInAppMenu);
  }

  std::unique_ptr<syncer::DataTypeProcessor> StartSessionSync() {
    SignIn();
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
    return sync_processor;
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
      RecentTabsBuilder::BuildOtherDeviceTabs(browser()->GetProfile());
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
      RecentTabsBuilder::BuildOtherDeviceTabs(browser()->GetProfile());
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
  const GURL expected_url =
      RecentTabsBuilder::BuildOtherDeviceTabs(browser()->GetProfile())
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
                       OtherDeviceTabsSubmenuUpdatesWhenDevicesChange) {
  std::unique_ptr<syncer::DataTypeProcessor> sync_processor =
      StartSessionSync();

  AppMenuControl* menu_control = GetMenuControl();
  ASSERT_TRUE(menu_control);
  // Activation changes close menus; ignore them since the test spins the loop
  // while the menu is open.
  views::DisableActivationChangeHandlingForTests();
  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);

  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);
  views::MenuItemView* root = action_menu->root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* other_device_tabs_item =
      root->GetMenuItemByID(kActionOtherDeviceTabsSubmenu);
  ASSERT_TRUE(other_device_tabs_item);
  other_device_tabs_item->GetMenuController()->SelectItemAndOpenSubmenu(
      other_device_tabs_item);
  ASSERT_TRUE(other_device_tabs_item->GetSubmenu()->IsShowing());

  const base::Time now = base::Time::Now();
  RecentTabsBuilderTestHelper helper;
  helper.AddSession();
  helper.AddWindow(0);
  helper.AddTabWithInfo(0, 0, now - base::Minutes(10), u"Old");
  helper.ExportToSessionSync(sync_processor.get());
  ASSERT_TRUE(FindMenuItemByTitle(other_device_tabs_item, u"Old"));

  helper.AddTabWithInfo(0, 0, now - base::Minutes(5), u"New");
  helper.ExportToSessionSync(sync_processor.get());

  EXPECT_THAT(GetSubmenuItemTitles(other_device_tabs_item),
              ElementsAre(GetSessionName(helper, 0), u"New", u"Old"));

  // Add a 0-tab device, open a tab on it, close its last tab, then delete it
  // while the submenu remains open.
  int next_response_version = 1;
  const std::u16string empty_state_label = l10n_util::GetStringFUTF16(
      IDS_OTHER_DEVICE_TABS_NO_OPEN_TABS, u"Empty Device");
  SendEmptyOrSingleTabSession(sync_processor.get(), "empty_tag", "Empty Device",
                              std::nullopt, now, next_response_version);
  EXPECT_THAT(GetSubmenuItemTitles(other_device_tabs_item),
              ElementsAre(empty_state_label, GetSessionName(helper, 0), u"New",
                          u"Old"));

  SendEmptyOrSingleTabSession(sync_processor.get(), "empty_tag", "Empty Device",
                              "Empty Device Tab", now, next_response_version);
  EXPECT_THAT(GetSubmenuItemTitles(other_device_tabs_item),
              ElementsAre(u"Empty Device", u"Empty Device Tab",
                          GetSessionName(helper, 0), u"New", u"Old"));

  SendEmptyOrSingleTabSession(sync_processor.get(), "empty_tag", "Empty Device",
                              std::nullopt, now, next_response_version);
  EXPECT_THAT(GetSubmenuItemTitles(other_device_tabs_item),
              ElementsAre(empty_state_label, GetSessionName(helper, 0), u"New",
                          u"Old"));
  views::MenuItemView* empty_item =
      FindMenuItemByTitle(other_device_tabs_item, empty_state_label);
  ASSERT_TRUE(empty_item);
  EXPECT_EQ(views::MenuItemView::Type::kTitle, empty_item->GetType());
  EXPECT_FALSE(empty_item->GetEnabled());

  SessionSyncServiceFactory::GetForProfile(browser()->GetProfile())
      ->GetOpenTabsUIDelegate()
      ->DeleteForeignSession("empty_tag");
  EXPECT_THAT(GetSubmenuItemTitles(other_device_tabs_item),
              ElementsAre(GetSessionName(helper, 0), u"New", u"Old"));

  views::MenuItemView* tab_item =
      FindMenuItemByTitle(other_device_tabs_item, u"New");
  ASSERT_TRUE(tab_item);
  const std::vector<RecentTabItem> items =
      RecentTabsBuilder::BuildOtherDeviceTabs(browser()->GetProfile());
  ASSERT_EQ(3u, items.size());
  const GURL expected_url = items[1].url();

  const int initial_tab_count = browser()->GetTabStripModel()->count();
  action_menu->ExecuteCommand(tab_item->GetCommand(), 0);
  EXPECT_EQ(initial_tab_count + 1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(
      expected_url,
      browser()->GetTabStripModel()->GetActiveWebContents()->GetVisibleURL());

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

  SignIn();
  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
  action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);
  EXPECT_NE(nullptr, action_menu->root_menu_item_for_testing()->GetMenuItemByID(
                         kActionOtherDeviceTabsSubmenu));
  menu_control->CloseMenu();
}

IN_PROC_BROWSER_TEST_F(ActionAppMenuWithOtherDeviceTabsBrowserTest,
                       OtherDeviceTabsSubmenuHiddenWhenNotEligible) {
  SignIn();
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
