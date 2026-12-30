// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/lifetime/application_lifetime_desktop.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/device_info_sync_service_factory.h"
#include "chrome/browser/sync/session_sync_service_factory.h"
#include "chrome/browser/sync/sync_invalidations_service_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/browser/ui/signin/signin_view_controller.h"
#include "chrome/browser/ui/tabs/recent_tabs_builder.h"
#include "chrome/browser/ui/tabs/recent_tabs_builder_test_helper.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toolbar/app_menu_model.h"
#include "chrome/browser/ui/toolbar/bookmark_sub_menu_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/app_menu/action_app_menu.h"
#include "chrome/browser/ui/views/app_menu/app_menu_search_bar_view.h"
#include "chrome/browser/ui/views/find_bar_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/toolbar/app_menu_control.h"
#include "chrome/browser/ui/views/toolbar/browser_app_menu_button.h"
#include "chrome/browser/ui/views/toolbar/webui_test_utils.h"
#include "chrome/browser/user_education/user_education_service.h"
#include "chrome/browser/user_education/user_education_service_factory.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_model_observer.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/common/bookmark_pref_names.h"
#include "components/bookmarks/test/bookmark_test_helpers.h"
#include "components/history/core/test/history_service_test_util.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync/base/client_tag_hash.h"
#include "components/sync/base/data_type.h"
#include "components/sync/base/features.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/engine/commit_and_get_updates_types.h"
#include "components/sync/engine/data_type_activation_response.h"
#include "components/sync/model/data_type_activation_request.h"
#include "components/sync/model/data_type_controller_delegate.h"
#include "components/sync/protocol/data_type_state.pb.h"
#include "components/sync/protocol/entity_data.h"
#include "components/sync/protocol/session_specifics.pb.h"
#include "components/sync/protocol/sync_enums.pb.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/sync/test/mock_commit_queue.h"
#include "components/sync/test/mock_sync_invalidations_service.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/fake_device_info_sync_service.h"
#include "components/sync_device_info/fake_device_info_tracker.h"
#include "components/sync_device_info/test_device_info_builder.h"
#include "components/sync_sessions/open_tabs_ui_delegate.h"
#include "components/sync_sessions/session_store.h"
#include "components/sync_sessions/session_sync_prefs.h"
#include "components/sync_sessions/session_sync_service.h"
#include "components/user_education/common/user_education_data.h"
#include "components/user_education/common/user_education_storage_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/actions/action_id.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/clipboard/test/clipboard_test_util.h"
#include "ui/base/interaction/polling_state_observer.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/menu_model.h"
#include "ui/base/ozone_buildflags.h"
#include "ui/base/test/ui_controls.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/geometry/point.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/controls/menu/menu_delegate.h"
#include "ui/views/controls/menu/menu_item_view.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/menu/menu_separator.h"
#include "ui/views/controls/menu/submenu_view.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/interaction/interaction_test_util_views.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "chrome/browser/signin/cross_device_signin_promo_manager.h"
#include "chrome/browser/ui/signin/cross_device_signin_qr_bubble.h"
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

namespace {

using ::testing::ElementsAre;

std::u16string GetSessionName(RecentTabsBuilderTestHelper& helper,
                              size_t session_index) {
  return u"session_name" +
         base::NumberToString16(helper.GetSessionID(session_index).id());
}

std::vector<std::u16string> GetSubmenuItemTitles(views::MenuItemView* parent) {
  std::vector<std::u16string> titles;
  for (views::MenuItemView* item : parent->GetSubmenu()->GetMenuItems()) {
    titles.push_back(item->title());
  }
  return titles;
}

views::MenuItemView* FindMenuItemWithTitle(views::View* root,
                                           std::u16string title) {
  if (auto* const menu_item = views::AsViewClass<views::MenuItemView>(root)) {
    if (menu_item->title() == title) {
      return menu_item;
    }
  }
  for (views::View* child : root->children()) {
    if (auto* const result = FindMenuItemWithTitle(child, title)) {
      return result;
    }
  }
  return nullptr;
}

auto NameMenuItemWithTitle(std::string_view name, std::u16string title) {
  return views::test::InteractiveViewsTestApi::NameView(
      name, base::BindLambdaForTesting([=]() -> views::View* {
        for (views::Widget* widget : views::test::WidgetTest::GetAllWidgets()) {
          if (auto* const result =
                  FindMenuItemWithTitle(widget->GetRootView(), title)) {
            return result;
          }
        }
        return nullptr;
      }));
}

std::u16string ReadClipboardText() {
  return ui::clipboard_test_util::ReadText(ui::Clipboard::GetForCurrentThread(),
                                           ui::ClipboardBuffer::kCopyPaste,
                                           /*data_dst=*/nullptr);
}

void WriteClipboardText(std::u16string_view text) {
  ui::ScopedClipboardWriter(ui::ClipboardBuffer::kCopyPaste).WriteText(text);
}

std::u16string ReadOmniboxText(BrowserWindowInterface* browser) {
  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser);
  LocationBar* const location_bar =
      browser_view ? browser_view->GetLocationBar() : nullptr;
  OmniboxView* const omnibox_view =
      location_bar ? location_bar->GetOmniboxView() : nullptr;
  CHECK(omnibox_view);
  return omnibox_view->GetText();
}

DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(
    ui::test::PollingStateObserver<std::u16string>,
    kClipboardText);
DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(
    ui::test::PollingStateObserver<std::u16string>,
    kOmniboxText);

}  // namespace

// TODO(crbug.com/498258602): Drag and drop tests are flaky on MacOS and
// ChromeOS.
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)

namespace {

class AppMenuDragAndDropInteractiveTest
    : public InteractiveBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  AppMenuDragAndDropInteractiveTest() {
    scoped_feature_list_.InitWithFeatureState(features::kAppMenuGlowUp,
                                              GetParam());
  }
  ~AppMenuDragAndDropInteractiveTest() override = default;

  void SetUpOnMainThread() override {
    InteractiveBrowserTest::SetUpOnMainThread();
    WaitForInitialWebUIToolbar(browser());
    if (features::IsWebUIAppMenuButtonEnabled()) {
      // Don't suppress tests reopening the app menu immediately after a drop
      // closes it.
      ASSERT_TRUE(SetWebUIToolbarClickSuppressionThreshold(browser(),
                                                           base::TimeDelta()));
    }
    browser()->GetProfile()->GetPrefs()->SetBoolean(
        bookmarks::prefs::kShowBookmarkBar, true);
  }

  auto TopCenter() {
    return base::BindLambdaForTesting([this](ui::TrackedElement* el) {
      auto* const view =
          views::test::InteractiveViewsTestApi::AsView<views::View>(el);
      return view->GetBoundsInScreen().top_center() + gfx::Vector2d(0, 5);
    });
  }

  // On Linux, dropping a bookmark closes the app menu, so re-open the
  // bookmarks submenu. On other platforms the menu stays open.
  auto EnsureBookmarksMenuOpenAfterDrop() {
#if BUILDFLAG(IS_LINUX)
    return Steps(Do([this]() {
                   if (features::IsWebUIAppMenuButtonEnabled()) {
                     ASSERT_TRUE(FlushWebUIToolbarPipes(browser()));
                   }
                 }),
                 PressButton(kToolbarAppMenuButtonElementId),
                 SelectMenuItem(AppMenuModel::kBookmarksMenuItem));
#else
    return Steps();
#endif
  }

  auto CheckMenuItemBefore(ElementSpecifier item_after_spec,
                           std::u16string item_before_title) {
    return CheckView(item_after_spec, [item_before_title](
                                          views::MenuItemView* a) {
      views::View* parent = a->parent();
      for (views::View* child : parent->children()) {
        if (auto* menu_item = views::AsViewClass<views::MenuItemView>(child)) {
          if (menu_item->title() == item_before_title) {
            return true;
          }
          if (menu_item == a) {
            return false;
          }
        }
      }
      return false;
    });
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(AppMenuDragAndDropInteractiveTest,
                       BookmarksDragAndDrop) {
  if (views::test::InteractionTestUtilSimulatorViews::IsWayland()) {
    GTEST_SKIP() << "System DnD simulation is not supported on Wayland.";
  }
  bookmarks::BookmarkModel* const model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  bookmarks::test::WaitForBookmarkModelToLoad(model);
  const bookmarks::BookmarkNode* const bb_node = model->bookmark_bar_node();
  model->AddFolder(bb_node, 0, u"a");
  model->AddFolder(bb_node, 1, u"b");

  static constexpr char kANodeMenuId[] = "a_node";
  static constexpr char kBNodeMenuId[] = "b_node";

  RunTestSequence(
      PressButton(kToolbarAppMenuButtonElementId),
      SelectMenuItem(AppMenuModel::kBookmarksMenuItem),
      NameMenuItemWithTitle(kANodeMenuId, u"a"),
      CheckViewProperty(kANodeMenuId, &views::MenuItemView::title, u"a"),
      NameMenuItemWithTitle(kBNodeMenuId, u"b"),
      CheckViewProperty(kBNodeMenuId, &views::MenuItemView::title, u"b"),
      MoveMouseTo(kBNodeMenuId),
      DragMouseTo(kANodeMenuId, CenterPoint(), /*release=*/false)
          .SetMustRemainVisible(false),
      MoveMouseTo(kANodeMenuId, TopCenter()), ReleaseMouse(),
      EnsureBookmarksMenuOpenAfterDrop(),
      NameMenuItemWithTitle(kBNodeMenuId, u"b"),
      NameMenuItemWithTitle(kANodeMenuId, u"a"),
      CheckMenuItemBefore(kANodeMenuId, u"b"));
}

IN_PROC_BROWSER_TEST_P(AppMenuDragAndDropInteractiveTest,
                       BookmarksDragAndDropToNestedFolder) {
  if (views::test::InteractionTestUtilSimulatorViews::IsWayland()) {
    GTEST_SKIP() << "System DnD simulation is not supported on Wayland.";
  }
  bookmarks::BookmarkModel* const model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  bookmarks::test::WaitForBookmarkModelToLoad(model);
  const bookmarks::BookmarkNode* const bb_node = model->bookmark_bar_node();
  model->AddFolder(bb_node, 0, u"a");
  model->AddFolder(bb_node, 1, u"b");

  static constexpr char kANodeMenuId[] = "a_node";
  static constexpr char kBNodeMenuId[] = "b_node";

  RunTestSequence(
      PressButton(kToolbarAppMenuButtonElementId),
      SelectMenuItem(AppMenuModel::kBookmarksMenuItem),
      NameMenuItemWithTitle(kANodeMenuId, u"a"),
      CheckViewProperty(kANodeMenuId, &views::MenuItemView::title, u"a"),
      NameMenuItemWithTitle(kBNodeMenuId, u"b"),
      CheckViewProperty(kBNodeMenuId, &views::MenuItemView::title, u"b"),
      MoveMouseTo(kANodeMenuId),
      DragMouseTo(kBNodeMenuId, CenterPoint()).SetMustRemainVisible(false),
      EnsureBookmarksMenuOpenAfterDrop(),
      NameMenuItemWithTitle(kBNodeMenuId, u"b"),
      CheckViewProperty(kBNodeMenuId, &views::MenuItemView::title, u"b"),
      SelectMenuItem(kBNodeMenuId), NameMenuItemWithTitle("a_in_b", u"a"),
      CheckViewProperty("a_in_b", &views::MenuItemView::title, u"a"));
}

IN_PROC_BROWSER_TEST_P(AppMenuDragAndDropInteractiveTest,
                       BookmarksDragAndDropFromNestedFolder) {
  if (views::test::InteractionTestUtilSimulatorViews::IsWayland()) {
    GTEST_SKIP() << "System DnD simulation is not supported on Wayland.";
  }
  bookmarks::BookmarkModel* const model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  bookmarks::test::WaitForBookmarkModelToLoad(model);
  const bookmarks::BookmarkNode* const bb_node = model->bookmark_bar_node();
  model->AddFolder(bb_node, 0, u"a");
  model->AddFolder(bb_node->children()[0], 0, u"b");

  static constexpr char kANodeMenuId[] = "a_node";
  static constexpr char kBNodeMenuId[] = "b_node";

  RunTestSequence(
      PressButton(kToolbarAppMenuButtonElementId),
      SelectMenuItem(AppMenuModel::kBookmarksMenuItem),
      NameMenuItemWithTitle(kANodeMenuId, u"a"),
      CheckViewProperty(kANodeMenuId, &views::MenuItemView::title, u"a"),
      SelectMenuItem(kANodeMenuId), NameMenuItemWithTitle(kBNodeMenuId, u"b"),
      CheckViewProperty(kBNodeMenuId, &views::MenuItemView::title, u"b"),
      MoveMouseTo(kBNodeMenuId),
      DragMouseTo(kANodeMenuId, CenterPoint(), /*release=*/false)
          .SetMustRemainVisible(false),
      MoveMouseTo(kANodeMenuId, TopCenter()), ReleaseMouse(),
      EnsureBookmarksMenuOpenAfterDrop(),
      NameMenuItemWithTitle(kBNodeMenuId, u"b"),
      CheckViewProperty(kBNodeMenuId, &views::MenuItemView::title, u"b"),
      NameMenuItemWithTitle(kANodeMenuId, u"a"),
      CheckViewProperty(kANodeMenuId, &views::MenuItemView::title, u"a"),
      CheckMenuItemBefore(kANodeMenuId, u"b"));
}

INSTANTIATE_TEST_SUITE_P(All,
                         AppMenuDragAndDropInteractiveTest,
                         testing::Bool());

}  // namespace

#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)

using AppMenuInteractiveTest = InteractiveBrowserTest;

IN_PROC_BROWSER_TEST_F(AppMenuInteractiveTest, DoNotCrashOnBrowserClose) {
  RunTestSequence(PressButton(kToolbarAppMenuButtonElementId),
                  Do([this]() { browser()->GetWindow()->Close(); }),
                  WaitForHide(kBrowserViewElementId));
}

class AppMenuSearchInteractiveTest : public InteractiveBrowserTest {
 public:
  AppMenuSearchInteractiveTest() {
    scoped_feature_list_.InitWithFeatures(
        {features::kAppMenuGlowUp, features::kChroMenuSearch}, {});
  }
  ~AppMenuSearchInteractiveTest() override = default;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  content::BrowserTestClipboardScope clipboard_scope_;
};

IN_PROC_BROWSER_TEST_F(AppMenuSearchInteractiveTest, SearchBarKeyEventRouting) {
  RunTestSequence(
      MoveMouseTo(kToolbarBackButtonElementId),
      PressButton(kToolbarAppMenuButtonElementId),
      WaitForShow(AppMenuSearchBarView::kSearchFieldElementId),
      WaitForShow(AppMenuModel::kMoreToolsMenuItem),
      CheckViewProperty(AppMenuSearchBarView::kSearchFieldElementId,
                        &views::View::HasFocus, false),
      // Pressing Down arrow on the active browser window routes through
      // MenuController to focus the search field inside the non-activating
      // MenuHost popup.
      SendKeyPress(kBrowserViewElementId, ui::VKEY_DOWN, ui::EF_NONE),
      CheckViewProperty(AppMenuSearchBarView::kSearchFieldElementId,
                        &views::View::HasFocus, true),
      // Typing characters on the active browser window routes through the
      // shared ui::InputMethod into the focused menu-hosted search field and
      // filters the menu.
      SendKeyPress(kBrowserViewElementId, ui::VKEY_D, ui::EF_NONE),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_O, ui::EF_NONE),
      CheckViewProperty(AppMenuSearchBarView::kSearchFieldElementId,
                        &views::Textfield::GetText, u"do"),
      CheckViewProperty(AppMenuSearchBarView::kSearchFieldElementId,
                        &views::View::HasFocus, true),
      WaitForHide(AppMenuModel::kMoreToolsMenuItem),
      // The leading icon stays the search icon while results are shown.
      CheckViewProperty(AppMenuSearchBarView::kSearchIconElementId,
                        &views::View::GetVisible, true),
      // Pressing Escape clears the search query and restores the normal menu
      // without closing it.
      SendKeyPress(kBrowserViewElementId, ui::VKEY_ESCAPE, ui::EF_NONE),
      CheckViewProperty(AppMenuSearchBarView::kSearchFieldElementId,
                        &views::Textfield::GetText, u""),
      CheckViewProperty(AppMenuSearchBarView::kSearchFieldElementId,
                        &views::View::HasFocus, true),
      WaitForShow(AppMenuModel::kMoreToolsMenuItem),
      CheckViewProperty(AppMenuSearchBarView::kSearchIconElementId,
                        &views::View::GetVisible, true));
}

// A Copy row in the search results acts on the omnibox selection, like the row
// in the "Find and edit" submenu.
IN_PROC_BROWSER_TEST_F(AppMenuSearchInteractiveTest,
                       CopySearchResultActsOnOmniboxSelection) {
  static constexpr char kCopyResult[] = "copy_result";
  WriteClipboardText(u"stale clipboard");
  RunTestSequence(
      ActivateSurface(kBrowserViewElementId), Check([this]() {
        const testing::AssertionResult result =
            FocusOmniboxAndSelectText(browser(), u"omnibox text");
        EXPECT_TRUE(result);
        return static_cast<bool>(result);
      }),
      MoveMouseTo(kToolbarBackButtonElementId),
      PressButton(kToolbarAppMenuButtonElementId),
      WaitForShow(AppMenuSearchBarView::kSearchFieldElementId),
      WaitForShow(AppMenuModel::kMoreToolsMenuItem),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_DOWN, ui::EF_NONE),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_C, ui::EF_NONE),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_O, ui::EF_NONE),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_P, ui::EF_NONE),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_Y, ui::EF_NONE),
      WaitForHide(AppMenuModel::kMoreToolsMenuItem),
      NameViewRelative(
          AppMenuSearchBarView::kSearchFieldElementId, kCopyResult,
          [](views::View* search_field) -> views::View* {
            for (views::View* view = search_field; view;
                 view = view->parent()) {
              if (auto* const item =
                      views::AsViewClass<views::MenuItemView>(view)) {
                return item->GetRootMenuItem()->GetMenuItemByID(
                    actions::kActionCopy);
              }
            }
            return nullptr;
          }),
      SelectMenuItem(kCopyResult),
      WaitForHide(AppMenuSearchBarView::kSearchFieldElementId),
      // When the omnibox is hosted in WebUI, the renderer writes to the
      // clipboard asynchronously.
      PollStateUntil(kClipboardText, base::BindRepeating(&ReadClipboardText),
                     std::u16string(u"omnibox text")),
      CheckResult([this]() { return ReadOmniboxText(browser()); },
                  u"omnibox text"));
}

#if BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(AppMenuSearchInteractiveTest,
                       NewTabAcceleratorClosesMenuWhenSearchFieldUnfocused) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  RunTestSequence(
      MoveMouseTo(kToolbarBackButtonElementId),
      PressButton(kToolbarAppMenuButtonElementId),
      WaitForShow(AppMenuSearchBarView::kSearchFieldElementId),
      CheckViewProperty(AppMenuSearchBarView::kSearchFieldElementId,
                        &views::View::HasFocus, false),
      CheckResult([this]() { return browser()->tab_strip_model()->count(); },
                  1),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_T, ui::EF_COMMAND_DOWN),
      WaitForHide(AppMenuSearchBarView::kSearchFieldElementId),
      CheckResult([this]() { return browser()->tab_strip_model()->count(); },
                  2));
}

IN_PROC_BROWSER_TEST_F(AppMenuSearchInteractiveTest,
                       NewTabAcceleratorClosesMenuWhenSearchFieldFocused) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  RunTestSequence(
      MoveMouseTo(kToolbarBackButtonElementId),
      PressButton(kToolbarAppMenuButtonElementId),
      WaitForShow(AppMenuSearchBarView::kSearchFieldElementId),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_DOWN, ui::EF_NONE),
      CheckViewProperty(AppMenuSearchBarView::kSearchFieldElementId,
                        &views::View::HasFocus, true),
      CheckResult([this]() { return browser()->tab_strip_model()->count(); },
                  1),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_T, ui::EF_COMMAND_DOWN),
      CheckResult([this]() { return browser()->tab_strip_model()->count(); },
                  2),
      WaitForHide(AppMenuSearchBarView::kSearchFieldElementId));
}

IN_PROC_BROWSER_TEST_F(
    AppMenuSearchInteractiveTest,
    FindAcceleratorClosesMenuAndFocusesFindBarWhenSearchFieldFocused) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  RunTestSequence(
      MoveMouseTo(kToolbarBackButtonElementId),
      PressButton(kToolbarAppMenuButtonElementId),
      WaitForShow(AppMenuSearchBarView::kSearchFieldElementId),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_DOWN, ui::EF_NONE),
      CheckViewProperty(AppMenuSearchBarView::kSearchFieldElementId,
                        &views::View::HasFocus, true),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_F, ui::EF_COMMAND_DOWN),
      WaitForShow(FindBarView::kTextField),
      CheckViewProperty(FindBarView::kTextField, &views::View::HasFocus, true),
      WaitForHide(AppMenuSearchBarView::kSearchFieldElementId),
      WithView(FindBarView::kTextField,
               [](views::Textfield* field) { field->SetText(u""); }),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_A, ui::EF_NONE),
      CheckViewProperty(FindBarView::kTextField, &views::Textfield::GetText,
                        u"a"));
}

IN_PROC_BROWSER_TEST_F(AppMenuSearchInteractiveTest,
                       EditingShortcutsKeepMenuOpenWhenSearchFieldFocused) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  RunTestSequence(
      MoveMouseTo(kToolbarBackButtonElementId),
      PressButton(kToolbarAppMenuButtonElementId),
      WaitForShow(AppMenuSearchBarView::kSearchFieldElementId),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_DOWN, ui::EF_NONE),
      CheckViewProperty(AppMenuSearchBarView::kSearchFieldElementId,
                        &views::View::HasFocus, true),
      // With no selection, Copy is disabled on the Textfield and falls through
      // to the Edit menu selector without closing the menu.
      SendKeyPress(kBrowserViewElementId, ui::VKEY_C, ui::EF_COMMAND_DOWN),
      EnsurePresent(AppMenuSearchBarView::kSearchFieldElementId),
      CheckViewProperty(AppMenuSearchBarView::kSearchFieldElementId,
                        &views::View::HasFocus, true),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_D, ui::EF_NONE),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_O, ui::EF_NONE),
      CheckViewProperty(AppMenuSearchBarView::kSearchFieldElementId,
                        &views::Textfield::GetText, u"do"),
      CheckViewProperty(AppMenuSearchBarView::kSearchFieldElementId,
                        &views::Textfield::GetSelectedText, u""),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_A, ui::EF_COMMAND_DOWN),
      EnsurePresent(AppMenuSearchBarView::kSearchFieldElementId),
      CheckViewProperty(AppMenuSearchBarView::kSearchFieldElementId,
                        &views::View::HasFocus, true),
      CheckViewProperty(AppMenuSearchBarView::kSearchFieldElementId,
                        &views::Textfield::GetSelectedText, u"do"),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_N, ui::EF_NONE),
      EnsurePresent(AppMenuSearchBarView::kSearchFieldElementId),
      CheckViewProperty(AppMenuSearchBarView::kSearchFieldElementId,
                        &views::View::HasFocus, true),
      CheckViewProperty(AppMenuSearchBarView::kSearchFieldElementId,
                        &views::Textfield::GetText, u"n"));
}
#endif  // BUILDFLAG(IS_MAC)

// Chooses Cut, Copy and Paste from the "Find and edit" submenu. They act on
// whatever had focus in the browser window when the menu opened. The parameter
// is whether the menu has a search bar, which clears that focus while the menu
// is open.
class AppMenuEditCommandInteractiveTest
    : public InteractiveBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  AppMenuEditCommandInteractiveTest() {
    scoped_feature_list_.InitWithFeatureStates(
        {{features::kAppMenuGlowUp, true},
         {features::kChroMenuSearch, GetParam()}});
  }
  ~AppMenuEditCommandInteractiveTest() override = default;

  // Focuses the omnibox with `text` in it, all selected.
  auto SelectOmniboxText(std::u16string text) {
    return Steps(ActivateSurface(kBrowserViewElementId), Check([this, text]() {
                   const testing::AssertionResult result =
                       FocusOmniboxAndSelectText(browser(), text);
                   EXPECT_TRUE(result);
                   return static_cast<bool>(result);
                 }));
  }

  // Opens the app menu and chooses `command` from "Find and edit" (or from
  // "Find, edit, and more tools" when kChroMenuSearch is enabled).
  auto ChooseEditCommand(actions::ActionId command) {
    static constexpr char kSubmenuItem[] = "edit_submenu_item";
    static constexpr char kCommandItem[] = "edit_command_item";
    return Steps(
        PressButton(kToolbarAppMenuButtonElementId),
        WaitForShow(AppMenuModel::kMoreToolsMenuItem),
        NameViewRelative(
            AppMenuModel::kMoreToolsMenuItem, kSubmenuItem,
            [](views::MenuItemView* item) {
              return GetParam() ? item
                                : item->GetRootMenuItem()->GetMenuItemByID(
                                      kActionFindAndEditSubmenu);
            }),
        // Small displays scroll the menu when the search header is present; on
        // Mac, SelectMenuItem clicks with the mouse without scrolling first.
        ScrollIntoView(kSubmenuItem), SelectMenuItem(kSubmenuItem),
        // Searches the submenu only: rows without an action in the top-level
        // menu have command id 0, the same as kActionCut.
        NameViewRelative(kSubmenuItem, kCommandItem,
                         [command](views::MenuItemView* item) {
                           return item->GetMenuItemByID(command);
                         }),
        SelectMenuItem(kCommandItem),
        WaitForHide(AppMenuModel::kMoreToolsMenuItem));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  content::BrowserTestClipboardScope clipboard_scope_;
};

IN_PROC_BROWSER_TEST_P(AppMenuEditCommandInteractiveTest,
                       CopyActsOnOmniboxSelection) {
  WriteClipboardText(u"stale clipboard");
  RunTestSequence(
      SelectOmniboxText(u"omnibox text"),
      ChooseEditCommand(actions::kActionCopy),
      PollStateUntil(kClipboardText, base::BindRepeating(&ReadClipboardText),
                     std::u16string(u"omnibox text")),
      CheckResult([this]() { return ReadOmniboxText(browser()); },
                  u"omnibox text"));
}

IN_PROC_BROWSER_TEST_P(AppMenuEditCommandInteractiveTest,
                       CutActsOnOmniboxSelection) {
  WriteClipboardText(u"stale clipboard");
  RunTestSequence(
      SelectOmniboxText(u"omnibox text"),
      ChooseEditCommand(actions::kActionCut),
      PollStateUntil(kClipboardText, base::BindRepeating(&ReadClipboardText),
                     std::u16string(u"omnibox text")),
      PollStateUntil(kOmniboxText,
                     base::BindRepeating(&ReadOmniboxText, browser()),
                     std::u16string()));
}

IN_PROC_BROWSER_TEST_P(AppMenuEditCommandInteractiveTest,
                       PasteReplacesOmniboxSelection) {
  WriteClipboardText(u"clipboard text");
  RunTestSequence(
      SelectOmniboxText(u"omnibox text"),
      ChooseEditCommand(actions::kActionPaste),
      // The omnibox reads the clipboard asynchronously.
      PollStateUntil(kOmniboxText,
                     base::BindRepeating(&ReadOmniboxText, browser()),
                     std::u16string(u"clipboard text")));

  // Pasting into the Omnibox starts autocomplete, including an asynchronous
  // HistoryURLProvider query on the history backend. Flush the backend so the
  // query's reply (HistoryURLProvider::QueryComplete) runs before the test
  // ends; otherwise it can be dropped at shutdown, leaking its params with a
  // dangling pointer to the provider (crbug.com/586636894).
  history::BlockUntilHistoryProcessesPendingRequests(
      HistoryServiceFactory::GetForProfile(browser()->GetProfile(),
                                           ServiceAccessType::EXPLICIT_ACCESS));
}

IN_PROC_BROWSER_TEST_P(AppMenuEditCommandInteractiveTest,
                       CopyActsOnPageSelection) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTabId);
  WriteClipboardText(u"stale clipboard");
  RunTestSequence(
      // The omnibox has a selection of its own from before the page took
      // focus. The command must still go to the page.
      SelectOmniboxText(u"omnibox text"), InstrumentTab(kTabId),
      FocusWebContents(kTabId),
      ExecuteJs(kTabId,
                "() => {"
                "  document.body.innerHTML = `<input value='page text'>`;"
                "  const field = document.querySelector('input');"
                "  field.focus();"
                "  field.select();"
                "}"),
      ChooseEditCommand(actions::kActionCopy),
      // The renderer writes to the clipboard asynchronously.
      PollStateUntil(kClipboardText, base::BindRepeating(&ReadClipboardText),
                     std::u16string(u"page text")));
}

INSTANTIATE_TEST_SUITE_P(All,
                         AppMenuEditCommandInteractiveTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "WithSearch" : "WithoutSearch";
                         });

// Classic app menu; `AppMenuOtherDeviceTabsGlowUpInteractiveTest` covers
// kAppMenuGlowUp.
class AppMenuOtherDeviceTabsInteractiveTest : public InteractiveBrowserTest {
 public:
  AppMenuOtherDeviceTabsInteractiveTest()
      : AppMenuOtherDeviceTabsInteractiveTest(/*glow_up=*/false) {}

  // InteractiveBrowserTest:
  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    InteractiveBrowserTest::SetUpBrowserContextKeyedServices(context);
    SyncInvalidationsServiceFactory::GetInstance()->SetTestingFactory(
        context,
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<
                  testing::NiceMock<syncer::MockSyncInvalidationsService>>();
            }));
    DeviceInfoSyncServiceFactory::GetInstance()->SetTestingFactory(
        context,
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<syncer::FakeDeviceInfoSyncService>();
            }));
  }

  void SignIn() {
    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(browser()->GetProfile());
    AccountInfo account_info = signin::MakePrimaryAccountAvailable(
        identity_manager, "test@gmail.com", signin::ConsentLevel::kSignin);
    // The history sync opt-in flow needs extended account info.
    signin::UpdateAccountInfoForAccount(
        identity_manager, signin::WithGeneratedUserInfo(account_info, "Test"));
  }

  // Signs in and starts session sync so foreign sessions can be injected.
  void SignInAndStartSessionSync(bool complete_initial_sync = true) {
    SignIn();
    syncer::SyncUserSettings* user_settings =
        SyncServiceFactory::GetForProfile(browser()->GetProfile())
            ->GetUserSettings();
    user_settings->SetSelectedType(syncer::UserSelectableType::kTabs, true);
    user_settings->SetSelectedType(syncer::UserSelectableType::kHistory, true);
    sync_sessions::SessionSyncService* session_sync_service =
        SessionSyncServiceFactory::GetForProfile(browser()->GetProfile());
    syncer::DataTypeActivationRequest activation_request;
    activation_request.cache_guid = "test_cache_guid";
    activation_request.error_handler = base::DoNothing();
    base::test::TestFuture<std::unique_ptr<syncer::DataTypeActivationResponse>>
        activation_response;
    session_sync_service->GetControllerDelegate()->OnSyncStarting(
        activation_request, activation_response.GetCallback());
    sync_processor_ = std::move(activation_response.Take()->type_processor);
    sync_processor_->ConnectSync(
        std::make_unique<testing::NiceMock<syncer::MockCommitQueue>>());
    if (complete_initial_sync) {
      // Complete initial sync so GetOpenTabsUIDelegate() is non-null.
      SendSessionSpecifics({}, base::Time::Now());
    }
  }

  void AddRemoteHistorySyncOffDevice(const std::string& guid,
                                     const std::string& client_name) {
    if (!sync_processor_) {
      SignInAndStartSessionSync();
    }
    device_info_tracker()->Add(
        BuildRemoteDeviceInfo(guid, client_name, /*has_sessions=*/false));
  }

  // Syncs the first `num_devices` of the devices below, most recent first.
  // The first one always overflows; with 4 devices, the others are just above,
  // at and below the cap of 3.
  void SyncDevices(int num_devices) {
    if (!sync_processor_) {
      SignInAndStartSessionSync();
    }
    struct Device {
      std::string_view name;
      syncer::DeviceInfo::FormFactor form_factor;
      int num_tabs;
    };
    static constexpr auto kDevices = std::to_array<Device>({
        {"Laptop", syncer::DeviceInfo::FormFactor::kDesktop, kNumLaptopTabs},
        {"Phone", syncer::DeviceInfo::FormFactor::kPhone, 4},
        {"Tablet", syncer::DeviceInfo::FormFactor::kTablet, 3},
        {"Desktop", syncer::DeviceInfo::FormFactor::kDesktop, 1},
    });
    const base::Time now = base::Time::Now();
    RecentTabsBuilderTestHelper helper;
    for (int d = 0; d < num_devices; ++d) {
      helper.AddSession();
      // A fixed name keeps screenshots stable.
      helper.SetSessionName(d, std::string(kDevices[d].name));
      helper.SetSessionFormFactor(d, kDevices[d].form_factor);
      helper.AddWindow(d);
      for (int i = 0; i < kDevices[d].num_tabs; ++i) {
        helper.AddTabWithInfo(d, 0, now - base::Minutes(100 * d + i),
                              u"Tab " + base::NumberToString16(i));
      }
    }
    helper.ExportToSessionSync(sync_processor_.get());
  }

  // Syncs Laptop (12 tabs) followed by an older Tablet with 0 open tabs.
  void SyncLaptopAndEmptyTablet() {
    SyncDevices(1);
    const base::Time tablet_time = base::Time::Now() - base::Minutes(100);
    sync_pb::SessionSpecifics specifics;
    specifics.set_session_tag("tablet_session_tag");
    sync_pb::SessionHeader* header = specifics.mutable_header();
    header->set_device_type(sync_pb::SyncEnums_DeviceType_TYPE_CROS);
    header->set_device_form_factor(
        sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_TABLET);
    header->set_client_name("Tablet");
    SendSessionSpecifics({specifics}, tablet_time);
  }

  // Opens the top-level app menu while signed out, verifies "Other device
  // tabs" is absent, and screenshots the menu.
  auto ShowAppMenuSignedOutAndScreenshot() {
    return Steps(
        MoveMouseTo(kToolbarAppMenuButtonElementId),
        PressButton(kToolbarAppMenuButtonElementId),
        WaitForShow(AppMenuModel::kHistoryMenuItem),
        WaitForShow(AppMenuModel::kDownloadsMenuItem),
        EnsureNotPresent(AppMenuModel::kOtherDeviceTabsMenuItem),
        SetOnIncompatibleAction(OnIncompatibleAction::kIgnoreAndContinue,
                                kSkipPixelTestsReason),
        ScreenshotSurface(AppMenuModel::kHistoryMenuItem, "app_menu_signed_out",
                          kSignedOutBaselineCl));
  }

  // Opens the submenu, where the laptop shows `max_inline_tabs` of its tabs
  // inline above its flyout row.
  auto ShowSubmenu(int max_inline_tabs) {
    return Steps(
        // Keeps a cursor left over by an earlier test from hovering the menus.
        MoveMouseTo(kToolbarAppMenuButtonElementId),
        PressButton(kToolbarAppMenuButtonElementId),
        SelectMenuItem(AppMenuModel::kOtherDeviceTabsMenuItem, kMouse),
        NameMenuItemWithTitle(kFlyoutRow,
                              l10n_util::GetPluralStringFUTF16(
                                  IDS_OTHER_DEVICE_TABS_SEE_MORE_TABS,
                                  kNumLaptopTabs - max_inline_tabs)));
  }

  // Like ShowSubmenu(), then takes a screenshot of the submenu.
  auto ShowSubmenuAndScreenshot(int max_inline_tabs,
                                std::string_view baseline_cl = kBaselineCl) {
    return Steps(
        ShowSubmenu(max_inline_tabs),
        SetOnIncompatibleAction(OnIncompatibleAction::kIgnoreAndContinue,
                                kSkipPixelTestsReason),
        ScreenshotSurface(kFlyoutRow, "other_device_tabs_menu",
                          std::string(baseline_cl)));
  }

  // Opens the submenu for Laptop (5 inline tabs + flyout) + empty Tablet,
  // screenshots the submenu, and verifies the empty-state title row.
  auto ShowSubmenuWithEmptyDeviceAndScreenshot() {
    return Steps(
        ShowSubmenuAndScreenshot(/*max_inline_tabs=*/5, "8796148"),
        NameMenuItemWithTitle(
            kEmptyStateRow, l10n_util::GetStringFUTF16(
                                IDS_OTHER_DEVICE_TABS_NO_OPEN_TABS, u"Tablet")),
        CheckView(kEmptyStateRow, [](views::MenuItemView* item) {
          if (item->GetType() != views::MenuItemView::Type::kTitle ||
              item->GetEnabled()) {
            return false;
          }
          const std::u16string flyout_title = l10n_util::GetPluralStringFUTF16(
              IDS_OTHER_DEVICE_TABS_SEE_MORE_TABS, kNumLaptopTabs - 5);
          for (views::View* child : item->parent()->children()) {
            if (auto* menu_item =
                    views::AsViewClass<views::MenuItemView>(child)) {
              if (menu_item->title() == flyout_title) {
                return true;
              }
              if (menu_item == item) {
                return false;
              }
            }
          }
          return false;
        }));
  }

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  // Opens the submenu with local history sync off, screenshots it, and opens
  // the history sync opt-in dialog.
  auto ShowSubmenuLocalHistorySyncOffAndActivate() {
    return Steps(
        MoveMouseTo(kToolbarAppMenuButtonElementId),
        PressButton(kToolbarAppMenuButtonElementId),
        SelectMenuItem(AppMenuModel::kOtherDeviceTabsMenuItem, kMouse),
        NameMenuItemWithTitle(
            kSyncHistoryRow,
            l10n_util::GetStringUTF16(IDS_OTHER_DEVICE_TABS_SYNC_HISTORY)),
        SetOnIncompatibleAction(OnIncompatibleAction::kIgnoreAndContinue,
                                kSkipPixelTestsReason),
        ScreenshotSurface(kSyncHistoryRow, "other_device_tabs_menu",
                          kLocalHistorySyncOffBaselineCl),
        SelectMenuItem(kSyncHistoryRow),
        WaitForShow(SigninViewController::kHistorySyncOptinViewId));
  }
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  // Opens the submenu with 0 other devices (State 2.a), verifies the header
  // and sign-in-on-phone prompt, screenshots the submenu, and opens the QR
  // code bubble.
  auto ShowSubmenuZeroOtherDevicesAndActivate() {
    static constexpr char kZeroOtherDevicesHeaderRow[] =
        "zero_other_devices_header_row";
    static constexpr char kSignInOnPhoneRow[] = "sign_in_on_phone_row";
    static constexpr char kZeroOtherDevicesBaselineCl[] = "8797128";
    return Steps(
        MoveMouseTo(kToolbarAppMenuButtonElementId),
        PressButton(kToolbarAppMenuButtonElementId),
        SelectMenuItem(AppMenuModel::kOtherDeviceTabsMenuItem, kMouse),
        NameMenuItemWithTitle(
            kZeroOtherDevicesHeaderRow,
            l10n_util::GetStringUTF16(
                IDS_SEND_TAB_TO_SELF_NO_OTHER_DEVICE_FOUND_TITLE)),
        CheckView(kZeroOtherDevicesHeaderRow,
                  [](views::MenuItemView* item) {
                    return item->GetType() ==
                               views::MenuItemView::Type::kTitle &&
                           !item->GetEnabled();
                  }),
        NameMenuItemWithTitle(
            kSignInOnPhoneRow,
            l10n_util::GetStringUTF16(IDS_SEND_TAB_TO_SELF_SIGN_IN_ON_PHONE)),
        SetOnIncompatibleAction(OnIncompatibleAction::kIgnoreAndContinue,
                                kSkipPixelTestsReason),
        ScreenshotSurface(kSignInOnPhoneRow, "other_device_tabs_menu",
                          kZeroOtherDevicesBaselineCl),
        SelectMenuItem(kSignInOnPhoneRow),
        WaitForShow(kCrossDeviceSigninQrBubbleWebViewElementId),
        CheckResult(
            [this]() {
              return IsCrossDeviceSigninPromoBubbleOpen(
                  browser()->GetProfile());
            },
            true));
  }
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

  // Opens the submenu, verifies it contains only a single disabled title row
  // with `title_id`, and captures a screenshot.
  auto ShowSubmenuSingleTitleRowAndScreenshot(const char* row_name,
                                              int title_id) {
    return Steps(
        // Keeps a cursor left over by an earlier test from hovering the menus.
        MoveMouseTo(kToolbarAppMenuButtonElementId),
        PressButton(kToolbarAppMenuButtonElementId),
        SelectMenuItem(AppMenuModel::kOtherDeviceTabsMenuItem, kMouse),
        NameMenuItemWithTitle(row_name, l10n_util::GetStringUTF16(title_id)),
        CheckView(row_name,
                  [](views::MenuItemView* item) {
                    const auto& children = item->parent()->children();
                    return item->GetType() ==
                               views::MenuItemView::Type::kTitle &&
                           !item->GetEnabled() && children.size() == 1u &&
                           children[0] == item;
                  }),
        SetOnIncompatibleAction(OnIncompatibleAction::kIgnoreAndContinue,
                                kSkipPixelTestsReason),
        ScreenshotSurface(row_name, "other_device_tabs_menu", "9051260"));
  }

  // Opens the submenu when a remote device has History sync off, verifies the
  // disabled title row, and captures a screenshot.
  auto ShowSubmenuRemoteHistorySyncOffAndScreenshot() {
    return Steps(
        MoveMouseTo(kToolbarAppMenuButtonElementId),
        PressButton(kToolbarAppMenuButtonElementId),
        SelectMenuItem(AppMenuModel::kOtherDeviceTabsMenuItem, kMouse),
        NameMenuItemWithTitle(
            kRemoteHistorySyncOffRow,
            l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_HISTORY_SYNC_OFF,
                                       u"iPad Air")),
        CheckView(kRemoteHistorySyncOffRow,
                  [](views::MenuItemView* item) {
                    return item->GetType() ==
                               views::MenuItemView::Type::kTitle &&
                           !item->GetEnabled();
                  }),
        SetOnIncompatibleAction(OnIncompatibleAction::kIgnoreAndContinue,
                                kSkipPixelTestsReason),
        ScreenshotSurface(kRemoteHistorySyncOffRow, "other_device_tabs_menu",
                          kRemoteHistorySyncOffBaselineCl));
  }

  // From the open submenu, opens the last tab of the laptop's flyout after
  // taking a screenshot of the flyout.
  auto OpenFlyoutTab() {
    DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kRestoredTabId);
    const std::vector<RecentTabItem> items =
        RecentTabsBuilder::BuildOtherDeviceTabs(browser());
    const auto it = std::ranges::find(items, RecentTabItem::Type::kMoreTabs,
                                      &RecentTabItem::type);
    CHECK(it != items.end());
    const std::string expected_query(it->children().back().url().query());
    return Steps(
        SetOnIncompatibleAction(OnIncompatibleAction::kIgnoreAndContinue,
                                kSkipPixelTestsReason),
        SelectMenuItem(kFlyoutRow, kMouse),
        NameMenuItemWithTitle(kFlyoutTab, kLastTab),
        ScreenshotSurface(kFlyoutTab, "more_tabs_flyout", kBaselineCl),
        InstrumentNextTab(kRestoredTabId), SelectMenuItem(kFlyoutTab),
        WaitForShow(kRestoredTabId),
        CheckResult([this]() { return browser()->tab_strip_model()->count(); },
                    2),
        // Compares the query, which identifies the tab, as the scheme may be
        // upgraded to HTTPS by now.
        CheckResult(
            [this]() {
              return std::string(browser()
                                     ->tab_strip_model()
                                     ->GetActiveWebContents()
                                     ->GetVisibleURL()
                                     .query());
            },
            expected_query));
  }

  // Verifies the "New" badge on the Other device tabs row, then opens a remote
  // tab to mark the badge feature used.
  auto ShowNewBadgeAndOpenTab() {
    DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kRestoredTabId);
    return Steps(
        // Skips the new-profile grace period that hides badges.
        Do([this]() {
          new_badge_storage().set_profile_creation_time_for_testing(
              base::Time::Now() - base::Days(30));
        }),
        MoveMouseTo(kToolbarAppMenuButtonElementId),
        PressButton(kToolbarAppMenuButtonElementId),
        WaitForShow(AppMenuModel::kOtherDeviceTabsMenuItem),
        CheckViewProperty(AppMenuModel::kOtherDeviceTabsMenuItem,
                          &views::MenuItemView::new_badge_type,
                          std::make_optional(ui::NewBadgeType::kNew)),
        SelectMenuItem(AppMenuModel::kOtherDeviceTabsMenuItem, kMouse),
        NameMenuItemWithTitle(kFirstTab, u"Tab 0"),
        InstrumentNextTab(kRestoredTabId), SelectMenuItem(kFirstTab),
        WaitForShow(kRestoredTabId),
        CheckResult(
            [this]() {
              return new_badge_storage()
                  .ReadNewBadgeData(syncer::kCrossDeviceTabsInAppMenu)
                  .used_count;
            },
            1));
  }

 protected:
  static constexpr int kNumLaptopTabs = 12;
  static constexpr char kFirstTab[] = "first_tab";
  static constexpr char kEmptyStateRow[] = "empty_state_row";
  static constexpr char kFlyoutRow[] = "flyout_row";
  static constexpr char kFlyoutTab[] = "flyout_tab";
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  static constexpr char kSyncHistoryRow[] = "sync_history_row";
  static constexpr char kLocalHistorySyncOffBaselineCl[] = "8815561";
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
  static constexpr char kRemoteHistorySyncOffRow[] =
      "remote_history_sync_off_row";
  static constexpr char kRemoteHistorySyncOffBaselineCl[] = "8795550";
  static constexpr char16_t kLastTab[] = u"Tab 11";
  static constexpr char kSkipPixelTestsReason[] =
      "Should only run in pixel_tests.";
  static constexpr char kBaselineCl[] = "8712703";
  static constexpr char kSignedOutBaselineCl[] = "8946114";
  // Unlike keyboard input, opens submenus without later selecting their first
  // item, which keeps screenshots stable.
  static constexpr auto kMouse =
      ui::test::InteractionTestUtil::InputType::kMouse;

  explicit AppMenuOtherDeviceTabsInteractiveTest(
      bool glow_up,
      bool enable_cross_device_signin = true) {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
    feature_list_.InitWithFeatureStates(
        {{syncer::kCrossDeviceTabsInAppMenu, true},
         {features::kAppMenuGlowUp, glow_up},
         { switches::kCrossDeviceSigninFromDesktop,
           enable_cross_device_signin }});
#else
    feature_list_.InitWithFeatureStates(
        {{syncer::kCrossDeviceTabsInAppMenu, true},
         {features::kAppMenuGlowUp, glow_up}});
#endif
  }

  void SendSessionSpecifics(
      const std::vector<sync_pb::SessionSpecifics>& specifics_list,
      base::Time timestamp) {
    syncer::UpdateResponseDataList updates;
    for (const auto& specifics : specifics_list) {
      syncer::EntityData entity;
      *entity.specifics.mutable_session() = specifics;
      entity.creation_time = timestamp;
      entity.modification_time = timestamp;
      entity.client_tag_hash = syncer::ClientTagHash::FromUnhashed(
          syncer::SESSIONS,
          sync_sessions::SessionStore::GetClientTag(specifics));
      entity.id = entity.client_tag_hash.value();

      syncer::UpdateResponseData update;
      update.entity = std::move(entity);
      update.response_version = next_response_version_++;
      updates.push_back(std::move(update));
    }

    sync_pb::DataTypeState data_type_state;
    data_type_state.set_initial_sync_state(
        sync_pb::DataTypeState_InitialSyncState_INITIAL_SYNC_DONE);
    sync_processor_->OnUpdateReceived(data_type_state, std::move(updates),
                                      /*gc_directive=*/std::nullopt);
    base::RunLoop().RunUntilIdle();
  }

  void SendEmptyOrSingleTabSession(const std::string& session_tag,
                                   const std::string& session_name,
                                   std::optional<std::string> tab_title,
                                   base::Time timestamp) {
    sync_pb::SessionSpecifics header_specifics;
    header_specifics.set_session_tag(session_tag);
    sync_pb::SessionHeader* header = header_specifics.mutable_header();
    header->set_device_type(sync_pb::SyncEnums_DeviceType_TYPE_CROS);
    header->set_device_form_factor(
        sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP);
    header->set_client_name(session_name);

    if (!tab_title.has_value()) {
      SendSessionSpecifics({header_specifics}, timestamp);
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

    SendSessionSpecifics({tab_specifics, header_specifics}, timestamp);
  }

  syncer::DataTypeProcessor* sync_processor() { return sync_processor_.get(); }

  user_education::UserEducationStorageService& new_badge_storage() {
    return UserEducationServiceFactory::GetForBrowserContext(
               browser()->GetProfile())
        ->user_education_storage_service();
  }

  syncer::FakeDeviceInfoTracker* device_info_tracker() {
    return static_cast<syncer::FakeDeviceInfoSyncService*>(
               DeviceInfoSyncServiceFactory::GetForProfile(
                   browser()->GetProfile()))
        ->GetDeviceInfoTracker();
  }

  std::unique_ptr<syncer::DeviceInfo> BuildRemoteDeviceInfo(
      const std::string& guid,
      const std::string& client_name,
      bool has_sessions) {
    return syncer::TestDeviceInfoBuilder(syncer::DeviceInfo::OsType::kLinux)
        .WithGuid(guid)
        .WithClientName(client_name)
        .WithInterestedDataTypes(
            has_sessions
                ? syncer::DataTypeSet({syncer::DEVICE_INFO, syncer::SESSIONS})
                : syncer::DataTypeSet({syncer::DEVICE_INFO}))
        .Build();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<syncer::DataTypeProcessor> sync_processor_;
  int next_response_version_ = 1;
};

class AppMenuOtherDeviceTabsGlowUpInteractiveTest
    : public AppMenuOtherDeviceTabsInteractiveTest {
 public:
  AppMenuOtherDeviceTabsGlowUpInteractiveTest()
      : AppMenuOtherDeviceTabsInteractiveTest(/*glow_up=*/true) {}
};

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
class AppMenuOtherDeviceTabsClassicCrossDeviceSigninOffInteractiveTest
    : public AppMenuOtherDeviceTabsInteractiveTest {
 public:
  AppMenuOtherDeviceTabsClassicCrossDeviceSigninOffInteractiveTest()
      : AppMenuOtherDeviceTabsInteractiveTest(
            /*glow_up=*/false,
            /*enable_cross_device_signin=*/false) {}
};

class AppMenuOtherDeviceTabsGlowUpCrossDeviceSigninOffInteractiveTest
    : public AppMenuOtherDeviceTabsInteractiveTest {
 public:
  AppMenuOtherDeviceTabsGlowUpCrossDeviceSigninOffInteractiveTest()
      : AppMenuOtherDeviceTabsInteractiveTest(
            /*glow_up=*/true,
            /*enable_cross_device_signin=*/false) {}
};
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsInteractiveTest, OpenFlyoutTab) {
  SyncDevices(1);
  RunTestSequence(ShowSubmenuAndScreenshot(/*max_inline_tabs=*/10),
                  OpenFlyoutTab());
}

IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsInteractiveTest,
                       ShowSubmenuWithTwoDevices) {
  SyncDevices(2);
  RunTestSequence(ShowSubmenuAndScreenshot(/*max_inline_tabs=*/5));
}

IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsInteractiveTest,
                       ShowSubmenuWithFourDevices) {
  SyncDevices(4);
  RunTestSequence(ShowSubmenuAndScreenshot(/*max_inline_tabs=*/3));
}

IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsInteractiveTest,
                       ShowSubmenuWithEmptyDevice) {
  SyncLaptopAndEmptyTablet();
  RunTestSequence(ShowSubmenuWithEmptyDeviceAndScreenshot());
}

IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsInteractiveTest,
                       HidesMenuItemWhenSignedOut) {
  RunTestSequence(ShowAppMenuSignedOutAndScreenshot());
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsInteractiveTest,
                       ShowSubmenuLocalHistorySyncOff) {
  SignIn();
  RunTestSequence(ShowSubmenuLocalHistorySyncOffAndActivate());
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsInteractiveTest,
                       ShowSubmenuZeroOtherDevices) {
  SignInAndStartSessionSync();
  RunTestSequence(ShowSubmenuZeroOtherDevicesAndActivate());
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsInteractiveTest,
                       ShowSubmenuRemoteHistorySyncOff) {
  AddRemoteHistorySyncOffDevice("remote_guid_1", "iPad Air");
  RunTestSequence(ShowSubmenuRemoteHistorySyncOffAndScreenshot());
}

IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsInteractiveTest,
                       ShowSubmenuLoading) {
  static constexpr char kLoadingRow[] = "loading_row";
  SignInAndStartSessionSync(/*complete_initial_sync=*/false);
  RunTestSequence(
      ShowSubmenuSingleTitleRowAndScreenshot(kLoadingRow, IDS_HISTORY_LOADING));
}

// Like inline tabs, a Ctrl/Cmd-clicked flyout tab opens without closing the
// menu. Replays what the menu does on such a click, as synthetic modifier
// clicks are unreliable on Mac and lose the modifier on ChromeOS.
IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsInteractiveTest,
                       CtrlClickFlyoutTabKeepsMenuOpen) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kRestoredTabId);
#if BUILDFLAG(IS_MAC)
  constexpr int kFlags = ui::EF_LEFT_MOUSE_BUTTON | ui::EF_COMMAND_DOWN;
#else
  constexpr int kFlags = ui::EF_LEFT_MOUSE_BUTTON | ui::EF_CONTROL_DOWN;
#endif
  const ui::MouseEvent click(ui::EventType::kMouseReleased, gfx::Point(),
                             gfx::Point(), base::TimeTicks::Now(), kFlags,
                             ui::EF_LEFT_MOUSE_BUTTON);
  SyncDevices(1);
  RunTestSequence(
      ShowSubmenu(/*max_inline_tabs=*/10), SelectMenuItem(kFlyoutRow),
      NameMenuItemWithTitle(kFlyoutTab, kLastTab),
      InstrumentNextTab(kRestoredTabId),
      CheckView(
          kFlyoutTab,
          [&click](views::MenuItemView* item) {
            return item->GetDelegate()->ShouldExecuteCommandWithoutClosingMenu(
                item->GetCommand(), click);
          }),
      WithView(kFlyoutTab,
               [](views::MenuItemView* item) {
                 item->GetDelegate()->ExecuteCommand(item->GetCommand(),
                                                     kFlags);
               }),
      WaitForShow(kRestoredTabId), EnsurePresent(kFlyoutTab));
}

IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsGlowUpInteractiveTest,
                       OpenFlyoutTab) {
  SyncDevices(1);
  RunTestSequence(ShowSubmenuAndScreenshot(/*max_inline_tabs=*/10),
                  OpenFlyoutTab());
}

IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsGlowUpInteractiveTest,
                       ShowSubmenuWithTwoDevices) {
  SyncDevices(2);
  RunTestSequence(ShowSubmenuAndScreenshot(/*max_inline_tabs=*/5));
}

IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsGlowUpInteractiveTest,
                       ShowSubmenuWithFourDevices) {
  SyncDevices(4);
  RunTestSequence(ShowSubmenuAndScreenshot(/*max_inline_tabs=*/3));
}

IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsGlowUpInteractiveTest,
                       ShowSubmenuWithEmptyDevice) {
  SyncLaptopAndEmptyTablet();
  RunTestSequence(ShowSubmenuWithEmptyDeviceAndScreenshot());
}

IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsGlowUpInteractiveTest,
                       HidesMenuItemWhenSignedOut) {
  RunTestSequence(ShowAppMenuSignedOutAndScreenshot());
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsGlowUpInteractiveTest,
                       ShowSubmenuLocalHistorySyncOff) {
  SignIn();
  RunTestSequence(ShowSubmenuLocalHistorySyncOffAndActivate());
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsGlowUpInteractiveTest,
                       ShowSubmenuZeroOtherDevices) {
  SignInAndStartSessionSync();
  RunTestSequence(ShowSubmenuZeroOtherDevicesAndActivate());
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsGlowUpInteractiveTest,
                       ShowSubmenuRemoteHistorySyncOff) {
  AddRemoteHistorySyncOffDevice("remote_guid_1", "iPad Air");
  RunTestSequence(ShowSubmenuRemoteHistorySyncOffAndScreenshot());
}

IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsGlowUpInteractiveTest,
                       ShowSubmenuLoading) {
  static constexpr char kLoadingRow[] = "loading_row";
  SignInAndStartSessionSync(/*complete_initial_sync=*/false);
  RunTestSequence(
      ShowSubmenuSingleTitleRowAndScreenshot(kLoadingRow, IDS_HISTORY_LOADING));
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
IN_PROC_BROWSER_TEST_F(
    AppMenuOtherDeviceTabsClassicCrossDeviceSigninOffInteractiveTest,
    ShowSubmenuWithNoDevices) {
  static constexpr char kHeaderRow[] = "zero_other_devices_header_row";
  SignInAndStartSessionSync();
  RunTestSequence(ShowSubmenuSingleTitleRowAndScreenshot(
      kHeaderRow, IDS_SEND_TAB_TO_SELF_NO_OTHER_DEVICE_FOUND_TITLE));
}

IN_PROC_BROWSER_TEST_F(
    AppMenuOtherDeviceTabsGlowUpCrossDeviceSigninOffInteractiveTest,
    ShowSubmenuWithNoDevices) {
  static constexpr char kHeaderRow[] = "zero_other_devices_header_row";
  SignInAndStartSessionSync();
  RunTestSequence(ShowSubmenuSingleTitleRowAndScreenshot(
      kHeaderRow, IDS_SEND_TAB_TO_SELF_NO_OTHER_DEVICE_FOUND_TITLE));
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

// Separate fixture names so these non-pixel tests are not matched by
// `AppMenuOtherDeviceTabs*.*` in pixel_tests.filter.
using ClassicAppMenuOtherDeviceTabsInteractiveTest =
    AppMenuOtherDeviceTabsInteractiveTest;
using ActionAppMenuOtherDeviceTabsInteractiveTest =
    AppMenuOtherDeviceTabsGlowUpInteractiveTest;

IN_PROC_BROWSER_TEST_F(ClassicAppMenuOtherDeviceTabsInteractiveTest,
                       NewBadgeShownAndUsedOnOpenTab) {
  SyncDevices(1);
  RunTestSequence(ShowNewBadgeAndOpenTab());
}

IN_PROC_BROWSER_TEST_F(ActionAppMenuOtherDeviceTabsInteractiveTest,
                       NewBadgeShownAndUsedOnOpenTab) {
  SyncDevices(1);
  RunTestSequence(ShowNewBadgeAndOpenTab());
}

IN_PROC_BROWSER_TEST_F(ActionAppMenuOtherDeviceTabsInteractiveTest,
                       OtherDeviceTabsSubmenuUpdatesWhenDevicesChange) {
  SignInAndStartSessionSync();

  AppMenuControl* menu_control =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->toolbar_button_provider()
          ->GetAppMenuControl();
  ASSERT_TRUE(menu_control);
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

  std::vector<std::u16string> expected_titles = {l10n_util::GetStringUTF16(
      IDS_SEND_TAB_TO_SELF_NO_OTHER_DEVICE_FOUND_TITLE)};
  if (switches::IsCrossDeviceSigninFromDesktopEnabled()) {
    expected_titles.push_back(
        l10n_util::GetStringUTF16(IDS_SEND_TAB_TO_SELF_SIGN_IN_ON_PHONE));
  }
  EXPECT_THAT(GetSubmenuItemTitles(other_device_tabs_item),
              testing::ElementsAreArray(expected_titles));

  const base::Time now = base::Time::Now();
  RecentTabsBuilderTestHelper helper;
  helper.AddSession();
  helper.AddWindow(0);
  helper.AddTabWithInfo(0, 0, now - base::Minutes(10), u"Old");
  helper.ExportToSessionSync(sync_processor());
  ASSERT_TRUE(
      FindMenuItemWithTitle(other_device_tabs_item->GetSubmenu(), u"Old"));

  helper.AddTabWithInfo(0, 0, now - base::Minutes(5), u"New");
  helper.ExportToSessionSync(sync_processor());

  ASSERT_THAT(GetSubmenuItemTitles(other_device_tabs_item),
              ElementsAre(GetSessionName(helper, 0), u"New", u"Old"));

  // Add a 0-tab device, open a tab on it, close its last tab, then delete it
  // while the submenu remains open.
  const std::u16string empty_state_label = l10n_util::GetStringFUTF16(
      IDS_OTHER_DEVICE_TABS_NO_OPEN_TABS, u"Empty Device");
  SendEmptyOrSingleTabSession("empty_tag", "Empty Device", std::nullopt, now);
  ASSERT_THAT(GetSubmenuItemTitles(other_device_tabs_item),
              ElementsAre(empty_state_label, GetSessionName(helper, 0), u"New",
                          u"Old"));

  SendEmptyOrSingleTabSession("empty_tag", "Empty Device", "Empty Device Tab",
                              now);
  ASSERT_THAT(GetSubmenuItemTitles(other_device_tabs_item),
              ElementsAre(u"Empty Device", u"Empty Device Tab",
                          GetSessionName(helper, 0), u"New", u"Old"));

  SendEmptyOrSingleTabSession("empty_tag", "Empty Device", std::nullopt, now);
  ASSERT_THAT(GetSubmenuItemTitles(other_device_tabs_item),
              ElementsAre(empty_state_label, GetSessionName(helper, 0), u"New",
                          u"Old"));
  views::MenuItemView* empty_item = FindMenuItemWithTitle(
      other_device_tabs_item->GetSubmenu(), empty_state_label);
  ASSERT_TRUE(empty_item);
  EXPECT_EQ(views::MenuItemView::Type::kTitle, empty_item->GetType());
  EXPECT_FALSE(empty_item->GetEnabled());

  SessionSyncServiceFactory::GetForProfile(browser()->GetProfile())
      ->GetOpenTabsUIDelegate()
      ->DeleteForeignSession("empty_tag");
  ASSERT_THAT(GetSubmenuItemTitles(other_device_tabs_item),
              ElementsAre(GetSessionName(helper, 0), u"New", u"Old"));

  views::MenuItemView* tab_item =
      FindMenuItemWithTitle(other_device_tabs_item->GetSubmenu(), u"New");
  ASSERT_TRUE(tab_item);
  const std::vector<RecentTabItem> items =
      RecentTabsBuilder::BuildOtherDeviceTabs(browser());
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

IN_PROC_BROWSER_TEST_F(ActionAppMenuOtherDeviceTabsInteractiveTest,
                       OtherDeviceTabsSubmenuRemoteHistorySyncOff) {
  SignInAndStartSessionSync();

  std::unique_ptr<syncer::DeviceInfo> off_device = BuildRemoteDeviceInfo(
      "remote_guid_1", "iPad Air", /*has_sessions=*/false);
  const syncer::DeviceInfo* off_device_ptr = off_device.get();
  device_info_tracker()->Add(std::move(off_device));

  AppMenuControl* menu_control =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->toolbar_button_provider()
          ->GetAppMenuControl();
  ASSERT_TRUE(menu_control);
  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);

  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);
  views::MenuItemView* other_device_tabs_item =
      action_menu->root_menu_item_for_testing()->GetMenuItemByID(
          kActionOtherDeviceTabsSubmenu);
  ASSERT_TRUE(other_device_tabs_item);
  other_device_tabs_item->GetMenuController()->SelectItemAndOpenSubmenu(
      other_device_tabs_item);
  ASSERT_TRUE(other_device_tabs_item->GetSubmenu()->IsShowing());

  const std::u16string expected_header = l10n_util::GetStringFUTF16(
      IDS_OTHER_DEVICE_TABS_HISTORY_SYNC_OFF, u"iPad Air");
  EXPECT_THAT(GetSubmenuItemTitles(other_device_tabs_item),
              ElementsAre(expected_header));
  views::MenuItemView* header_item = FindMenuItemWithTitle(
      other_device_tabs_item->GetSubmenu(), expected_header);
  ASSERT_TRUE(header_item);
  EXPECT_EQ(views::MenuItemView::Type::kTitle, header_item->GetType());
  EXPECT_FALSE(header_item->GetEnabled());

  // Mixed state: synced device alongside remote device with history sync off.
  RecentTabsBuilderTestHelper helper;
  helper.AddSession();
  helper.AddWindow(0);
  helper.AddTabWithInfo(0, 0, base::Time::Now() - base::Minutes(5),
                        u"Remote Tab");
  helper.ExportToSessionSync(sync_processor());
  EXPECT_THAT(
      GetSubmenuItemTitles(other_device_tabs_item),
      ElementsAre(GetSessionName(helper, 0), u"Remote Tab", expected_header));

  // Live rebuild on `OnDeviceInfoChange()` when remote device turns SESSIONS
  // on.
  std::unique_ptr<syncer::DeviceInfo> on_device =
      BuildRemoteDeviceInfo("remote_guid_1", "iPad Air", /*has_sessions=*/true);
  const syncer::DeviceInfo* on_device_ptr = on_device.get();
  device_info_tracker()->Remove(off_device_ptr);
  device_info_tracker()->Add(std::move(on_device));
  EXPECT_THAT(GetSubmenuItemTitles(other_device_tabs_item),
              ElementsAre(GetSessionName(helper, 0), u"Remote Tab"));

  // Live rebuild when remote device turns SESSIONS back off.
  device_info_tracker()->Remove(on_device_ptr);
  device_info_tracker()->Add(BuildRemoteDeviceInfo("remote_guid_1", "iPad Air",
                                                   /*has_sessions=*/false));
  EXPECT_THAT(
      GetSubmenuItemTitles(other_device_tabs_item),
      ElementsAre(GetSessionName(helper, 0), u"Remote Tab", expected_header));

  menu_control->CloseMenu();
}

// Fixture name starts with `AppMenuOtherDeviceTabs` so it is matched by
// `AppMenuOtherDeviceTabs*.*` in pixel_tests.filter.
class AppMenuOtherDeviceTabsGlowUpVisibilityInteractiveTest
    : public ActionAppMenuOtherDeviceTabsInteractiveTest {
 public:
  AppMenuOtherDeviceTabsGlowUpVisibilityInteractiveTest() {
    visibility_feature_list_.InitAndEnableFeature(
        syncer::kDeviceTabVisibilitySettings);
  }

 protected:
  static constexpr char kManageVisibilityRow[] = "manage_visibility_row";
  static constexpr char kDeviceTabVisibilityBaselineCl[] = "8992349";

  auto ShowSubmenuAndScreenshotVisibilityFooter() {
    return Steps(
        // Keeps a cursor left over by an earlier test from hovering the menus.
        MoveMouseTo(kToolbarAppMenuButtonElementId),
        PressButton(kToolbarAppMenuButtonElementId),
        SelectMenuItem(AppMenuModel::kOtherDeviceTabsMenuItem, kMouse),
        NameMenuItemWithTitle(
            kManageVisibilityRow,
            l10n_util::GetStringUTF16(IDS_OTHER_DEVICE_TABS_MANAGE_VISIBILITY)),
        CheckView(kManageVisibilityRow,
                  [](views::MenuItemView* item) {
                    if (!item->GetEnabled()) {
                      return false;
                    }
                    const auto& children = item->parent()->children();
                    return children.size() >= 2u && children.back() == item &&
                           views::IsViewClass<views::MenuSeparator>(
                               children[children.size() - 2]);
                  }),
        SetOnIncompatibleAction(OnIncompatibleAction::kIgnoreAndContinue,
                                kSkipPixelTestsReason),
        ScreenshotSurface(kManageVisibilityRow, "other_device_tabs_menu",
                          kDeviceTabVisibilityBaselineCl));
  }

 private:
  base::test::ScopedFeatureList visibility_feature_list_;
};

IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsGlowUpVisibilityInteractiveTest,
                       ShowSubmenuWithDevices) {
  SignInAndStartSessionSync();
  const base::Time now = base::Time::Now();
  RecentTabsBuilderTestHelper helper;
  helper.AddSession();
  // A fixed name keeps screenshots stable.
  helper.SetSessionName(0, "Laptop");
  helper.SetSessionFormFactor(0, syncer::DeviceInfo::FormFactor::kDesktop);
  helper.AddWindow(0);
  helper.AddTabWithInfo(0, 0, now - base::Minutes(1), u"Tab 0");
  helper.AddTabWithInfo(0, 0, now - base::Minutes(2), u"Tab 1");
  helper.ExportToSessionSync(sync_processor());

  RunTestSequence(ShowSubmenuAndScreenshotVisibilityFooter());
}

IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsGlowUpVisibilityInteractiveTest,
                       ShowSubmenuWithNoDevices) {
  SignInAndStartSessionSync();

  // With 0 remote devices, the manage-visibility footer and its leading
  // divider are omitted.
  static constexpr char kHeaderRow[] = "zero_other_devices_header_row";
  if (!switches::IsCrossDeviceSigninFromDesktopEnabled()) {
    RunTestSequence(ShowSubmenuSingleTitleRowAndScreenshot(
        kHeaderRow, IDS_SEND_TAB_TO_SELF_NO_OTHER_DEVICE_FOUND_TITLE));
    return;
  }

  static constexpr char kSignInOnPhoneRow[] = "sign_in_on_phone_row";
  RunTestSequence(
      MoveMouseTo(kToolbarAppMenuButtonElementId),
      PressButton(kToolbarAppMenuButtonElementId),
      SelectMenuItem(AppMenuModel::kOtherDeviceTabsMenuItem, kMouse),
      NameMenuItemWithTitle(
          kHeaderRow, l10n_util::GetStringUTF16(
                          IDS_SEND_TAB_TO_SELF_NO_OTHER_DEVICE_FOUND_TITLE)),
      CheckView(kHeaderRow,
                [](views::MenuItemView* item) {
                  return item->GetType() == views::MenuItemView::Type::kTitle &&
                         !item->GetEnabled();
                }),
      NameMenuItemWithTitle(
          kSignInOnPhoneRow,
          l10n_util::GetStringUTF16(IDS_SEND_TAB_TO_SELF_SIGN_IN_ON_PHONE)),
      CheckView(kSignInOnPhoneRow,
                [](views::MenuItemView* item) {
                  const auto& children = item->parent()->children();
                  return item->GetEnabled() && children.size() == 2u &&
                         children[1] == item;
                }),
      SetOnIncompatibleAction(OnIncompatibleAction::kIgnoreAndContinue,
                              kSkipPixelTestsReason),
      ScreenshotSurface(kSignInOnPhoneRow, "other_device_tabs_menu",
                        kDeviceTabVisibilityBaselineCl));
}

// Classic app menu; `AppMenuOtherDeviceTabsGlowUpSidePanelInteractiveTest`
// covers kAppMenuGlowUp. Fixture names start with `AppMenuOtherDeviceTabs` so
// they are matched by `AppMenuOtherDeviceTabs*.*` in pixel_tests.filter.
class AppMenuOtherDeviceTabsSidePanelInteractiveTest
    : public AppMenuOtherDeviceTabsInteractiveTest {
 public:
  AppMenuOtherDeviceTabsSidePanelInteractiveTest()
      : AppMenuOtherDeviceTabsSidePanelInteractiveTest(/*glow_up=*/false) {}

 protected:
  static constexpr char kShowInSidePanelRow[] = "show_in_side_panel_row";
  static constexpr char kSidePanelBaselineCl[] = "8991412";

  explicit AppMenuOtherDeviceTabsSidePanelInteractiveTest(bool glow_up)
      : AppMenuOtherDeviceTabsInteractiveTest(glow_up) {
    side_panel_feature_list_.InitAndEnableFeature(
        features::kTabsFromOtherDevicesSidePanel);
  }

  auto ShowSubmenuAndScreenshotSidePanelRow() {
    return Steps(
        // Keeps a cursor left over by an earlier test from hovering the menus.
        MoveMouseTo(kToolbarAppMenuButtonElementId),
        PressButton(kToolbarAppMenuButtonElementId),
        SelectMenuItem(AppMenuModel::kOtherDeviceTabsMenuItem, kMouse),
        NameMenuItemWithTitle(kShowInSidePanelRow,
                              l10n_util::GetStringUTF16(
                                  IDS_SIDE_PANEL_SHOW_TABS_FROM_OTHER_DEVICES)),
        CheckView(kShowInSidePanelRow,
                  [](views::MenuItemView* item) {
                    if (!item->GetEnabled()) {
                      return false;
                    }
                    const auto& children = item->parent()->children();
                    return children.size() >= 2u && children[0] == item &&
                           views::IsViewClass<views::MenuSeparator>(
                               children[1]);
                  }),
        SetOnIncompatibleAction(OnIncompatibleAction::kIgnoreAndContinue,
                                kSkipPixelTestsReason),
        ScreenshotSurface(kShowInSidePanelRow, "other_device_tabs_menu",
                          kSidePanelBaselineCl));
  }

  void RunShowSubmenuWithDevices() {
    SyncDevices(1);
    RunTestSequence(ShowSubmenuAndScreenshotSidePanelRow());
  }

 private:
  base::test::ScopedFeatureList side_panel_feature_list_;
};

class AppMenuOtherDeviceTabsGlowUpSidePanelInteractiveTest
    : public AppMenuOtherDeviceTabsSidePanelInteractiveTest {
 public:
  AppMenuOtherDeviceTabsGlowUpSidePanelInteractiveTest()
      : AppMenuOtherDeviceTabsSidePanelInteractiveTest(/*glow_up=*/true) {}
};

IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsSidePanelInteractiveTest,
                       ShowSubmenuWithDevices) {
  RunShowSubmenuWithDevices();
}

IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsGlowUpSidePanelInteractiveTest,
                       ShowSubmenuWithDevices) {
  RunShowSubmenuWithDevices();
}

IN_PROC_BROWSER_TEST_F(AppMenuOtherDeviceTabsGlowUpVisibilityInteractiveTest,
                       ShowSubmenuAllDevicesHidden) {
  SignInAndStartSessionSync();
  const base::Time now = base::Time::Now();
  RecentTabsBuilderTestHelper helper;
  helper.AddSession();
  helper.SetSessionName(0, "Laptop");
  helper.SetSessionFormFactor(0, syncer::DeviceInfo::FormFactor::kDesktop);
  helper.AddWindow(0);
  helper.AddTabWithInfo(0, 0, now - base::Minutes(1), u"Tab 0");
  helper.ExportToSessionSync(sync_processor());
  sync_sessions::SessionSyncPrefs(browser()->GetProfile()->GetPrefs())
      .SetSessionVisibility(
          "session_tag" + base::NumberToString(helper.GetSessionID(0).id()),
          sync_sessions::SessionVisibility::kHidden);

  static constexpr char kHeaderRow[] = "all_devices_hidden_header_row";
  static constexpr char kAllDevicesHiddenBaselineCl[] = "9054619";
  RunTestSequence(
      // Keeps a cursor left over by an earlier test from hovering the menus.
      MoveMouseTo(kToolbarAppMenuButtonElementId),
      PressButton(kToolbarAppMenuButtonElementId),
      SelectMenuItem(AppMenuModel::kOtherDeviceTabsMenuItem, kMouse),
      NameMenuItemWithTitle(
          kHeaderRow,
          l10n_util::GetStringUTF16(IDS_OTHER_DEVICE_TABS_NO_DEVICES_LISTED)),
      CheckView(kHeaderRow,
                [](views::MenuItemView* item) {
                  return item->GetType() == views::MenuItemView::Type::kTitle &&
                         !item->GetEnabled();
                }),
      NameMenuItemWithTitle(
          kManageVisibilityRow,
          l10n_util::GetStringUTF16(IDS_OTHER_DEVICE_TABS_MANAGE_VISIBILITY)),
      CheckView(kManageVisibilityRow,
                [](views::MenuItemView* item) {
                  const auto& children = item->parent()->children();
                  return item->GetEnabled() && children.size() == 2u &&
                         children[1] == item;
                }),
      SetOnIncompatibleAction(OnIncompatibleAction::kIgnoreAndContinue,
                              kSkipPixelTestsReason),
      ScreenshotSurface(kManageVisibilityRow, "other_device_tabs_menu",
                        kAllDevicesHiddenBaselineCl));
}

namespace {

void MiddleClickMenuItem(views::MenuItemView* item) {
  views::MenuItemView* parent_menu = item->GetParentMenuItem();
  ASSERT_TRUE(parent_menu);
  views::SubmenuView* submenu = parent_menu->GetSubmenu();
  ASSERT_TRUE(submenu);
  views::Widget* menu_widget = submenu->GetWidget();
  ASSERT_TRUE(menu_widget);
  menu_widget->LayoutRootViewIfNecessary();
  item->ScrollViewToVisible();

  const gfx::Point point_in_screen = item->GetBoundsInScreen().CenterPoint();
  gfx::Point point_in_menu = point_in_screen;
  views::View::ConvertPointFromScreen(menu_widget->GetRootView(),
                                      &point_in_menu);

  ui::MouseEvent press_event(ui::EventType::kMousePressed, point_in_menu,
                             point_in_screen, base::TimeTicks::Now(),
                             ui::EF_MIDDLE_MOUSE_BUTTON,
                             ui::EF_MIDDLE_MOUSE_BUTTON);
  menu_widget->OnMouseEvent(&press_event);

  ui::MouseEvent release_event(ui::EventType::kMouseReleased, point_in_menu,
                               point_in_screen, base::TimeTicks::Now(),
                               ui::EF_MIDDLE_MOUSE_BUTTON,
                               ui::EF_MIDDLE_MOUSE_BUTTON);
  menu_widget->OnMouseEvent(&release_event);
}

class ActionAppMenuInteractiveTest : public InteractiveBrowserTest {
 public:
  ActionAppMenuInteractiveTest() {
    scoped_feature_list_.InitAndEnableFeature(features::kAppMenuGlowUp);
  }
  ~ActionAppMenuInteractiveTest() override = default;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// This test runs in interactive_ui_tests because it keeps the open menu popup
// alive across navigation RunLoops, where concurrent browser_tests windows can
// steal focus/capture on Windows and dismiss the menu.
IN_PROC_BROWSER_TEST_F(
    ActionAppMenuInteractiveTest,
    MiddleClickBookmarkOpensInNewBackgroundTabWithoutClosingMenu) {
  const GURL url_a("about:blank#a");
  const GURL url_c1("about:blank#c1");
  const GURL url_c2("about:blank#c2");

  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  bookmarks::test::WaitForBookmarkModelToLoad(model);
  const bookmarks::BookmarkNode* bb_node = model->bookmark_bar_node();
  model->AddURL(bb_node, 0, u"Bookmark A", url_a);
  const bookmarks::BookmarkNode* folder_c =
      model->AddFolder(bb_node, 1, u"Folder C");
  model->AddURL(folder_c, 0, u"Child 1", url_c1);
  model->AddURL(folder_c, 1, u"Child 2", url_c2);

  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  views::MenuController::TurnOffMenuSelectionHoldForTest();

  AppMenuControl* menu_control =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->toolbar_button_provider()
          ->GetAppMenuControl();
  ASSERT_TRUE(menu_control);
  menu_control->ShowMenuWithFlags(views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu_control->IsMenuShowing());

  ActionAppMenu* action_menu = menu_control->GetActionAppMenuForTesting();
  ASSERT_TRUE(action_menu);
  views::MenuItemView* root = action_menu->root_menu_item_for_testing();
  ASSERT_TRUE(root);
  views::MenuItemView* bookmarks_item =
      root->GetMenuItemByID(kActionBookmarksSubmenu);
  ASSERT_TRUE(bookmarks_item);

  bookmarks_item->GetMenuController()->SelectItemAndOpenSubmenu(bookmarks_item);
  ASSERT_TRUE(bookmarks_item->GetSubmenu()->IsShowing());

  views::MenuItemView* item_a =
      FindMenuItemWithTitle(bookmarks_item->GetSubmenu(), u"Bookmark A");
  views::MenuItemView* item_folder_c =
      FindMenuItemWithTitle(bookmarks_item->GetSubmenu(), u"Folder C");
  ASSERT_TRUE(item_a);
  ASSERT_TRUE(item_folder_c);

  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_EQ(tab_strip_model->count(), 1);
  ASSERT_EQ(tab_strip_model->active_index(), 0);

  // Middle-clicking a bookmark opens it in a new background tab and keeps the
  // menu open.
  {
    content::TestNavigationObserver nav_observer(url_a);
    nav_observer.StartWatchingNewWebContents();
    MiddleClickMenuItem(item_a);
    nav_observer.Wait();
  }
  EXPECT_TRUE(menu_control->IsMenuShowing());
  ASSERT_EQ(tab_strip_model->count(), 2);
  EXPECT_EQ(tab_strip_model->active_index(), 0);
  EXPECT_EQ(tab_strip_model->GetWebContentsAt(1)->GetLastCommittedURL(), url_a);

  // Middle-clicking a bookmark folder closes the menu and opens all bookmarks
  // in the folder in new background tabs.
  {
    content::TestNavigationObserver nav_observer_c1(url_c1);
    content::TestNavigationObserver nav_observer_c2(url_c2);
    nav_observer_c1.StartWatchingNewWebContents();
    nav_observer_c2.StartWatchingNewWebContents();
    MiddleClickMenuItem(item_folder_c);
    ASSERT_TRUE(
        base::test::RunUntil([&]() { return !menu_control->IsMenuShowing(); }));
    nav_observer_c1.Wait();
    nav_observer_c2.Wait();
  }
  ASSERT_EQ(tab_strip_model->count(), 4);
  EXPECT_EQ(tab_strip_model->active_index(), 0);
  EXPECT_EQ(tab_strip_model->GetWebContentsAt(2)->GetLastCommittedURL(),
            url_c1);
  EXPECT_EQ(tab_strip_model->GetWebContentsAt(3)->GetLastCommittedURL(),
            url_c2);
}

}  // namespace
