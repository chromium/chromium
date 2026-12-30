// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/app_menu/action_app_menu.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/feature.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/number_formatting.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "base/values.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/bookmarks/bookmark_merged_surface_service.h"
#include "chrome/browser/bookmarks/bookmark_merged_surface_service_factory.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/bookmarks/managed_bookmark_service_factory.h"
#include "chrome/browser/defaults.h"
#include "chrome/browser/favicon/favicon_service_factory.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/send_tab_to_self_sync_service_factory.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/actions/actions_util.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/actions/chrome_action_properties.h"
#include "chrome/browser/ui/bookmarks/bookmark_stats.h"
#include "chrome/browser/ui/bookmarks/bookmark_utils_desktop.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/global_error/global_error_service.h"
#include "chrome/browser/ui/global_error/global_error_service_factory.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/safety_hub/menu_notification_service.h"
#include "chrome/browser/ui/safety_hub/menu_notification_service_factory.h"
#include "chrome/browser/ui/safety_hub/safe_browsing_result.h"
#include "chrome/browser/ui/safety_hub/safety_hub_util.h"
#include "chrome/browser/ui/side_panel/side_panel_action_callback.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/tabs/recent_tabs_builder.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/saved_tab_group_metrics.h"
#include "chrome/browser/ui/toolbar/app_menu_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/app_menu/action_app_menu_manager.h"
#include "chrome/browser/ui/views/app_menu/action_app_menu_metrics.h"
#include "chrome/browser/ui/views/app_menu/action_app_menu_test_base.h"
#include "chrome/browser/ui/views/app_menu/app_menu_action_item.h"
#include "chrome/browser/ui/views/app_menu/app_menu_block_button.h"
#include "chrome/browser/ui/views/app_menu/app_menu_block_view.h"
#include "chrome/browser/ui/views/app_menu/app_menu_chip_view.h"
#include "chrome/browser/ui/views/app_menu/app_menu_context_menu_delegate.h"
#include "chrome/browser/ui/views/app_menu/app_menu_drag_and_drop_delegate.h"
#include "chrome/browser/ui/views/app_menu/app_menu_footer_button.h"
#include "chrome/browser/ui/views/app_menu/app_menu_footer_view.h"
#include "chrome/browser/ui/views/app_menu/app_menu_minor_text_view.h"
#include "chrome/browser/ui/views/app_menu/app_menu_search_bar_view.h"
#include "chrome/browser/ui/views/app_menu/app_menu_search_controller.h"
#include "chrome/browser/ui/views/app_menu/app_menu_zoom_view.h"
#include "chrome/browser/ui/views/app_menu/recent_tabs_dynamic_menu.h"
#include "chrome/browser/ui/views/bookmarks/bookmark_context_menu.h"
#include "chrome/browser/ui/views/chrome_layout_provider.h"
#include "chrome/browser/user_education/user_education_service.h"
#include "chrome/browser/user_education/user_education_service_factory.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/user_education/mock_browser_user_education_interface.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/common/bookmark_bar_visibility_state.h"
#include "components/bookmarks/common/bookmark_pref_names.h"
#include "components/favicon/core/test/mock_favicon_service.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/prefs/pref_service.h"
#include "components/saved_tab_groups/public/saved_tab_group.h"
#include "components/saved_tab_groups/public/saved_tab_group_tab.h"
#include "components/saved_tab_groups/public/types.h"
#include "components/saved_tab_groups/test_support/fake_tab_group_sync_service.h"
#include "components/search/ntp_features.h"
#include "components/send_tab_to_self/entry_point_display_reason.h"
#include "components/send_tab_to_self/fake_send_tab_to_self_model.h"
#include "components/send_tab_to_self/features.h"
#include "components/send_tab_to_self/metrics_util.h"
#include "components/send_tab_to_self/stub_send_tab_to_self_sync_service.h"
#include "components/sessions/core/session_id.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync/base/features.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/remote_device_info.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/user_education/common/tutorial/tutorial_description.h"
#include "components/vector_icons/vector_icons.h"
#include "components/zoom/zoom_controller.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/actions/actions.h"
#include "ui/base/accelerators/menu_label_accelerator_util.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "ui/base/dragdrop/drop_target_event.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom.h"
#include "ui/base/dragdrop/os_exchange_data.h"
#include "ui/base/ime/composition_text.h"
#include "ui/base/ime/input_method.h"
#include "ui/base/ime/text_input_client.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/compositor/layer_tree_owner.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/events/gesture_detection/gesture_configuration.h"
#include "ui/events/test/event_generator.h"
#include "ui/gfx/color_palette.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/range/range.h"
#include "ui/gfx/text_utils.h"
#include "ui/strings/grit/ax_strings.h"
#include "ui/strings/grit/ui_strings.h"
#include "ui/views/accessibility/ax_update_notifier.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/animation/ink_drop_host.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/button/menu_button.h"
#include "ui/views/controls/button/menu_button_controller.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/menu/menu_config.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/controls/menu/menu_item_view.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/menu/menu_scroll_view_container.h"
#include "ui/views/controls/menu/menu_separator.h"
#include "ui/views/controls/menu/submenu_view.h"
#include "ui/views/controls/separator.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/style/platform_style.h"
#include "ui/views/style/typography.h"
#include "ui/views/style/typography_provider.h"
#include "ui/views/test/ax_event_counter.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/menu_test_utils.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_observer.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_MAC)
#include "ui/views/controls/menu/menu_closure_animation_mac.h"
#include "ui/views/controls/menu/menu_cocoa_watcher_mac.h"
#endif

#if !BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#endif

namespace {

BASE_FEATURE(kTestNewBadgeFeature, base::FEATURE_DISABLED_BY_DEFAULT);

using ::testing::_;
using ::testing::Return;
// Adds `action` to `app_menu_root` just above the footer section, so the
// pinned footer stays the last row of the menu like it is in production.
actions::BaseAction* AddChildBeforeFooter(
    actions::ActionItem* app_menu_root,
    std::unique_ptr<actions::BaseAction> action) {
  const auto& children = app_menu_root->GetChildren().children();
  const auto footer = std::ranges::find_if(children, [](const auto& child) {
    return child->GetProperty(AppMenuActionItem::kDisplayTypeKey) ==
           AppMenuActionItem::DisplayType::kFooter;
  });
  return app_menu_root->AddChildAt(std::move(action),
                                   std::distance(children.begin(), footer));
}

class ActionAppMenuTest : public ActionAppMenuTestBase {
 public:
  ActionAppMenuTest() = default;
  ~ActionAppMenuTest() override = default;

  void SetUp() override {
    ActionAppMenuTestBase::SetUp();
    widget_ = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    button_ = widget_->SetContentsView(std::make_unique<views::MenuButton>(
        views::Button::PressedCallback(), u"Menu"));
  }

  void TearDown() override {
#if BUILDFLAG(IS_MAC)
    views::MenuCocoaWatcherMac::SetNotificationFilterForTesting(
        views::MacNotificationFilter::DontIgnoreNotifications);
#endif
    button_ = nullptr;
    widget_.reset();
    ActionAppMenuTestBase::TearDown();
  }

 protected:
  // Shows `widget_` so menus opened from it are visible. On Mac the menu host
  // stays hidden while its parent is, and MenuController treats events on a
  // hidden menu as outside it. Showing the widget makes it key, which would
  // cancel the menu on Mac, so window and app notifications are ignored.
  void ShowWidgetForPointerEvents() {
#if BUILDFLAG(IS_MAC)
    views::MenuCocoaWatcherMac::SetNotificationFilterForTesting(
        views::MacNotificationFilter::IgnoreAllNotifications);
#endif
    widget_->Show();
  }

  // The fixture's actions have plain text. Sets `action_id`'s text to the
  // string with mnemonic used in production, and returns its mnemonic.
  char16_t SetTextWithMnemonic(actions::ActionId action_id, int string_id) {
    actions::ActionItem* action = actions::ActionManager::Get().FindAction(
        action_id, browser_actions_->root_action_item());
    CHECK(action);
    const std::u16string text =
        chrome::GetCleanText(l10n_util::GetStringUTF16(string_id),
                             chrome::CleanTextOptions::kEllipses);
    action->SetText(text);
    return ui::GetMnemonic(text);
  }

  // Returns the block button at `index` of the open `menu` (0: New tab,
  // 1: New window, 2: Incognito or Isolated), or nullptr.
  static AppMenuBlockButton* GetBlockButton(ActionAppMenu& menu, size_t index) {
    views::MenuItemView* root = menu.root_menu_item_for_testing();
    if (!root) {
      return nullptr;
    }
    views::MenuItemView* block_item = root->GetSubmenu()->GetMenuItemAt(0);
    if (!block_item || block_item->children().size() != 1u) {
      return nullptr;
    }
    auto* block_view =
        views::AsViewClass<AppMenuBlockView>(block_item->children()[0]);
    if (!block_view || index >= block_view->children().size()) {
      return nullptr;
    }
    return views::AsViewClass<AppMenuBlockButton>(
        block_view->children()[index]);
  }

  // Returns the Settings footer button of the open `menu`, or nullptr.
  static AppMenuFooterButton* GetSettingsFooterButton(ActionAppMenu& menu) {
    views::MenuItemView* root = menu.root_menu_item_for_testing();
    if (!root) {
      return nullptr;
    }
    // The footer row is the last item in the submenu.
    views::SubmenuView* submenu = root->GetSubmenu();
    views::MenuItemView* footer_item =
        submenu->GetMenuItemAt(submenu->GetMenuItems().size() - 1);
    auto* footer_view =
        views::AsViewClass<AppMenuFooterView>(footer_item->children()[0]);
    if (!footer_view) {
      return nullptr;
    }
    views::View* container = footer_view->left_container_for_testing();
    if (!container || container->children().empty()) {
      return nullptr;
    }
    // Settings is the last button of the left container (after Exit, where
    // Exit is shown there).
    return views::AsViewClass<AppMenuFooterButton>(
        container->children().back());
  }

#if defined(USE_AURA)
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  // Returns the first button in the footer's right container (Help in branded
  // builds), or nullptr.
  static AppMenuFooterButton* GetRightFooterButton(ActionAppMenu& menu) {
    views::MenuItemView* root = menu.root_menu_item_for_testing();
    if (!root) {
      return nullptr;
    }
    views::SubmenuView* submenu = root->GetSubmenu();
    views::MenuItemView* footer_item =
        submenu->GetMenuItemAt(submenu->GetMenuItems().size() - 1);
    auto* footer_view =
        views::AsViewClass<AppMenuFooterView>(footer_item->children()[0]);
    if (!footer_view) {
      return nullptr;
    }
    views::View* container = footer_view->right_container_for_testing();
    if (!container || container->children().empty()) {
      return nullptr;
    }
    return views::AsViewClass<AppMenuFooterButton>(
        container->children().front());
  }
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)

  // Production menu rows have icons, while the test fixture's actions have no
  // images by default. Populates a 16x16 icon on every iconless action.
  static void SetDefaultActionIcons() {
    actions::ActionItemVector items;
    actions::ActionManager::Get().GetActions(items);
    for (actions::ActionItem* item : items) {
      if (item->GetImage().IsEmpty() &&
          item->GetActionId() != kActionZoomSubmenu) {
        item->SetImage(ui::ImageModel::FromVectorIcon(
            vector_icons::kSettingsIcon, ui::kColorIcon, 16));
      }
    }
  }

  // Representative points across `button` in `button`'s local coordinates:
  // center, top-left corner, upper-left quarter, icon center, label start, and
  // bottom-left corner.
  static std::vector<gfx::Point> FooterButtonTestPoints(
      const AppMenuFooterButton& button) {
    CHECK_GE(button.children().size(), 2u);
    const views::View* icon = button.children()[0];
    const views::View* label = button.children()[1];
    return {
        button.GetLocalBounds().CenterPoint(),
        gfx::Point(4, 4),
        gfx::Point(button.width() / 4, 4),
        icon->bounds().CenterPoint(),
        gfx::Point(label->bounds().x() + 2, button.height() / 2),
        gfx::Point(4, button.height() - 4),
    };
  }
#endif  // defined(USE_AURA)

  // Returns the text that `button`'s label shows.
  static std::u16string GetLabelText(const views::View& button) {
    for (const views::View* child : button.children()) {
      if (const auto* label = views::AsViewClass<views::Label>(child)) {
        return std::u16string(label->GetText());
      }
    }
    return std::u16string();
  }

  // Returns how `button`'s label shows its mnemonic.
  static views::Label::MnemonicMode GetLabelMnemonicMode(
      const views::View& button) {
    for (const views::View* child : button.children()) {
      if (const auto* label = views::AsViewClass<views::Label>(child)) {
        return label->GetMnemonicMode();
      }
    }
    return views::Label::MnemonicMode::kNone;
  }

  // Returns `button`'s accessible key shortcuts, or an empty string.
  static std::string GetKeyShortcuts(views::View& button) {
    ui::AXNodeData data;
    button.GetViewAccessibility().GetAccessibleNodeData(&data);
    return data.GetStringAttribute(ax::mojom::StringAttribute::kKeyShortcuts);
  }

  static views::Separator* GetSeparator(AppMenuSearchBarView* search_bar) {
    return views::AsViewClass<views::Separator>(search_bar->GetViewByElementId(
        AppMenuSearchBarView::kSeparatorElementId));
  }

  // Sends a finger tap at `point` in `view` through `view`'s menu widget, so
  // child views get the tap first and the MenuController only sees it if no
  // view handles it. Call ShowWidgetForPointerEvents() before opening the menu.
  static void TapAt(views::View* view, const gfx::Point& point) {
    views::Widget* widget = view->GetWidget();
    CHECK(widget->IsVisible());
    const gfx::Point location =
        views::View::ConvertPointToTarget(view, widget->GetRootView(), point);
    ui::GestureEvent tap_down(
        location.x(), location.y(), 0, ui::EventTimeForNow(),
        ui::GestureEventDetails(ui::EventType::kGestureTapDown));
    widget->OnGestureEvent(&tap_down);
    ui::GestureEvent tap(location.x(), location.y(), 0, ui::EventTimeForNow(),
                         ui::GestureEventDetails(ui::EventType::kGestureTap));
    widget->OnGestureEvent(&tap);
  }

  // Mouse twin of TapAt().
  static void ClickAt(views::View* view, const gfx::Point& point) {
    views::Widget* widget = view->GetWidget();
    CHECK(widget->IsVisible());
    const gfx::Point location =
        views::View::ConvertPointToTarget(view, widget->GetRootView(), point);
    ui::MouseEvent press(ui::EventType::kMousePressed, location, location,
                         ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                         ui::EF_LEFT_MOUSE_BUTTON);
    widget->OnMouseEvent(&press);
    ui::MouseEvent release(ui::EventType::kMouseReleased, location, location,
                           ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                           ui::EF_LEFT_MOUSE_BUTTON);
    widget->OnMouseEvent(&release);
  }

  std::unique_ptr<views::Widget> widget_;
  raw_ptr<views::MenuButton> button_ = nullptr;
};

TEST_F(ActionAppMenuTest, RunAndCloseMenu) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;

  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  EXPECT_FALSE(menu.IsShowing());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
  EXPECT_FALSE(menu.IsShowing());
}

// On Windows, opening the menu from the keyboard selects the first item.
// This verifies that, in that case, RunMenu() forwards the keyboard run flags.
TEST_F(ActionAppMenuTest, KeyboardOpenSelectsFirstItemWhereSupported) {
  ActionAppMenu menu(&mock_window_interface_, base::DoNothing());
  menu.RunMenu(button_->button_controller(),
               views::MenuRunner::SHOULD_SHOW_MNEMONICS |
                   views::MenuRunner::INVOKED_FROM_KEYBOARD);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);
  views::MenuController* controller = root->GetMenuController();
  ASSERT_TRUE(controller);
  views::MenuItemView* selected = controller->GetSelectedMenuItem();
  ASSERT_TRUE(selected);
  if (views::PlatformStyle::kAutoSelectFirstMenuItemFromKeyboard) {
    // A top-level item is selected, not just the root.
    EXPECT_EQ(selected->GetParentMenuItem(), root);
  } else {
    EXPECT_EQ(selected, root);
  }
}

// Opening the menu with the mouse doesn't select any item.
TEST_F(ActionAppMenuTest, MouseOpenDoesNotSelectItem) {
  ActionAppMenu menu(&mock_window_interface_, base::DoNothing());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);
  views::MenuController* controller = root->GetMenuController();
  ASSERT_TRUE(controller);
  EXPECT_EQ(controller->GetSelectedMenuItem(), root);
}

TEST_F(ActionAppMenuTest, PopulatesSectionCardsWithStyling) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;

  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  // Check if the menu contains section menu items.
#if !BUILDFLAG(IS_CHROMEOS)
  views::MenuItemView* profile_item =
      root->GetMenuItemByID(kActionProfileSubmenu);
  ASSERT_TRUE(profile_item);
#endif

  views::MenuItemView* password_item =
      root->GetMenuItemByID(kActionPasswordsAndAutofillSubmenu);
  ASSERT_TRUE(password_item);

  views::MenuItemView* print_item = root->GetMenuItemByID(kActionPrint);
  ASSERT_TRUE(print_item);

  views::MenuItemView* downloads_item =
      root->GetMenuItemByID(kActionShowDownloadsPage);
  ASSERT_TRUE(downloads_item);

  views::MenuItemView* clear_browsing_item =
      root->GetMenuItemByID(kActionClearBrowsingData);
  ASSERT_TRUE(clear_browsing_item);

  views::MenuItemView* zoom_item = root->GetMenuItemByID(kActionZoomSubmenu);
  ASSERT_TRUE(zoom_item);

  // Check if the styling is applied to the menu items.
#if !BUILDFLAG(IS_CHROMEOS)
  ASSERT_TRUE(profile_item->GetMenuItemBackground().has_value());
#endif
  ASSERT_TRUE(password_item->GetMenuItemBackground().has_value());
  ASSERT_TRUE(print_item->GetMenuItemBackground().has_value());
  ASSERT_TRUE(downloads_item->GetMenuItemBackground().has_value());
  ASSERT_TRUE(clear_browsing_item->GetMenuItemBackground().has_value());
  ASSERT_TRUE(zoom_item->GetMenuItemBackground().has_value());

  // Check horizontal margins on card backgrounds match container margin.
  const int container_margin = ChromeLayoutProvider::Get()->GetDistanceMetric(
      DISTANCE_ACTION_APP_MENU_CONTAINER_MARGIN);
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_EQ(profile_item->GetMenuItemBackground()->horizontal_margin,
            container_margin);
#endif
  EXPECT_EQ(password_item->GetMenuItemBackground()->horizontal_margin,
            container_margin);
  EXPECT_EQ(print_item->GetMenuItemBackground()->horizontal_margin,
            container_margin);
  EXPECT_EQ(downloads_item->GetMenuItemBackground()->horizontal_margin,
            container_margin);
  EXPECT_EQ(clear_browsing_item->GetMenuItemBackground()->horizontal_margin,
            container_margin);
  EXPECT_EQ(zoom_item->GetMenuItemBackground()->horizontal_margin,
            container_margin);

  // Check corner radiuses for section cards (first item has top radius, last
  // has bottom radius, middle items have neither, except profile bottom and
  // passwords and autofill top which have 2px radius adjacent to divider).
#if BUILDFLAG(IS_CHROMEOS)
  EXPECT_EQ(password_item->GetMenuItemBackground()->top_radius, 12);
  EXPECT_EQ(password_item->GetMenuItemBackground()->bottom_radius, 0);
#else
  EXPECT_EQ(profile_item->GetMenuItemBackground()->top_radius, 12);
  EXPECT_EQ(profile_item->GetMenuItemBackground()->bottom_radius, 2);
  EXPECT_EQ(password_item->GetMenuItemBackground()->top_radius, 2);
  EXPECT_EQ(password_item->GetMenuItemBackground()->bottom_radius, 0);
#endif
  EXPECT_EQ(downloads_item->GetMenuItemBackground()->top_radius, 0);
  EXPECT_EQ(downloads_item->GetMenuItemBackground()->bottom_radius, 0);
  EXPECT_EQ(clear_browsing_item->GetMenuItemBackground()->top_radius, 0);
  EXPECT_EQ(clear_browsing_item->GetMenuItemBackground()->bottom_radius, 12);

  // Check vertical padding on multi-row cards: above the first standard-height
  // row and below the last row. Expanded and middle rows get none.
  views::MenuItemView* more_tools_item =
      root->GetMenuItemByID(kActionDeveloperSubmenu);
  ASSERT_TRUE(more_tools_item);
  ASSERT_TRUE(more_tools_item->GetMenuItemBackground().has_value());
  const int card_padding = ChromeLayoutProvider::Get()->GetDistanceMetric(
      DISTANCE_ACTION_APP_MENU_CONTAINER_VERTICAL_PADDING);
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_EQ(profile_item->GetMenuItemBackground()->top_padding, 0);
  EXPECT_EQ(profile_item->GetMenuItemBackground()->bottom_padding, 0);
#endif
  EXPECT_EQ(password_item->GetMenuItemBackground()->top_padding, card_padding);
  EXPECT_EQ(password_item->GetMenuItemBackground()->bottom_padding, 0);
  EXPECT_EQ(downloads_item->GetMenuItemBackground()->top_padding, 0);
  EXPECT_EQ(downloads_item->GetMenuItemBackground()->bottom_padding, 0);
  EXPECT_EQ(clear_browsing_item->GetMenuItemBackground()->top_padding, 0);
  EXPECT_EQ(clear_browsing_item->GetMenuItemBackground()->bottom_padding,
            card_padding);
  EXPECT_EQ(zoom_item->GetMenuItemBackground()->top_padding, 0);
  EXPECT_EQ(zoom_item->GetMenuItemBackground()->bottom_padding, 0);
  EXPECT_EQ(print_item->GetMenuItemBackground()->top_padding, card_padding);
  EXPECT_EQ(print_item->GetMenuItemBackground()->bottom_padding, 0);
  EXPECT_EQ(more_tools_item->GetMenuItemBackground()->top_padding, 0);
  EXPECT_EQ(more_tools_item->GetMenuItemBackground()->bottom_padding,
            card_padding);

  // Extra-large items (Profile item, 44dp row height, 24dp icon):
  // (44 - 24) / 2 = 10dp.
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_EQ(profile_item->GetTopMargin(), 10);
#endif
  // Standard items (30dp row height): (30 - 16) / 2 = 7dp.
  EXPECT_EQ(password_item->GetTopMargin(), 7);
  EXPECT_EQ(print_item->GetTopMargin(), 7);
  EXPECT_EQ(downloads_item->GetTopMargin(), 7);
  EXPECT_EQ(clear_browsing_item->GetTopMargin(), 7);

  // Large items (Zoom item, 40dp row height): (40 - 16) / 2 = 12dp.
  EXPECT_EQ(zoom_item->GetTopMargin(), 12);

  // Check hover selection color matching subtle state.
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_EQ(profile_item->GetSelectedColorId(),
            ui::kColorAppMenuRowBackgroundHovered);
  EXPECT_EQ(menu.GetLabelFontList(profile_item->GetCommand()),
            &views::TypographyProvider::Get().GetFont(
                views::style::CONTEXT_MENU, views::style::STYLE_BODY_3_MEDIUM));
  const int expected_avatar_size =
      GetLayoutConstant(LayoutConstant::kAppMenuProfileRowAvatarIconSize);
  EXPECT_EQ(profile_item->GetIcon().Size(),
            gfx::Size(expected_avatar_size, expected_avatar_size));

  EXPECT_TRUE(std::ranges::any_of(profile_item->children(),
                                  &views::IsViewClass<AppMenuChipView>));

  views::SubmenuView* root_submenu = root->GetSubmenu();
  ASSERT_NE(root_submenu, nullptr);
  auto profile_it = std::ranges::find(root_submenu->children(), profile_item);
  ASSERT_NE(profile_it, root_submenu->children().end());
  ASSERT_NE(std::next(profile_it), root_submenu->children().end());
  views::MenuSeparator* item_separator =
      views::AsViewClass<views::MenuSeparator>(*std::next(profile_it));
  ASSERT_NE(item_separator, nullptr);
  EXPECT_EQ(item_separator->GetType(),
            ui::MenuSeparatorType::MENU_ITEM_SEPARATOR);
  EXPECT_EQ(item_separator->GetColorId(), ui::kColorMenuBackground);
#endif
  EXPECT_EQ(password_item->GetSelectedColorId(),
            ui::kColorAppMenuRowBackgroundHovered);
  EXPECT_EQ(print_item->GetSelectedColorId(),
            ui::kColorAppMenuRowBackgroundHovered);
  EXPECT_EQ(zoom_item->GetSelectedColorId(),
            ui::kColorAppMenuRowBackgroundHovered);

  const ui::ColorProvider* color_provider =
      root->GetSubmenu()->GetColorProvider();
  ASSERT_NE(color_provider, nullptr);
  EXPECT_EQ(menu.GetLabelColor(password_item->GetCommand()),
            color_provider->GetColor(kColorAppMenuYourChromeForeground));
  EXPECT_EQ(menu.GetLabelColor(print_item->GetCommand()),
            color_provider->GetColor(kColorAppMenuToolsAndActionsForeground));

  actions::ActionItem* password_action =
      actions::ActionManager::Get().FindAction(
          kActionPasswordsAndAutofillSubmenu,
          browser_actions_->root_action_item());
  ASSERT_NE(password_action, nullptr);
  password_action->SetImage(
      ui::ImageModel::FromVectorIcon(kRocketLaunchIcon, ui::kColorIcon));
  ASSERT_TRUE(password_item->GetIcon().IsVectorIcon());
  EXPECT_EQ(password_item->GetIcon().GetVectorIcon().color(),
            ui::ColorVariant(kColorAppMenuYourChromeForeground));

  actions::ActionItem* print_action = actions::ActionManager::Get().FindAction(
      kActionPrint, browser_actions_->root_action_item());
  ASSERT_NE(print_action, nullptr);
  print_action->SetImage(
      ui::ImageModel::FromVectorIcon(kRocketLaunchIcon, ui::kColorIcon));
  ASSERT_TRUE(print_item->GetIcon().IsVectorIcon());
  EXPECT_EQ(print_item->GetIcon().GetVectorIcon().color(),
            ui::ColorVariant(kColorAppMenuToolsAndActionsForeground));

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, ClampsNegativeVerticalPaddingForOversizedIcon) {
  const int compact_height = ChromeLayoutProvider::Get()->GetDistanceMetric(
      DISTANCE_ACTION_APP_MENU_FULL_ITEM_HEIGHT);
  const int oversized_icon_size = compact_height + 2;

  actions::ActionItem* print_action = actions::ActionManager::Get().FindAction(
      kActionPrint, browser_actions_->root_action_item());
  ASSERT_NE(print_action, nullptr);
  SkBitmap bitmap;
  bitmap.allocN32Pixels(oversized_icon_size, oversized_icon_size);
  bitmap.eraseColor(SK_ColorBLUE);
  print_action->SetImage(ui::ImageModel::FromImageSkia(
      gfx::ImageSkia::CreateFrom1xBitmap(bitmap)));

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_NE(root, nullptr);
  views::MenuItemView* print_item = root->GetMenuItemByID(kActionPrint);
  ASSERT_NE(print_item, nullptr);

  EXPECT_EQ(print_item->GetIconPreferredSize().height(), oversized_icon_size);
  EXPECT_EQ(print_item->GetTopMargin(), 0);
  EXPECT_EQ(print_item->GetBottomMargin(), 0);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, PopulatesRecentTabsSubmenu) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;

  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* recent_tabs_item =
      root->GetMenuItemByID(kActionRecentTabsSubmenu);
  ASSERT_TRUE(recent_tabs_item);
  EXPECT_TRUE(recent_tabs_item->HasSubmenu());

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, PassesClickDisposition) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* print_item = root->GetMenuItemByID(kActionPrint);
  ASSERT_TRUE(print_item);

  EXPECT_CALL(mock_action_invoked_, Call(kActionPrint, testing::_, testing::_))
      .WillOnce([](actions::ActionId, actions::ActionItem*,
                   actions::ActionInvocationContext context) {
        EXPECT_EQ(context.GetProperty(chrome::kDispositionKey),
                  ui::mojom::WindowOpenDisposition::kCurrentTab);
      });
  menu.ExecuteCommand(print_item->GetCommand(), ui::EF_NONE);

  EXPECT_CALL(mock_action_invoked_, Call(kActionPrint, testing::_, testing::_))
      .WillOnce([](actions::ActionId, actions::ActionItem*,
                   actions::ActionInvocationContext context) {
        EXPECT_EQ(context.GetProperty(chrome::kDispositionKey),
                  ui::mojom::WindowOpenDisposition::kNewBackgroundTab);
      });
  menu.ExecuteCommand(print_item->GetCommand(), ui::EF_MIDDLE_MOUSE_BUTTON);

  EXPECT_CALL(mock_action_invoked_, Call(kActionPrint, testing::_, testing::_))
      .WillOnce([](actions::ActionId, actions::ActionItem*,
                   actions::ActionInvocationContext context) {
        EXPECT_EQ(context.GetProperty(chrome::kDispositionKey),
                  ui::mojom::WindowOpenDisposition::kNewWindow);
      });
  menu.ExecuteCommand(print_item->GetCommand(), ui::EF_SHIFT_DOWN);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, PopulatesBookmarksSubmenu) {
  BookmarkModelFactory::GetInstance()->SetTestingFactory(
      profile_.get(), BookmarkModelFactory::GetDefaultFactory());
  BookmarkMergedSurfaceServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), BookmarkMergedSurfaceServiceFactory::GetDefaultFactory());

  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile_.get());
  ASSERT_TRUE(bookmark_model);
  bookmark_model->LoadEmptyForTest();

  BookmarkMergedSurfaceService* bookmark_service =
      BookmarkMergedSurfaceServiceFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(bookmark_service);
  bookmark_service->LoadForTesting({});

  const bookmarks::BookmarkNode* bar_node = bookmark_model->bookmark_bar_node();
  bookmark_model->AddURL(bar_node, 0, u"Google",
                         GURL("https://www.google.com"));
  const bookmarks::BookmarkNode* folder =
      bookmark_model->AddFolder(bar_node, 1, u"Test Folder");
  bookmark_model->AddURL(folder, 0, u"Child Bookmark",
                         GURL("https://example.com"));
  bookmark_model->AddFolder(bar_node, 2, u"Empty Folder");

  const bookmarks::BookmarkNode* other_node = bookmark_model->other_node();
  bookmark_model->AddURL(other_node, 0, u"Other Bookmark",
                         GURL("https://other.com"));

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* bookmarks_item =
      root->GetMenuItemByID(kActionBookmarksSubmenu);
  ASSERT_TRUE(bookmarks_item);
  EXPECT_TRUE(bookmarks_item->HasSubmenu());

  // Trigger lazy loading of the dynamic bookmarks submenu.
  menu.WillShowMenu(bookmarks_item);

  // Verify static items like Bookmark This Tab and Bookmark Manager exist.
  EXPECT_NE(root->GetMenuItemByID(kActionBookmarkThisTab), nullptr);
  EXPECT_NE(root->GetMenuItemByID(kActionBookmarkAllTabs), nullptr);
  EXPECT_NE(root->GetMenuItemByID(kActionShowBookmarkManager), nullptr);

  // Verify dynamic bookmark items under the bookmarks submenu.
  views::SubmenuView* bookmarks_submenu = bookmarks_item->GetSubmenu();
  ASSERT_TRUE(bookmarks_submenu);

  views::MenuItemView* google_item = nullptr;
  views::MenuItemView* folder_item = nullptr;
  views::MenuItemView* empty_folder_item = nullptr;
  views::MenuItemView* other_folder_item = nullptr;
  for (views::MenuItemView* item : bookmarks_submenu->GetMenuItems()) {
    if (item->title() == u"Google") {
      google_item = item;
    } else if (item->title() == u"Test Folder") {
      folder_item = item;
    } else if (item->title() == u"Empty Folder") {
      empty_folder_item = item;
    } else if (item->title() == bookmark_model->other_node()->GetTitle()) {
      other_folder_item = item;
    }
  }

  // Top-level URL bookmark in bookmark bar.
  ASSERT_NE(google_item, nullptr);
  EXPECT_FALSE(google_item->HasSubmenu());

  // Folder containing a child bookmark.
  ASSERT_NE(folder_item, nullptr);
  EXPECT_TRUE(folder_item->HasSubmenu());
  views::MenuItemView* child_item = nullptr;
  for (views::MenuItemView* item : folder_item->GetSubmenu()->GetMenuItems()) {
    if (item->title() == u"Child Bookmark") {
      child_item = item;
      break;
    }
  }
  ASSERT_NE(child_item, nullptr);

  // Empty folder is a submenu that populates a kEmpty MenuItemView when its
  // empty menu state is updated.
  ASSERT_NE(empty_folder_item, nullptr);
  EXPECT_TRUE(empty_folder_item->HasSubmenu());
  EXPECT_TRUE(empty_folder_item->GetSubmenu()->GetMenuItems().empty());
  empty_folder_item->ChildrenChanged();
  ASSERT_EQ(empty_folder_item->GetSubmenu()->children().size(), 1u);
  auto* empty_item = views::AsViewClass<views::MenuItemView>(
      empty_folder_item->GetSubmenu()->children().front());
  ASSERT_NE(empty_item, nullptr);
  EXPECT_EQ(empty_item->GetType(), views::MenuItemView::Type::kEmpty);
  EXPECT_EQ(empty_item->title(),
            l10n_util::GetStringUTF16(IDS_APP_MENU_EMPTY_SUBMENU));
  EXPECT_FALSE(empty_item->GetEnabled());

  // Other bookmarks folder containing child bookmark.
  ASSERT_NE(other_folder_item, nullptr);
  EXPECT_TRUE(other_folder_item->HasSubmenu());
  views::MenuItemView* other_child_item = nullptr;
  for (views::MenuItemView* item :
       other_folder_item->GetSubmenu()->GetMenuItems()) {
    if (item->title() == u"Other Bookmark") {
      other_child_item = item;
      break;
    }
  }
  ASSERT_NE(other_child_item, nullptr);

  // Verify click disposition and launch metrics for bookmarks.
  class TestBookmarkNavigationWrapper
      : public bookmarks::BookmarkNavigationWrapper {
   public:
    base::WeakPtr<content::NavigationHandle> NavigateTo(
        NavigateParams* params) override {
      last_url = params->url;
      last_disposition = params->disposition;
      return nullptr;
    }
    GURL last_url;
    ui::mojom::WindowOpenDisposition last_disposition =
        ui::mojom::WindowOpenDisposition::kUnknown;
  } nav_wrapper;
  bookmarks::BookmarkNavigationWrapper::SetInstanceForTesting(&nav_wrapper);

  base::HistogramTester histogram_tester;
  menu.ExecuteCommand(google_item->GetCommand(), ui::EF_NONE);
  EXPECT_EQ(nav_wrapper.last_url, GURL("https://www.google.com"));
  EXPECT_EQ(nav_wrapper.last_disposition,
            ui::mojom::WindowOpenDisposition::kCurrentTab);
  histogram_tester.ExpectUniqueSample("Bookmarks.LaunchLocation",
                                      BookmarkLaunchLocation::kAppMenu, 1);
  histogram_tester.ExpectTotalCount("Bookmarks.UsageCountPerProfileType", 1);

  menu.ExecuteCommand(google_item->GetCommand(), ui::EF_MIDDLE_MOUSE_BUTTON);
  EXPECT_EQ(nav_wrapper.last_url, GURL("https://www.google.com"));
  EXPECT_EQ(nav_wrapper.last_disposition,
            ui::mojom::WindowOpenDisposition::kNewBackgroundTab);

  menu.ExecuteCommand(google_item->GetCommand(), ui::EF_SHIFT_DOWN);
  EXPECT_EQ(nav_wrapper.last_url, GURL("https://www.google.com"));
  EXPECT_EQ(nav_wrapper.last_disposition,
            ui::mojom::WindowOpenDisposition::kNewWindow);

  bookmarks::BookmarkNavigationWrapper::SetInstanceForTesting(nullptr);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

// Regression test for a UI hang: if the bookmark service finishes loading while
// the app menu is open, BookmarksDynamicMenu rebuilds its actions from within
// the service's Loaded notification. It used to reset and re-add its service
// observation while doing so, and since base::ObserverList notifies observers
// added during a notification, this re-entered BuildBookmarksActions()
// indefinitely. With the bug this test never completes.
TEST_F(ActionAppMenuTest, BookmarksLoadedWhileMenuOpenDoesNotLoop) {
  BookmarkModelFactory::GetInstance()->SetTestingFactory(
      profile_.get(), BookmarkModelFactory::GetDefaultFactory());
  BookmarkMergedSurfaceServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), BookmarkMergedSurfaceServiceFactory::GetDefaultFactory());

  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile_.get());
  ASSERT_TRUE(bookmark_model);
  bookmark_model->LoadEmptyForTest();
  bookmark_model->AddURL(bookmark_model->bookmark_bar_node(), 0, u"Google",
                         GURL("https://www.google.com"));

  // The merged surface service has not finished loading yet.
  BookmarkMergedSurfaceService* bookmark_service =
      BookmarkMergedSurfaceServiceFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(bookmark_service);
  ASSERT_FALSE(bookmark_service->loaded());

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  // Finish loading while the menu is open. This notifies
  // BookmarkMergedSurfaceServiceLoaded() on the dynamic menu.
  bookmark_service->LoadForTesting({});
  ASSERT_TRUE(bookmark_service->loaded());

  views::MenuItemView* bookmarks_item =
      menu.root_menu_item_for_testing()->GetMenuItemByID(
          kActionBookmarksSubmenu);
  ASSERT_TRUE(bookmarks_item);
  menu.WillShowMenu(bookmarks_item);

  bool found = false;
  for (views::MenuItemView* item :
       bookmarks_item->GetSubmenu()->GetMenuItems()) {
    found |= item->title() == u"Google";
  }
  EXPECT_TRUE(found);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, PopulatesBookmarksSubmenuWithManagedFolder) {
  BookmarkModelFactory::GetInstance()->SetTestingFactory(
      profile_.get(), BookmarkModelFactory::GetDefaultFactory());
  ManagedBookmarkServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), ManagedBookmarkServiceFactory::GetDefaultFactory());
  BookmarkMergedSurfaceServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), BookmarkMergedSurfaceServiceFactory::GetDefaultFactory());

  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile_.get());
  ASSERT_TRUE(bookmark_model);
  bookmark_model->LoadEmptyForTest();

  BookmarkMergedSurfaceService* bookmark_service =
      BookmarkMergedSurfaceServiceFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(bookmark_service);
  bookmark_service->LoadForTesting({});

  base::DictValue dict;
  dict.Set("name", "Managed Link");
  dict.Set("url", "https://managed.example.com");
  base::ListValue list;
  list.Append(std::move(dict));
  profile_->GetPrefs()->Set(bookmarks::prefs::kManagedBookmarks,
                            base::Value(std::move(list)));

  BookmarkParentFolder managed_folder = BookmarkParentFolder::ManagedFolder();
  ASSERT_GT(bookmark_service->GetChildrenCount(managed_folder), 0u);
  std::vector<const bookmarks::BookmarkNode*> managed_nodes =
      bookmark_service->GetUnderlyingNodes(managed_folder);
  ASSERT_FALSE(managed_nodes.empty());
  const std::u16string managed_title = managed_nodes[0]->GetTitle();

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* bookmarks_item =
      root->GetMenuItemByID(kActionBookmarksSubmenu);
  ASSERT_TRUE(bookmarks_item);
  EXPECT_TRUE(bookmarks_item->HasSubmenu());

  // Trigger lazy loading of the dynamic bookmarks submenu.
  menu.WillShowMenu(bookmarks_item);

  views::SubmenuView* bookmarks_submenu = bookmarks_item->GetSubmenu();
  ASSERT_TRUE(bookmarks_submenu);

  views::MenuItemView* managed_item = nullptr;
  for (views::MenuItemView* item : bookmarks_submenu->GetMenuItems()) {
    if (item->title() == managed_title) {
      managed_item = item;
      break;
    }
  }

  ASSERT_NE(managed_item, nullptr);
  EXPECT_TRUE(managed_item->HasSubmenu());
  views::MenuItemView* managed_child_item = nullptr;
  for (views::MenuItemView* item : managed_item->GetSubmenu()->GetMenuItems()) {
    if (item->title() == u"Managed Link") {
      managed_child_item = item;
      break;
    }
  }
  ASSERT_NE(managed_child_item, nullptr);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, BookmarkBarSubmenuCheckItems) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      ntp_features::kNtpSimplificationBookmarkBar);

  actions::ActionItem* always_show_action =
      actions::ActionManager::Get().FindAction(
          kActionBookmarkBarSubmenuAlwaysShow,
          browser_actions_->root_action_item());
  ASSERT_NE(always_show_action, nullptr);
  always_show_action->SetChecked(true);

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* bookmarks_item =
      root->GetMenuItemByID(kActionBookmarksSubmenu);
  ASSERT_TRUE(bookmarks_item);
  EXPECT_TRUE(bookmarks_item->HasSubmenu());

  // Trigger lazy loading of the dynamic bookmarks submenu.
  menu.WillShowMenu(bookmarks_item);

  views::MenuItemView* always_hide =
      root->GetMenuItemByID(kActionBookmarkBarSubmenuAlwaysHide);
  ASSERT_NE(always_hide, nullptr);
  EXPECT_EQ(always_hide->GetType(), views::MenuItemView::Type::kCheckbox);
  EXPECT_FALSE(menu.IsItemChecked(kActionBookmarkBarSubmenuAlwaysHide));

  views::MenuItemView* always_show =
      root->GetMenuItemByID(kActionBookmarkBarSubmenuAlwaysShow);
  ASSERT_NE(always_show, nullptr);
  EXPECT_EQ(always_show->GetType(), views::MenuItemView::Type::kCheckbox);
  EXPECT_TRUE(menu.IsItemChecked(kActionBookmarkBarSubmenuAlwaysShow));

  views::MenuItemView* only_on_ntp =
      root->GetMenuItemByID(kActionBookmarkBarSubmenuOnlyOnNtp);
  ASSERT_NE(only_on_ntp, nullptr);
  EXPECT_EQ(only_on_ntp->GetType(), views::MenuItemView::Type::kCheckbox);
  EXPECT_FALSE(menu.IsItemChecked(kActionBookmarkBarSubmenuOnlyOnNtp));

  // Dynamically update checked state and verify:
  always_show_action->SetChecked(false);
  EXPECT_FALSE(menu.IsItemChecked(kActionBookmarkBarSubmenuAlwaysShow));

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, PopulatesTabGroupsSubmenu) {
  FaviconServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), base::BindRepeating([](content::BrowserContext* context)
                                              -> std::unique_ptr<KeyedService> {
        return std::make_unique<
            testing::NiceMock<favicon::MockFaviconService>>();
      }));

  auto* sync_service = static_cast<tab_groups::FakeTabGroupSyncService*>(
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile_.get()));
  ASSERT_TRUE(sync_service);

  base::Uuid group_guid = base::Uuid::GenerateRandomV4();
  tab_groups::SavedTabGroupTab tab1(GURL("https://example.com/1"),
                                    u"Test Tab 1", group_guid,
                                    /*position=*/0);
  tab_groups::SavedTabGroupTab tab2(GURL("https://example.com/2"),
                                    u"Test Tab 2", group_guid,
                                    /*position=*/1);
  tab_groups::SavedTabGroup group(
      u"My Test Tab Group", tab_groups::TabGroupColorId::kBlue, {tab1, tab2},
      /*position=*/std::nullopt, group_guid);
  sync_service->AddGroup(std::move(group));

  base::test::ScopedFeatureList feature_list(features::kTabCopyLinks);

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* tab_groups_item =
      root->GetMenuItemByID(kActionSavedTabGroupsSubmenu);
  ASSERT_TRUE(tab_groups_item);
  EXPECT_TRUE(tab_groups_item->HasSubmenu());

  // Trigger lazy loading of the dynamic tab groups submenu.
  menu.WillShowMenu(tab_groups_item);

  // Verify the static action item for creating a new group exists.
  views::MenuItemView* new_group_item =
      root->GetMenuItemByID(kActionCreateNewTabGroup);
  ASSERT_TRUE(new_group_item);

  // Find the dynamically populated tab group item by title.
  views::SubmenuView* tab_groups_submenu = tab_groups_item->GetSubmenu();
  ASSERT_TRUE(tab_groups_submenu);

  views::MenuItemView* group_item = nullptr;
  for (views::MenuItemView* item : tab_groups_submenu->GetMenuItems()) {
    if (item->title() == u"My Test Tab Group") {
      group_item = item;
    }
  }
  ASSERT_NE(group_item, nullptr);
  EXPECT_TRUE(group_item->HasSubmenu());
  EXPECT_TRUE(group_item->GetMinorIcon().IsEmpty());

  // Verify group commands inside the group submenu.
  views::SubmenuView* group_submenu = group_item->GetSubmenu();
  ASSERT_TRUE(group_submenu);

  EXPECT_NE(root->GetMenuItemByID(kActionTabGroupOpenInBrowser), nullptr);
  EXPECT_NE(root->GetMenuItemByID(kActionTabGroupOpenInNewWindow), nullptr);
  EXPECT_NE(root->GetMenuItemByID(kActionTabGroupCopyLinks), nullptr);
  EXPECT_NE(root->GetMenuItemByID(kActionTabGroupPin), nullptr);
  EXPECT_NE(root->GetMenuItemByID(kActionTabGroupDelete), nullptr);

  // Verify the saved tabs under the group item.
  views::MenuItemView* tab1_item = nullptr;
  views::MenuItemView* tab2_item = nullptr;
  for (views::MenuItemView* item : group_submenu->GetMenuItems()) {
    if (item->title() == u"Test Tab 1") {
      tab1_item = item;
    } else if (item->title() == u"Test Tab 2") {
      tab2_item = item;
    }
  }
  ASSERT_NE(tab1_item, nullptr);
  ASSERT_NE(tab2_item, nullptr);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, RecentTabsMinorIcon) {
  RecentTabsDynamicMenu dynamic_menu(&mock_window_interface_,
                                     &mock_drag_and_drop_host_);
  auto parent = actions::ActionItem::Builder().Build();

  RecentTabItem tab_with_group(RecentTabItem::Type::kTab, u"Grouped Tab");
  tab_with_group.set_minor_icon(ui::ImageModel::FromVectorIcon(
      kCircleFilledIcon, ui::kColorMenuIcon, 12));

  RecentTabItem tab_without_group(RecentTabItem::Type::kTab, u"Regular Tab");

  dynamic_menu.CreateRecentTabsActionForTesting(
      parent.get(), {tab_with_group, tab_without_group});

  ASSERT_EQ(parent->GetChildren().children().size(), 2u);

  actions::ActionItem* grouped_action =
      parent->GetChildren().children()[0]->GetActionItem();
  ASSERT_TRUE(grouped_action);
  EXPECT_NE(grouped_action->GetProperty(AppMenuActionItem::kMinorIconKey),
            nullptr);

  actions::ActionItem* regular_action =
      parent->GetChildren().children()[1]->GetActionItem();
  ASSERT_TRUE(regular_action);
  EXPECT_EQ(regular_action->GetProperty(AppMenuActionItem::kMinorIconKey),
            nullptr);
}

TEST_F(ActionAppMenuTest, PopulatesStaticSubmenus) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;

  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  // Passwords and autofill submenu.
  views::MenuItemView* password_item =
      root->GetMenuItemByID(kActionPasswordsAndAutofillSubmenu);
  ASSERT_TRUE(password_item);
  EXPECT_TRUE(password_item->HasSubmenu());
  EXPECT_NE(root->GetMenuItemByID(kActionShowPasswordManager), nullptr);
  EXPECT_NE(root->GetMenuItemByID(kActionShowPaymentMethods), nullptr);

  // Extensions submenu.
  views::MenuItemView* extensions_item =
      root->GetMenuItemByID(kActionExtensionsSubmenu);
  ASSERT_TRUE(extensions_item);
  EXPECT_TRUE(extensions_item->HasSubmenu());
  EXPECT_NE(root->GetMenuItemByID(kActionExtensionsSubmenuManageExtensions),
            nullptr);
  EXPECT_NE(root->GetMenuItemByID(kActionExtensionsSubmenuVisitChromeWebStore),
            nullptr);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, InflatesTopBlockRowButtons) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;

  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  // The top MenuItemView in the submenu corresponds to the block container row.
  views::MenuItemView* block_item = root->GetSubmenu()->GetMenuItemAt(0);
  ASSERT_NE(block_item, nullptr);

  // Check that the container contains child block buttons.
  ASSERT_EQ(block_item->children().size(), 1u);
  auto* block_section_view =
      views::AsViewClass<AppMenuBlockView>(block_item->children()[0]);
  ASSERT_TRUE(block_section_view);
  ASSERT_EQ(block_section_view->children().size(), 3u);

  // Verify short title is applied for incognito button in general mode.
  auto* incognito_button =
      views::AsViewClass<AppMenuBlockButton>(block_section_view->children()[2]);
  ASSERT_TRUE(incognito_button);
  views::Label* incognito_label = nullptr;
  for (views::View* child : incognito_button->children()) {
    if (auto* label = views::AsViewClass<views::Label>(child)) {
      incognito_label = label;
      break;
    }
  }
  ASSERT_TRUE(incognito_label);
  EXPECT_EQ(incognito_label->GetText(),
            gfx::RemoveAccelerator(
                l10n_util::GetStringUTF16(IDS_APP_MENU_BLOCK_INCOGNITO)));
  EXPECT_EQ(incognito_button->GetViewAccessibility().GetCachedName(),
            chrome::GetCleanText(
                l10n_util::GetStringUTF16(IDS_NEW_INCOGNITO_WINDOW)));

  // Verify icon override is applied for new tab button.
  auto* new_tab_button =
      views::AsViewClass<AppMenuBlockButton>(block_section_view->children()[0]);
  ASSERT_TRUE(new_tab_button);
  views::ImageView* new_tab_icon = nullptr;
  for (views::View* child : new_tab_button->children()) {
    if (auto* icon = views::AsViewClass<views::ImageView>(child)) {
      new_tab_icon = icon;
      break;
    }
  }
  ASSERT_TRUE(new_tab_icon);
  EXPECT_FALSE(new_tab_icon->GetImageModel().IsEmpty());

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, InflatesTopBlockRowButtonsIncognito) {
  Profile* otr_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ON_CALL(mock_window_interface_, GetProfile())
      .WillByDefault(testing::Return(otr_profile));

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* block_item = root->GetSubmenu()->GetMenuItemAt(0);
  ASSERT_NE(block_item, nullptr);
  ASSERT_EQ(block_item->children().size(), 1u);
  auto* block_section_view =
      views::AsViewClass<AppMenuBlockView>(block_item->children()[0]);
  ASSERT_TRUE(block_section_view);
  ASSERT_EQ(block_section_view->children().size(), 3u);

  // Verify text override is applied for incognito button in Incognito mode.
  auto* incognito_button =
      views::AsViewClass<AppMenuBlockButton>(block_section_view->children()[2]);
  ASSERT_TRUE(incognito_button);
  views::Label* incognito_label = nullptr;
  for (views::View* child : incognito_button->children()) {
    if (auto* label = views::AsViewClass<views::Label>(child)) {
      incognito_label = label;
      break;
    }
  }
  ASSERT_TRUE(incognito_label);
  EXPECT_EQ(incognito_label->GetText(),
            chrome::GetCleanText(
                l10n_util::GetStringUTF16(IDS_NEW_INCOGNITO_WINDOW)));

  // Verify the multiline label causes the button to expand beyond baseline
  // height (52dp), and stretches the block row to match.
  const int base_height = ChromeLayoutProvider::Get()->GetDistanceMetric(
      DISTANCE_ACTION_APP_MENU_BLOCK_ENTRY_HEIGHT);
  EXPECT_GT(incognito_button->GetPreferredSize({}).height(), base_height);
  EXPECT_GT(incognito_button->height(), base_height);
  EXPECT_EQ(block_section_view->height(), incognito_button->height());

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, BlockActionsInvocation) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  // Find and invoke the New Tab action item. Verify its callback is triggered.
  actions::ActionItem* new_tab_action =
      actions::ActionManager::Get().FindAction(kActionNewTab, nullptr);
  ASSERT_TRUE(new_tab_action);

  EXPECT_CALL(mock_action_invoked_, Call(kActionNewTab, testing::_, testing::_))
      .Times(1);
  new_tab_action->InvokeAction();
  testing::Mock::VerifyAndClearExpectations(&mock_action_invoked_);

  // Find and invoke the New Window action item. Verify its callback is
  // triggered.
  actions::ActionItem* new_window_action =
      actions::ActionManager::Get().FindAction(kActionNewWindow, nullptr);
  ASSERT_TRUE(new_window_action);

  EXPECT_CALL(mock_action_invoked_,
              Call(kActionNewWindow, testing::_, testing::_))
      .Times(1);
  new_window_action->InvokeAction();
  testing::Mock::VerifyAndClearExpectations(&mock_action_invoked_);

  // Find and invoke the New Incognito Window action item. Verify its callback
  // is triggered.
  actions::ActionItem* incognito_action =
      actions::ActionManager::Get().FindAction(kActionNewIncognitoWindow,
                                               nullptr);
  ASSERT_TRUE(incognito_action);

  EXPECT_CALL(mock_action_invoked_,
              Call(kActionNewIncognitoWindow, testing::_, testing::_))
      .Times(1);
  incognito_action->InvokeAction();
  testing::Mock::VerifyAndClearExpectations(&mock_action_invoked_);
}

TEST_F(ActionAppMenuTest, BlockButtonClickExecutesActionAfterMenuClosed) {
  testing::InSequence s;
  base::MockCallback<base::RepeatingClosure> on_menu_closed;

  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  // The block section is in the top MenuItemView.
  views::MenuItemView* block_item = root->GetSubmenu()->GetMenuItemAt(0);
  ASSERT_NE(block_item, nullptr);
  auto* block_section_view =
      views::AsViewClass<AppMenuBlockView>(block_item->children()[0]);
  ASSERT_TRUE(block_section_view);

  // The first child button in the block view is kActionNewTab.
  auto* new_tab_button =
      views::AsViewClass<AppMenuBlockButton>(block_section_view->children()[0]);
  ASSERT_TRUE(new_tab_button);

  // Verify strict ordering:
  // 1. Menu must close and run on_menu_closed callback FIRST.
  // 2. Action must be executed SECOND.
  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  EXPECT_CALL(mock_action_invoked_, Call(kActionNewTab, testing::_, testing::_))
      .Times(1);

  // Simulate button click on the block button.
  views::test::ButtonTestApi(new_tab_button).NotifyDefaultMouseClick();

  EXPECT_FALSE(menu.IsShowing());
}

TEST_F(ActionAppMenuTest, FooterButtonClickExecutesActionAfterMenuClosed) {
  testing::InSequence s;
  base::MockCallback<base::RepeatingClosure> on_menu_closed;

  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  // The footer row is the last item in the submenu.
  views::SubmenuView* submenu = root->GetSubmenu();
  ASSERT_TRUE(submenu);
  views::MenuItemView* footer_item =
      submenu->GetMenuItemAt(submenu->GetMenuItems().size() - 1);
  ASSERT_NE(footer_item, nullptr);

  auto* footer_view =
      views::AsViewClass<AppMenuFooterView>(footer_item->children()[0]);
  ASSERT_TRUE(footer_view);

  // Settings is the last button of the left container on all platforms.
  views::View* settings_container = footer_view->left_container_for_testing();
  ASSERT_TRUE(settings_container);
  ASSERT_FALSE(settings_container->children().empty());
  auto* settings_button = views::AsViewClass<AppMenuFooterButton>(
      settings_container->children().back());
  ASSERT_TRUE(settings_button);

  // Verify strict ordering:
  // 1. Menu must close and run on_menu_closed callback FIRST.
  // 2. Action must be executed SECOND.
  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  EXPECT_CALL(mock_action_invoked_,
              Call(kActionOptions, testing::_, testing::_))
      .Times(1);

  // Simulate button click on the footer button.
  views::test::ButtonTestApi(settings_button).NotifyDefaultMouseClick();

  EXPECT_FALSE(menu.IsShowing());
}

// Tests that changing the enabled state of a delegate action item
// dynamically synchronizes and updates the AppMenuBlockButton view
// state.
TEST_F(ActionAppMenuTest, BlockButtonSyncsEnabledStateWithActionItem) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* block_item = root->GetSubmenu()->GetMenuItemAt(0);
  ASSERT_NE(block_item, nullptr);
  auto* block_section_view =
      views::AsViewClass<AppMenuBlockView>(block_item->children()[0]);
  ASSERT_TRUE(block_section_view);

  auto* new_tab_button =
      views::AsViewClass<AppMenuBlockButton>(block_section_view->children()[0]);
  ASSERT_TRUE(new_tab_button);
  EXPECT_TRUE(new_tab_button->GetEnabled());

  // Disable the delegate ActionItem.
  actions::ActionItem* new_tab_action =
      actions::ActionManager::Get().FindAction(kActionNewTab, nullptr);
  ASSERT_TRUE(new_tab_action);
  new_tab_action->SetEnabled(false);

  EXPECT_FALSE(new_tab_button->GetEnabled());

  // Re-enable the delegate ActionItem.
  new_tab_action->SetEnabled(true);
  EXPECT_TRUE(new_tab_button->GetEnabled());

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, ZoomMenuRowCreationAndChildren) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;

  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* zoom_item = root->GetMenuItemByID(kActionZoomSubmenu);
  ASSERT_TRUE(zoom_item);

  // The custom menu item should have a single child view which is
  // AppMenuZoomView.
  ASSERT_EQ(zoom_item->children().size(), 1u);
  auto* zoom_view =
      views::AsViewClass<AppMenuZoomView>(zoom_item->children()[0]);
  ASSERT_TRUE(zoom_view);

  // AppMenuZoomView should contain the zoom minus button, zoom label,
  // zoom plus button, separator, and fullscreen button.
  EXPECT_GE(zoom_view->children().size(), 4u);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, ZoomChildActionsInvocation) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;

  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  actions::ActionItem* minus_action =
      actions::ActionManager::Get().FindAction(kActionZoomMinus, nullptr);
  ASSERT_TRUE(minus_action);

  EXPECT_CALL(mock_action_invoked_,
              Call(kActionZoomMinus, testing::_, testing::_))
      .Times(1);
  minus_action->InvokeAction();
  testing::Mock::VerifyAndClearExpectations(&mock_action_invoked_);

  actions::ActionItem* plus_action =
      actions::ActionManager::Get().FindAction(kActionZoomPlus, nullptr);
  ASSERT_TRUE(plus_action);

  EXPECT_CALL(mock_action_invoked_,
              Call(kActionZoomPlus, testing::_, testing::_))
      .Times(1);
  plus_action->InvokeAction();
  testing::Mock::VerifyAndClearExpectations(&mock_action_invoked_);
}

// Zoom in/out keep the menu open, but the fullscreen button closes the menu
// before entering fullscreen. Regression test for crbug.com/575916890.
TEST_F(ActionAppMenuTest, ZoomFullscreenButtonClosesMenuBeforeExecuting) {
  testing::InSequence s;
  base::MockCallback<base::RepeatingClosure> on_menu_closed;

  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);
  views::MenuItemView* zoom_item = root->GetMenuItemByID(kActionZoomSubmenu);
  ASSERT_TRUE(zoom_item);
  auto* zoom_view =
      views::AsViewClass<AppMenuZoomView>(zoom_item->children()[0]);
  ASSERT_TRUE(zoom_view);

  EXPECT_CALL(mock_action_invoked_,
              Call(kActionZoomPlus, testing::_, testing::_))
      .Times(1);
  views::test::ButtonTestApi(zoom_view->zoom_plus_button_for_testing())
      .NotifyDefaultMouseClick();
  EXPECT_TRUE(menu.IsShowing());

  // The fullscreen button is the last child of the zoom row.
  auto* fullscreen_button =
      views::AsViewClass<views::ImageButton>(zoom_view->children().back());
  ASSERT_TRUE(fullscreen_button);

  // The menu must close before the fullscreen action runs.
  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  EXPECT_CALL(mock_action_invoked_,
              Call(kActionFullscreen, testing::_, testing::_))
      .Times(1);
  views::test::ButtonTestApi(fullscreen_button).NotifyDefaultMouseClick();

  EXPECT_FALSE(menu.IsShowing());
}

// Entering immersive fullscreen on ChromeOS and macOS synchronously calls
// AppMenuButton::CloseMenu(), which destroys ActionAppMenu from inside the
// deferred kActionFullscreen callback in ActionAppMenu::OnMenuClosed() while
// MenuController defers MenuRunnerImpl destruction on the stack.
TEST_F(ActionAppMenuTest, ZoomFullscreenButtonDestroyingMenuOnClose) {
  widget_->Show();
  testing::InSequence s;
  base::MockCallback<base::RepeatingClosure> on_menu_closed;

  auto menu = std::make_unique<ActionAppMenu>(&mock_window_interface_,
                                              on_menu_closed.Get());
  menu->RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu->IsShowing());

  views::MenuItemView* root = menu->root_menu_item_for_testing();
  ASSERT_TRUE(root);
  views::MenuItemView* zoom_item = root->GetMenuItemByID(kActionZoomSubmenu);
  ASSERT_TRUE(zoom_item);
  zoom_item->ScrollViewToVisible();
  auto* zoom_view =
      views::AsViewClass<AppMenuZoomView>(zoom_item->children()[0]);
  ASSERT_TRUE(zoom_view);
  auto* fullscreen_button =
      views::AsViewClass<views::ImageButton>(zoom_view->children().back());
  ASSERT_TRUE(fullscreen_button);

  views::Widget* menu_widget = zoom_view->GetWidget();
  ASSERT_TRUE(menu_widget);
  menu_widget->LayoutRootViewIfNecessary();
  // Scrolling away from the top reveals the scroll-up button and shrinks the
  // viewport on layout, so scroll once more into the post-layout viewport.
  zoom_item->ScrollViewToVisible();
  menu_widget->LayoutRootViewIfNecessary();

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  EXPECT_CALL(mock_action_invoked_,
              Call(kActionFullscreen, testing::_, testing::_))
      .Times(1)
      .WillOnce([&](actions::ActionId, actions::ActionItem*,
                    actions::ActionInvocationContext) {
        menu->CloseMenu();
        menu.reset();
        views::test::ButtonTestApi(fullscreen_button).NotifyDefaultMouseClick();
      });

  const gfx::Point point_in_screen =
      fullscreen_button->GetBoundsInScreen().CenterPoint();
  gfx::Point point_in_menu = point_in_screen;
  views::View::ConvertPointFromScreen(menu_widget->GetRootView(),
                                      &point_in_menu);

  ui::MouseEvent press_event(
      ui::EventType::kMousePressed, point_in_menu, point_in_screen,
      base::TimeTicks(), ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
  menu_widget->OnMouseEvent(&press_event);

  ui::MouseEvent release_event(
      ui::EventType::kMouseReleased, point_in_menu, point_in_screen,
      base::TimeTicks(), ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
  menu_widget->OnMouseEvent(&release_event);

  EXPECT_EQ(menu, nullptr);
}

TEST_F(ActionAppMenuTest, ColorTokensValidInDarkMode) {
  widget_->SetColorModeOverride(ui::ColorProviderKey::ColorMode::kDark);

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);
  ASSERT_TRUE(root->HasSubmenu());

  const ui::ColorProvider* color_provider =
      root->GetSubmenu()->GetColorProvider();
  ASSERT_TRUE(color_provider);

  views::MenuItemView* password_item =
      root->GetMenuItemByID(kActionPasswordsAndAutofillSubmenu);
  ASSERT_TRUE(password_item);
  ASSERT_TRUE(password_item->GetMenuItemBackground().has_value());
  EXPECT_NE(color_provider->GetColor(
                password_item->GetMenuItemBackground()->background_color_id),
            gfx::kPlaceholderColor);

  views::MenuItemView* print_item = root->GetMenuItemByID(kActionPrint);
  ASSERT_TRUE(print_item);
  ASSERT_TRUE(print_item->GetMenuItemBackground().has_value());
  EXPECT_NE(color_provider->GetColor(
                print_item->GetMenuItemBackground()->background_color_id),
            gfx::kPlaceholderColor);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, PopulatesFooterElements) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;

  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  // The last MenuItemView in the submenu corresponds to the footer row.
  views::SubmenuView* submenu = root->GetSubmenu();
  ASSERT_TRUE(submenu);
  views::MenuItemView* footer_item =
      submenu->GetMenuItemAt(submenu->GetMenuItems().size() - 1);
  ASSERT_NE(footer_item, nullptr);

  // Check that the footer container is an AppMenuFooterView containing
  // only the top container when unmanaged.
  ASSERT_EQ(footer_item->children().size(), 1u);
  auto* footer_view =
      views::AsViewClass<AppMenuFooterView>(footer_item->children()[0]);
  ASSERT_TRUE(footer_view);
  ASSERT_EQ(footer_view->children().size(), 1u);

  views::View* top_container = footer_view->top_container_for_testing();
  ASSERT_TRUE(top_container);
  ASSERT_EQ(top_container->children().size(), 3u);

  views::View* left_container = footer_view->left_container_for_testing();
  ASSERT_TRUE(left_container);
  views::View* right_container = footer_view->right_container_for_testing();
  ASSERT_TRUE(right_container);
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_CHROMEOS)
  ASSERT_EQ(left_container->children().size(), 1u);  // Settings
  EXPECT_TRUE(
      views::IsViewClass<AppMenuFooterButton>(left_container->children()[0]));
  // Help, plus Exit if shown.
  ASSERT_EQ(right_container->children().size(),
            browser_defaults::kShowExitMenuItem ? 2u : 1u);
  for (views::View* child : right_container->children()) {
    EXPECT_TRUE(views::IsViewClass<AppMenuFooterButton>(child));
  }
#else
  // Exit (if shown), Settings.
  ASSERT_EQ(left_container->children().size(),
            browser_defaults::kShowExitMenuItem ? 2u : 1u);
  for (views::View* child : left_container->children()) {
    EXPECT_TRUE(views::IsViewClass<AppMenuFooterButton>(child));
  }
  ASSERT_EQ(right_container->children().size(), 1u);  // Help
  EXPECT_TRUE(
      views::IsViewClass<AppMenuFooterButton>(right_container->children()[0]));
#endif

  // Without managed UI, separator and bottom container should not be added.
  EXPECT_EQ(footer_view->separator_for_testing(), nullptr);
  EXPECT_EQ(footer_view->bottom_container_for_testing(), nullptr);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(ActionAppMenuTest, PopulatesFooterElementsWithManagedAction) {
  policy::ScopedManagementServiceOverrideForTesting profile_management(
      policy::ManagementServiceFactory::GetForProfile(profile_.get()),
      policy::EnterpriseManagementAuthority::DOMAIN_LOCAL);

  base::MockCallback<base::RepeatingClosure> on_menu_closed;

  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::SubmenuView* submenu = root->GetSubmenu();
  ASSERT_TRUE(submenu);
  views::MenuItemView* footer_item =
      submenu->GetMenuItemAt(submenu->GetMenuItems().size() - 1);
  ASSERT_NE(footer_item, nullptr);
  EXPECT_EQ(footer_item->GetType(), views::MenuItemView::Type::kHighlighted);

  auto* footer_view =
      views::AsViewClass<AppMenuFooterView>(footer_item->children()[0]);
  ASSERT_TRUE(footer_view);
  ASSERT_EQ(footer_view->children().size(), 3u);

  const auto* provider = ChromeLayoutProvider::Get();

  // When managed, separator and bottom container are added inside the footer.
  ASSERT_NE(footer_view->separator_for_testing(), nullptr);
  EXPECT_TRUE(footer_view->separator_for_testing()->GetVisible());
  EXPECT_EQ(footer_view->separator_for_testing()->GetColorId(),
            kColorAppMenuSeparator);
  const gfx::Insets* separator_margins =
      footer_view->separator_for_testing()->GetProperty(views::kMarginsKey);
  ASSERT_TRUE(separator_margins);
  EXPECT_EQ(*separator_margins,
            gfx::Insets::TLBR(
                0, 0,
                provider->GetDistanceMetric(
                    DISTANCE_ACTION_APP_MENU_FOOTER_SEPARATOR_BOTTOM_MARGIN),
                0));
  ASSERT_NE(footer_view->bottom_container_for_testing(), nullptr);
  EXPECT_TRUE(footer_view->bottom_container_for_testing()->GetVisible());
  ASSERT_EQ(footer_view->bottom_container_for_testing()->children().size(), 1u);
  EXPECT_EQ(
      footer_view->bottom_container_for_testing()->GetInsideBorderInsets(),
      provider->GetInsetsMetric(
          INSETS_ACTION_APP_MENU_FOOTER_BOTTOM_CONTAINER));
  EXPECT_EQ(footer_view->bottom_container_for_testing()->GetProperty(
                views::kMarginsKey),
            nullptr);
  EXPECT_TRUE(views::IsViewClass<AppMenuFooterButton>(
      footer_view->bottom_container_for_testing()->children()[0]));

  auto* button = views::AsViewClass<AppMenuFooterButton>(
      footer_view->bottom_container_for_testing()->children()[0]);
  const int vertical_padding = provider->GetDistanceMetric(
      DISTANCE_ACTION_APP_MENU_FOOTER_BOTTOM_CONTAINER_SPACING);
  const int horizontal_padding =
      provider->GetInsetsMetric(INSETS_ACTION_APP_MENU_FOOTER_MARGIN).left() +
      provider->GetInsetsMetric(INSETS_ACTION_APP_MENU_FOOTER_BUTTON).left();
  auto* box_layout = static_cast<views::BoxLayout*>(button->GetLayoutManager());
  ASSERT_NE(box_layout, nullptr);
  EXPECT_EQ(box_layout->inside_border_insets(),
            gfx::Insets::VH(vertical_padding, horizontal_padding));

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(ActionAppMenuTest, ZoomLabelUpdatesOnZoomChange) {
  content::RenderViewHostTestEnabler rvh_test_enabler;
  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  zoom::ZoomController::CreateForWebContents(web_contents.get());
  auto* zoom_controller =
      zoom::ZoomController::FromWebContents(web_contents.get());
  ASSERT_TRUE(zoom_controller);

  EXPECT_CALL(mock_window_interface_, GetActiveTabInterface())
      .WillRepeatedly(testing::Return(&mock_tab));
  EXPECT_CALL(mock_tab, GetContents())
      .WillRepeatedly(testing::Return(web_contents.get()));

  ActionAppMenu menu(&mock_window_interface_, base::DoNothing());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* const root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* zoom_item = root->GetMenuItemByID(kActionZoomSubmenu);
  ASSERT_TRUE(zoom_item);

  auto* zoom_view =
      views::AsViewClass<AppMenuZoomView>(zoom_item->children()[0]);
  ASSERT_TRUE(zoom_view);

  views::Label* const zoom_label = zoom_view->zoom_label_for_testing();
  ASSERT_NE(zoom_label, nullptr);
  EXPECT_TRUE(zoom_label->GetVisible());
  EXPECT_EQ(zoom_label->GetText(), base::FormatPercent(100));

  // Verify that the label updates when the action item's text changes.
  actions::ActionItem* normal_action =
      actions::ActionManager::Get().FindAction(kActionZoomNormal, nullptr);
  ASSERT_TRUE(normal_action);
  normal_action->SetText(base::FormatPercent(200));
  EXPECT_EQ(zoom_label->GetText(), base::FormatPercent(200));

  menu.CloseMenu();
}

// On macOS, accessibility announcements are dispatched through native Cocoa
// VoiceOver APIs (NSAccessibilityAnnouncementRequestedNotification) rather than
// Views' AXUpdateNotifier / ax::mojom::Event::kAlert event pipeline.
#if !BUILDFLAG(IS_MAC)
TEST_F(ActionAppMenuTest, ZoomLabelAccessibilityAnnouncementOnZoomChange) {
  content::RenderViewHostTestEnabler rvh_test_enabler;
  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  zoom::ZoomController::CreateForWebContents(web_contents.get());
  auto* zoom_controller =
      zoom::ZoomController::FromWebContents(web_contents.get());
  ASSERT_TRUE(zoom_controller);

  EXPECT_CALL(mock_window_interface_, GetActiveTabInterface())
      .WillRepeatedly(testing::Return(&mock_tab));
  EXPECT_CALL(mock_tab, GetContents())
      .WillRepeatedly(testing::Return(web_contents.get()));

  ActionAppMenu menu(&mock_window_interface_, base::DoNothing());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* const root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* zoom_item = root->GetMenuItemByID(kActionZoomSubmenu);
  ASSERT_TRUE(zoom_item);

  auto* zoom_view =
      views::AsViewClass<AppMenuZoomView>(zoom_item->children()[0]);
  ASSERT_TRUE(zoom_view);

  views::Label* const zoom_label = zoom_view->zoom_label_for_testing();
  ASSERT_NE(zoom_label, nullptr);
  EXPECT_EQ(zoom_label->GetText(), base::FormatPercent(100));

  actions::ActionItem* normal_action =
      actions::ActionManager::Get().FindAction(kActionZoomNormal, nullptr);
  ASSERT_TRUE(normal_action);

  views::test::AXEventCounter counter(views::AXUpdateNotifier::Get());
  EXPECT_EQ(0, counter.GetCount(ax::mojom::Event::kAlert));

  normal_action->SetText(base::FormatPercent(200));
  EXPECT_EQ(zoom_label->GetText(), base::FormatPercent(200));
  EXPECT_EQ(1, counter.GetCount(ax::mojom::Event::kAlert));

  // Setting the same zoom level should not trigger a duplicate announcement.
  normal_action->SetText(base::FormatPercent(200));
  EXPECT_EQ(1, counter.GetCount(ax::mojom::Event::kAlert));

  menu.CloseMenu();
}
#endif  // !BUILDFLAG(IS_MAC)

TEST_F(ActionAppMenuTest, FullscreenActionUpdatesAccessibilityName) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* const root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* zoom_item = root->GetMenuItemByID(kActionZoomSubmenu);
  ASSERT_TRUE(zoom_item);

  auto* zoom_view =
      views::AsViewClass<AppMenuZoomView>(zoom_item->children()[0]);
  ASSERT_TRUE(zoom_view);

  auto* const fullscreen_button =
      views::AsViewClass<views::ImageButton>(zoom_view->children().back());
  ASSERT_NE(fullscreen_button, nullptr);
  EXPECT_EQ(fullscreen_button->GetViewAccessibility().GetCachedName(),
            u"Fullscreen");

  // Updating the action's tooltip should propagate to the button's accessible
  // name.
  actions::ActionItem* fullscreen_action =
      actions::ActionManager::Get().FindAction(kActionFullscreen, nullptr);
  ASSERT_TRUE(fullscreen_action);
  fullscreen_action->SetTooltipText(u"Exit full screen");
  EXPECT_EQ(fullscreen_button->GetViewAccessibility().GetCachedName(),
            u"Exit full screen");

  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, ZoomButtonsInkDropAtLimits) {
  content::RenderViewHostTestEnabler rvh_test_enabler;
  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  zoom::ZoomController::CreateForWebContents(web_contents.get());
  content::WebContentsTester::For(web_contents.get())
      ->NavigateAndCommit(GURL("https://example.com"));

  EXPECT_CALL(mock_window_interface_, GetActiveTabInterface())
      .WillRepeatedly(testing::Return(&mock_tab));
  EXPECT_CALL(mock_tab, GetContents())
      .WillRepeatedly(testing::Return(web_contents.get()));

  ActionAppMenu menu(&mock_window_interface_, base::DoNothing());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* const root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* zoom_item = root->GetMenuItemByID(kActionZoomSubmenu);
  ASSERT_TRUE(zoom_item);

  auto* zoom_view =
      views::AsViewClass<AppMenuZoomView>(zoom_item->children()[0]);
  ASSERT_TRUE(zoom_view);

  auto* minus_button = zoom_view->zoom_minus_button_for_testing();
  auto* plus_button = zoom_view->zoom_plus_button_for_testing();
  ASSERT_TRUE(minus_button);
  ASSERT_TRUE(plus_button);

  actions::ActionItem* minus_action =
      actions::ActionManager::Get().FindAction(kActionZoomMinus, nullptr);
  ASSERT_TRUE(minus_action);
  actions::ActionItem* plus_action =
      actions::ActionManager::Get().FindAction(kActionZoomPlus, nullptr);
  ASSERT_TRUE(plus_action);

  // At 100% zoom (default), both buttons are enabled with ink drop ON.
  EXPECT_TRUE(minus_button->GetEnabled());
  EXPECT_TRUE(plus_button->GetEnabled());
  EXPECT_EQ(views::InkDrop::Get(minus_button)->GetMode(),
            views::InkDropHost::InkDropMode::ON);
  EXPECT_EQ(views::InkDrop::Get(plus_button)->GetMode(),
            views::InkDropHost::InkDropMode::ON);

  // Zoom to minimum: minus button should be disabled and its ink drop OFF.
  minus_action->SetEnabled(false);
  EXPECT_FALSE(minus_button->GetEnabled());
  EXPECT_TRUE(plus_button->GetEnabled());
  EXPECT_EQ(views::InkDrop::Get(minus_button)->GetMode(),
            views::InkDropHost::InkDropMode::OFF);
  EXPECT_EQ(views::InkDrop::Get(plus_button)->GetMode(),
            views::InkDropHost::InkDropMode::ON);

  // Zoom to maximum: plus button should be disabled and its ink drop OFF.
  minus_action->SetEnabled(true);
  plus_action->SetEnabled(false);
  EXPECT_TRUE(minus_button->GetEnabled());
  EXPECT_FALSE(plus_button->GetEnabled());
  EXPECT_EQ(views::InkDrop::Get(minus_button)->GetMode(),
            views::InkDropHost::InkDropMode::ON);
  EXPECT_EQ(views::InkDrop::Get(plus_button)->GetMode(),
            views::InkDropHost::InkDropMode::OFF);

  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, TappingDisabledZoomButtonDoesNotCrash) {
#if BUILDFLAG(IS_MAC)
  views::MenuClosureAnimationMac::ScopedDisableAnimationsForTesting
      disable_closure_animations;
#endif
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* const root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* zoom_item = root->GetMenuItemByID(kActionZoomSubmenu);
  ASSERT_TRUE(zoom_item);

  // Directly calling ExecuteCommand on custom rows should be a safe no-op.
  menu.ExecuteCommand(kActionZoomSubmenu, ui::EF_NONE);

  auto* zoom_view =
      views::AsViewClass<AppMenuZoomView>(zoom_item->children()[0]);
  ASSERT_TRUE(zoom_view);

  auto* minus_button = zoom_view->zoom_minus_button_for_testing();
  ASSERT_TRUE(minus_button);

  actions::ActionItem* minus_action =
      actions::ActionManager::Get().FindAction(kActionZoomMinus, nullptr);
  ASSERT_TRUE(minus_action);

  // Disable the minus button (as happens at minimum zoom).
  minus_action->SetEnabled(false);
  ASSERT_FALSE(minus_button->GetEnabled());

  views::Widget* menu_widget = root->GetSubmenu()->GetWidget();
  ASSERT_TRUE(menu_widget);

  views::MenuItemView* last_item = root->GetSubmenu()->GetLastItem();
  ASSERT_TRUE(last_item);
  last_item->ScrollRectToVisible(last_item->GetLocalBounds());
  menu_widget->LayoutRootViewIfNecessary();
  zoom_item->ScrollRectToVisible(zoom_item->GetLocalBounds());
  menu_widget->LayoutRootViewIfNecessary();

  const gfx::Point tap_location = views::View::ConvertPointToTarget(
      minus_button, menu_widget->GetRootView(),
      minus_button->GetLocalBounds().CenterPoint());
  ui::GestureEvent tap_down(
      tap_location.x(), tap_location.y(), 0, ui::EventTimeForNow(),
      ui::GestureEventDetails(ui::EventType::kGestureTapDown));
  root->GetMenuController()->OnGestureEvent(root->GetSubmenu(), &tap_down);

  // The disabled button doesn't handle the tap, so it falls through to the
  // zoom row. That row only hosts its controls, so the menu stays open, as it
  // does for a mouse click.
  EXPECT_CALL(on_menu_closed, Run()).Times(0);
  ui::GestureEvent tap(tap_location.x(), tap_location.y(), 0,
                       ui::EventTimeForNow(),
                       ui::GestureEventDetails(ui::EventType::kGestureTap));
  root->GetMenuController()->OnGestureEvent(root->GetSubmenu(), &tap);

  EXPECT_TRUE(menu.IsShowing());
  testing::Mock::VerifyAndClearExpectations(&on_menu_closed);
  EXPECT_CALL(on_menu_closed, Run());
  menu.CloseMenu();
}

// A finger tap that lands between two block buttons is not handled by either
// button. It must leave the menu open like a mouse click there does, rather
// than activate the block row itself (whose command id 0 is kActionCut).
TEST_F(ActionAppMenuTest, GestureTapOnBlockRowGapKeepsMenuOpen) {
  ShowWidgetForPointerEvents();
#if BUILDFLAG(IS_MAC)
  // A wrong Accept() would close the menu only after the closure animation;
  // skip it so WaitForMenuClosureAnimation() below exposes that.
  views::MenuClosureAnimationMac::ScopedDisableAnimationsForTesting
      disable_closure_animations;
#endif
  base::HistogramTester histogram_tester;
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  AppMenuBlockButton* new_tab_button = GetBlockButton(menu, 0);
  AppMenuBlockButton* new_window_button = GetBlockButton(menu, 1);
  ASSERT_TRUE(new_tab_button);
  ASSERT_TRUE(new_window_button);
  ASSERT_LT(new_tab_button->bounds().right(), new_window_button->bounds().x());
  const gfx::Point gap(
      (new_tab_button->bounds().right() + new_window_button->bounds().x()) / 2,
      new_tab_button->bounds().CenterPoint().y());

  EXPECT_CALL(mock_action_invoked_, Call(_, _, _)).Times(0);
  EXPECT_CALL(on_menu_closed, Run()).Times(0);
  TapAt(new_tab_button->parent(), gap);
  views::test::WaitForMenuClosureAnimation();

  EXPECT_TRUE(menu.IsShowing());
  histogram_tester.ExpectUniqueSample("WrenchMenu.MenuAction",
                                      MENU_ACTION_MENU_OPENED, 1);
  testing::Mock::VerifyAndClearExpectations(&on_menu_closed);
  EXPECT_CALL(on_menu_closed, Run());
  menu.CloseMenu();
}

// Guard test: the block button handles the tap itself, so this passes with or
// without the tap gate. It fails if the gate starts swallowing taps that a
// child button would handle.
TEST_F(ActionAppMenuTest, GestureTapOnBlockButtonInvokesAction) {
  ShowWidgetForPointerEvents();
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  AppMenuBlockButton* new_window_button = GetBlockButton(menu, 1);
  ASSERT_TRUE(new_window_button);

  EXPECT_CALL(on_menu_closed, Run());
  EXPECT_CALL(mock_action_invoked_, Call(kActionNewWindow, _, _));
  TapAt(new_window_button, new_window_button->GetLocalBounds().CenterPoint());
  views::test::WaitForMenuClosureAnimation();

  EXPECT_FALSE(menu.IsShowing());
}

// Footer twin of GestureTapOnBlockRowGapKeepsMenuOpen: a tap on the empty space
// between the footer buttons leaves the menu open.
TEST_F(ActionAppMenuTest, GestureTapOnFooterRowGapKeepsMenuOpen) {
  ShowWidgetForPointerEvents();
#if BUILDFLAG(IS_MAC)
  views::MenuClosureAnimationMac::ScopedDisableAnimationsForTesting
      disable_closure_animations;
#endif
  base::HistogramTester histogram_tester;
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::SubmenuView* submenu = menu.root_menu_item_for_testing()->GetSubmenu();
  views::MenuItemView* footer_item =
      submenu->GetMenuItemAt(submenu->GetMenuItems().size() - 1);
  auto* footer_view =
      views::AsViewClass<AppMenuFooterView>(footer_item->children()[0]);
  ASSERT_TRUE(footer_view);
  // The top container is [left buttons, flexible spacer, right buttons].
  views::View* top_container = footer_view->top_container_for_testing();
  ASSERT_EQ(top_container->children().size(), 3u);
  views::View* spacer = top_container->children()[1];
  ASSERT_GT(spacer->width(), 0);

  EXPECT_CALL(mock_action_invoked_, Call(_, _, _)).Times(0);
  EXPECT_CALL(on_menu_closed, Run()).Times(0);
  TapAt(spacer, spacer->GetLocalBounds().CenterPoint());
  views::test::WaitForMenuClosureAnimation();

  EXPECT_TRUE(menu.IsShowing());
  histogram_tester.ExpectUniqueSample("WrenchMenu.MenuAction",
                                      MENU_ACTION_MENU_OPENED, 1);
  testing::Mock::VerifyAndClearExpectations(&on_menu_closed);
  EXPECT_CALL(on_menu_closed, Run());
  menu.CloseMenu();
}

// Opens `menu`, attaches a chip to the Print row and returns the chip.
AppMenuChipView* AttachChipToPrintRow(ActionAppMenu& menu) {
  views::MenuItemView* print_item =
      menu.root_menu_item_for_testing()->GetMenuItemByID(kActionPrint);
  CHECK(print_item);
  AppMenuChipView::AttachTo(print_item, u"New");
  print_item->ScrollRectToVisible(print_item->GetLocalBounds());
  print_item->GetWidget()->LayoutRootViewIfNecessary();
  // Scrolling away from the top reveals the scroll-up button and shrinks the
  // viewport on layout, so scroll once more into the post-layout viewport.
  print_item->ScrollRectToVisible(print_item->GetLocalBounds());
  print_item->GetWidget()->LayoutRootViewIfNecessary();
  const auto chip = std::ranges::find_if(print_item->children(),
                                         &views::IsViewClass<AppMenuChipView>);
  CHECK(chip != print_item->children().end());
  return views::AsViewClass<AppMenuChipView>(*chip);
}

// A chip row's body activates the row. Fails if AppMenuChipView::AttachTo()
// stops opting the row in, because the tap gate then blocks the row.
TEST_F(ActionAppMenuTest, GestureTapOnChipRowInvokesAction) {
  ShowWidgetForPointerEvents();
#if BUILDFLAG(IS_MAC)
  // Accept() runs the closure animation on its own timers, which
  // WaitForMenuClosureAnimation() does not wait for.
  views::MenuClosureAnimationMac::ScopedDisableAnimationsForTesting
      disable_closure_animations;
#endif
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());
  AppMenuChipView* chip = AttachChipToPrintRow(menu);

  EXPECT_CALL(on_menu_closed, Run());
  EXPECT_CALL(mock_action_invoked_, Call(kActionPrint, _, _));
  TapAt(chip, chip->GetLocalBounds().CenterPoint());
  views::test::WaitForMenuClosureAnimation();

  EXPECT_FALSE(menu.IsShowing());
}

// Mouse twin of GestureTapOnChipRowInvokesAction. Fails without the chip
// opt-in, because the mouse gate already blocked chip rows.
TEST_F(ActionAppMenuTest, ClickOnChipRowInvokesAction) {
  ShowWidgetForPointerEvents();
#if BUILDFLAG(IS_MAC)
  views::MenuClosureAnimationMac::ScopedDisableAnimationsForTesting
      disable_closure_animations;
#endif
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());
  AppMenuChipView* chip = AttachChipToPrintRow(menu);

  EXPECT_CALL(on_menu_closed, Run());
  EXPECT_CALL(mock_action_invoked_, Call(kActionPrint, _, _));
  ClickAt(chip, chip->GetLocalBounds().CenterPoint());
  views::test::WaitForMenuClosureAnimation();

  EXPECT_FALSE(menu.IsShowing());
}

#if defined(USE_AURA)
// A finger tap on any part of the Settings footer button activates Settings,
// even when the finger's bounding box also covers a 16x16 row icon above or
// behind the pinned footer.
TEST_F(ActionAppMenuTest, TouchTapWithFingerSizeActivatesSettingsAnywhere) {
  ShowWidgetForPointerEvents();
  views::MenuController::TurnOffMenuSelectionHoldForTest();
  SetDefaultActionIcons();
  ui::GestureConfiguration* const gesture_config =
      ui::GestureConfiguration::GetInstance();
  const float old_default_radius = gesture_config->default_radius();
  gesture_config->set_default_radius(25);
  ui::test::EventGenerator generator(GetContext());

  for (const float radius : {0.f, 20.f, 40.f}) {
    for (size_t point_index = 0; point_index < 6; ++point_index) {
      SCOPED_TRACE(testing::Message()
                   << "radius=" << radius << " point_index=" << point_index);
      testing::NiceMock<base::MockCallback<base::RepeatingClosure>>
          on_menu_closed;
      ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
      menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
      ASSERT_TRUE(menu.IsShowing());

      AppMenuFooterButton* settings_button = GetSettingsFooterButton(menu);
      ASSERT_TRUE(settings_button);
      const std::vector<gfx::Point> points =
          FooterButtonTestPoints(*settings_button);
      gfx::Point screen_point = points[point_index];
      views::View::ConvertPointToScreen(settings_button, &screen_point);

      EXPECT_CALL(mock_action_invoked_, Call(kActionOptions, _, _)).Times(1);
      generator.SetTouchRadius(radius, radius);
      generator.PressTouch(screen_point);
      generator.ReleaseTouch();
      base::RunLoop().RunUntilIdle();

      EXPECT_FALSE(menu.IsShowing());
      testing::Mock::VerifyAndClearExpectations(&mock_action_invoked_);
      if (menu.IsShowing()) {
        menu.CloseMenu();
        base::RunLoop().RunUntilIdle();
      }
    }
  }

  gesture_config->set_default_radius(old_default_radius);
}

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
// Guard test: a finger tap anywhere on the Help footer button opens the Help
// submenu.
TEST_F(ActionAppMenuTest, TouchTapWithFingerSizeOpensHelpSubmenu) {
  ShowWidgetForPointerEvents();
  views::MenuController::TurnOffMenuSelectionHoldForTest();
  SetDefaultActionIcons();
  ui::GestureConfiguration* const gesture_config =
      ui::GestureConfiguration::GetInstance();
  const float old_default_radius = gesture_config->default_radius();
  gesture_config->set_default_radius(25);
  ui::test::EventGenerator generator(GetContext());

  for (const float radius : {0.f, 20.f, 40.f}) {
    for (size_t point_index = 0; point_index < 6; ++point_index) {
      SCOPED_TRACE(testing::Message()
                   << "radius=" << radius << " point_index=" << point_index);
      testing::NiceMock<base::MockCallback<base::RepeatingClosure>>
          on_menu_closed;
      ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
      menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
      ASSERT_TRUE(menu.IsShowing());

      AppMenuFooterButton* help_button = GetRightFooterButton(menu);
      ASSERT_TRUE(help_button);
      views::MenuItemView* help_submenu_item =
          help_button->GetProperty(views::kSubmenuItemKey);
      ASSERT_TRUE(help_submenu_item);
      const std::vector<gfx::Point> points =
          FooterButtonTestPoints(*help_button);
      gfx::Point screen_point = points[point_index];
      views::View::ConvertPointToScreen(help_button, &screen_point);

      generator.SetTouchRadius(radius, radius);
      generator.PressTouch(screen_point);
      generator.ReleaseTouch();
      base::RunLoop().RunUntilIdle();

      EXPECT_TRUE(menu.IsShowing());
      EXPECT_TRUE(help_submenu_item->SubmenuIsShowing());
      if (menu.IsShowing()) {
        menu.CloseMenu();
        base::RunLoop().RunUntilIdle();
      }
    }
  }

  gesture_config->set_default_radius(old_default_radius);
}
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)

// Mouse twin of TouchTapWithFingerSizeActivatesSettingsAnywhere. Mouse
// targeting is point-based, so this passes before and after the gesture
// targeting fix.
TEST_F(ActionAppMenuTest, ClickActivatesSettingsAnywhere) {
  ShowWidgetForPointerEvents();
  views::MenuController::TurnOffMenuSelectionHoldForTest();
  SetDefaultActionIcons();
  ui::test::EventGenerator generator(GetContext());

  for (size_t point_index = 0; point_index < 6; ++point_index) {
    SCOPED_TRACE(testing::Message() << "point_index=" << point_index);
    testing::NiceMock<base::MockCallback<base::RepeatingClosure>>
        on_menu_closed;
    ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
    menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
    ASSERT_TRUE(menu.IsShowing());

    AppMenuFooterButton* settings_button = GetSettingsFooterButton(menu);
    ASSERT_TRUE(settings_button);
    const std::vector<gfx::Point> points =
        FooterButtonTestPoints(*settings_button);
    gfx::Point screen_point = points[point_index];
    views::View::ConvertPointToScreen(settings_button, &screen_point);

    EXPECT_CALL(mock_action_invoked_, Call(kActionOptions, _, _)).Times(1);
    generator.MoveMouseTo(screen_point);
    generator.ClickLeftButton();
    base::RunLoop().RunUntilIdle();

    EXPECT_FALSE(menu.IsShowing());
    testing::Mock::VerifyAndClearExpectations(&mock_action_invoked_);
    if (menu.IsShowing()) {
      menu.CloseMenu();
      base::RunLoop().RunUntilIdle();
    }
  }
}

// Taps 60 times with a finger radius across menu controls and gaps, then taps
// Settings near its top-left edge and verifies that Settings still activates.
TEST_F(ActionAppMenuTest, RepeatedTouchTapsThenSettingsTapActivates) {
  ShowWidgetForPointerEvents();
  views::MenuController::TurnOffMenuSelectionHoldForTest();
  SetDefaultActionIcons();
  ui::GestureConfiguration* const gesture_config =
      ui::GestureConfiguration::GetInstance();
  const float old_default_radius = gesture_config->default_radius();
  gesture_config->set_default_radius(25);
  ui::test::EventGenerator generator(GetContext());
  generator.SetTouchRadius(20.f, 20.f);

  testing::NiceMock<base::MockCallback<base::RepeatingClosure>> on_menu_closed;
  auto menu = std::make_unique<ActionAppMenu>(&mock_window_interface_,
                                              on_menu_closed.Get());
  menu->RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu->IsShowing());

  EXPECT_CALL(mock_action_invoked_, Call(_, _, _)).Times(testing::AnyNumber());
  for (int i = 0; i < 60; ++i) {
    if (!menu->IsShowing()) {
      menu.reset();
      menu = std::make_unique<ActionAppMenu>(&mock_window_interface_,
                                             on_menu_closed.Get());
      menu->RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
      ASSERT_TRUE(menu->IsShowing());
    }
    views::MenuItemView* root = menu->root_menu_item_for_testing();
    views::SubmenuView* submenu = root->GetSubmenu();
    views::MenuItemView* zoom_item = root->GetMenuItemByID(kActionZoomSubmenu);
    ASSERT_TRUE(zoom_item);
    auto* zoom_view =
        views::AsViewClass<AppMenuZoomView>(zoom_item->children()[0]);
    ASSERT_TRUE(zoom_view);

    gfx::Point screen_point;
    switch (i % 5) {
      case 0: {
        zoom_item->ScrollRectToVisible(zoom_item->GetLocalBounds());
        views::View* plus = zoom_view->zoom_plus_button_for_testing();
        screen_point = plus->GetBoundsInScreen().CenterPoint();
        break;
      }
      case 1: {
        zoom_item->ScrollRectToVisible(zoom_item->GetLocalBounds());
        views::View* minus = zoom_view->zoom_minus_button_for_testing();
        screen_point = minus->GetBoundsInScreen().CenterPoint();
        break;
      }
      case 2: {
        zoom_item->ScrollRectToVisible(zoom_item->GetLocalBounds());
        screen_point = gfx::Point(12, zoom_item->height() / 2);
        views::View::ConvertPointToScreen(zoom_item, &screen_point);
        break;
      }
      case 3: {
        AppMenuBlockButton* b0 = GetBlockButton(*menu, 0);
        AppMenuBlockButton* b1 = GetBlockButton(*menu, 1);
        b0->ScrollRectToVisible(b0->GetLocalBounds());
        screen_point = gfx::Point((b0->bounds().right() + b1->bounds().x()) / 2,
                                  b0->bounds().CenterPoint().y());
        views::View::ConvertPointToScreen(b0->parent(), &screen_point);
        break;
      }
      case 4: {
        views::MenuItemView* footer_item =
            submenu->GetMenuItemAt(submenu->GetMenuItems().size() - 1);
        auto* footer_view =
            views::AsViewClass<AppMenuFooterView>(footer_item->children()[0]);
        views::View* spacer =
            footer_view->top_container_for_testing()->children()[1];
        screen_point = spacer->GetBoundsInScreen().CenterPoint();
        break;
      }
    }
    generator.PressTouch(screen_point);
    generator.ReleaseTouch();
    base::RunLoop().RunUntilIdle();
    EXPECT_TRUE(menu->IsShowing()) << "i=" << i;
  }

  if (!menu->IsShowing()) {
    menu.reset();
    menu = std::make_unique<ActionAppMenu>(&mock_window_interface_,
                                           on_menu_closed.Get());
    menu->RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  }
  ASSERT_TRUE(menu->IsShowing());
  testing::Mock::VerifyAndClearExpectations(&mock_action_invoked_);

  AppMenuFooterButton* settings_button = GetSettingsFooterButton(*menu);
  ASSERT_TRUE(settings_button);
  gfx::Point settings_point(settings_button->width() / 4, 4);
  views::View::ConvertPointToScreen(settings_button, &settings_point);

  EXPECT_CALL(mock_action_invoked_, Call(kActionOptions, _, _)).Times(1);
  generator.PressTouch(settings_point);
  generator.ReleaseTouch();
  base::RunLoop().RunUntilIdle();

  EXPECT_FALSE(menu->IsShowing());
  if (menu->IsShowing()) {
    menu->CloseMenu();
    base::RunLoop().RunUntilIdle();
  }
  gesture_config->set_default_radius(old_default_radius);
}
#endif  // defined(USE_AURA)

TEST_F(ActionAppMenuTest, SearchBarDisabledByDefault) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  EXPECT_EQ(menu.search_bar_for_testing(), nullptr);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, FindAndEditSubmenuAtTopLevelWithoutSearch) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);
  ASSERT_TRUE(root->HasSubmenu());

  views::MenuItemView* find_and_edit =
      root->GetMenuItemByID(kActionFindAndEditSubmenu);
  ASSERT_NE(find_and_edit, nullptr);
  EXPECT_EQ(find_and_edit->GetParentMenuItem(), root);

  views::MenuItemView* more_tools =
      root->GetMenuItemByID(kActionDeveloperSubmenu);
  ASSERT_NE(more_tools, nullptr);
  EXPECT_EQ(more_tools->GetMenuItemByID(kActionFindAndEditSubmenu), nullptr);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

class ActionAppMenuWithSearchTest : public ActionAppMenuTest {
 public:
  ActionAppMenuWithSearchTest() {
    feature_list_.InitAndEnableFeature(features::kChroMenuSearch);
  }
  ~ActionAppMenuWithSearchTest() override = default;

  void SetUp() override {
    ActionAppMenuTest::SetUp();
    ShowWidgetForPointerEvents();
  }

 protected:
  // Finds the search bar's child views by their element identifiers.
  views::Textfield* GetSearchField(AppMenuSearchBarView* search_bar) {
    return views::AsViewClass<views::Textfield>(search_bar->GetViewByElementId(
        AppMenuSearchBarView::kSearchFieldElementId));
  }

  views::View* GetSearchIcon(AppMenuSearchBarView* search_bar) {
    return search_bar->GetViewByElementId(
        AppMenuSearchBarView::kSearchIconElementId);
  }

  void ActivateMenuItemWithEnter(views::MenuItemView* item) {
    views::MenuController* controller = item->GetMenuController();
    ASSERT_NE(controller, nullptr);
    controller->SelectItemAndOpenSubmenu(item);
    ui::KeyEvent enter_event(ui::EventType::kKeyPressed, ui::VKEY_RETURN,
                             ui::EF_NONE);
    controller->OnWillDispatchKeyEvent(&enter_event);
  }

  AppMenuBlockView* GetBlockView(views::MenuItemView* root) {
    for (views::MenuItemView* row : root->GetSubmenu()->GetMenuItems()) {
      if (!row->children().empty()) {
        if (auto* block_view =
                views::AsViewClass<AppMenuBlockView>(row->children().front())) {
          return block_view;
        }
      }
    }
    return nullptr;
  }

  views::Button* GetClearButton(AppMenuSearchBarView* search_bar) {
    return views::Button::AsButton(search_bar->GetViewByElementId(
        AppMenuSearchBarView::kClearButtonElementId));
  }

  // Sets the secondary text the zoom in/out actions carry, as
  // BrowserCommandController does on every zoom change (clearing it when there
  // is no zoomable tab).
  void SetZoomSecondaryText(const std::u16string& secondary_text) {
    for (const actions::ActionId action_id :
         {kActionZoomMinus, kActionZoomPlus}) {
      actions::ActionItem* const action =
          actions::ActionManager::Get().FindAction(
              action_id, browser_actions_->root_action_item());
      if (secondary_text.empty()) {
        action->ClearProperty(chrome::kActionSecondaryTextKey);
      } else {
        action->SetProperty(chrome::kActionSecondaryTextKey, secondary_text);
      }
    }
  }

  void RunMenuSession(base::FunctionRef<void(ActionAppMenu&)> body) {
    base::MockCallback<base::RepeatingClosure> on_menu_closed;
    ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
    menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
    ASSERT_TRUE(menu.IsShowing());
    body(menu);
    EXPECT_CALL(on_menu_closed, Run()).Times(1);
    menu.CloseMenu();
  }

  void SetSearchQuery(ActionAppMenu& menu, const std::u16string& query) {
    AppMenuSearchBarView* search_bar = menu.search_bar_for_testing();
    ASSERT_NE(search_bar, nullptr);
    search_bar->SetText(query);
  }

  void ExecuteMenuItem(ActionAppMenu& menu, actions::ActionId action_id) {
    views::MenuItemView* root = menu.root_menu_item_for_testing();
    ASSERT_NE(root, nullptr);
    views::MenuItemView* item = root->GetMenuItemByID(action_id);
    ASSERT_NE(item, nullptr);
    EXPECT_CALL(mock_action_invoked_, Call(action_id, _, _)).Times(1);
    menu.ExecuteCommand(item->GetCommand(), /*mouse_event_flags=*/0);
  }

  void ExpectSearchMetrics(const base::HistogramTester& histogram_tester,
                           std::optional<AppMenuAction> expected_action,
                           base::TimeDelta expected_time_to_action,
                           base::TimeDelta expected_time_from_keystroke) {
    if (expected_action) {
      histogram_tester.ExpectUniqueSample("WrenchMenu.Search.SelectedAction",
                                          *expected_action, 1);
    } else {
      histogram_tester.ExpectTotalCount("WrenchMenu.Search.SelectedAction", 0);
    }
    histogram_tester.ExpectUniqueTimeSample("WrenchMenu.Search.TimeToAction",
                                            expected_time_to_action, 1);
    histogram_tester.ExpectUniqueTimeSample(
        "WrenchMenu.Search.TimeFromFirstKeystrokeToAction",
        expected_time_from_keystroke, 1);
  }

  void ExpectNoSearchMetrics(const base::HistogramTester& histogram_tester) {
    histogram_tester.ExpectTotalCount("WrenchMenu.Search.SelectedAction", 0);
    histogram_tester.ExpectTotalCount("WrenchMenu.Search.TimeToAction", 0);
    histogram_tester.ExpectTotalCount(
        "WrenchMenu.Search.TimeFromFirstKeystrokeToAction", 0);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(ActionAppMenuWithSearchTest, FindAndEditItemsInMoreToolsWithSearch) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);
  ASSERT_TRUE(root->HasSubmenu());

  // "Find and edit" is no longer a submenu when kChroMenuSearch is enabled.
  EXPECT_EQ(root->GetMenuItemByID(kActionFindAndEditSubmenu), nullptr);

  views::MenuItemView* more_tools =
      root->GetMenuItemByID(kActionDeveloperSubmenu);
  ASSERT_NE(more_tools, nullptr);
  ASSERT_TRUE(more_tools->HasSubmenu());
  EXPECT_EQ(more_tools->title(),
            l10n_util::GetStringUTF16(IDS_FIND_EDIT_AND_MORE_TOOLS_MENU));

  // Verify order at the top of the submenu:
  // Find, divider, Cut, Copy, Paste, divider, "More tools" header, then
  // existing items.
  views::SubmenuView* submenu = more_tools->GetSubmenu();
  ASSERT_GE(submenu->children().size(), 8u);

  auto* find_item =
      views::AsViewClass<views::MenuItemView>(submenu->children()[0]);
  ASSERT_NE(find_item, nullptr);
  EXPECT_EQ(find_item->GetCommand(), kActionFind);

  EXPECT_NE(views::AsViewClass<views::MenuSeparator>(submenu->children()[1]),
            nullptr);

  auto* cut_item =
      views::AsViewClass<views::MenuItemView>(submenu->children()[2]);
  ASSERT_NE(cut_item, nullptr);
  EXPECT_EQ(cut_item->GetCommand(), actions::kActionCut);

  auto* copy_item =
      views::AsViewClass<views::MenuItemView>(submenu->children()[3]);
  ASSERT_NE(copy_item, nullptr);
  EXPECT_EQ(copy_item->GetCommand(), actions::kActionCopy);

  auto* paste_item =
      views::AsViewClass<views::MenuItemView>(submenu->children()[4]);
  ASSERT_NE(paste_item, nullptr);
  EXPECT_EQ(paste_item->GetCommand(), actions::kActionPaste);

  EXPECT_NE(views::AsViewClass<views::MenuSeparator>(submenu->children()[5]),
            nullptr);

  auto* more_tools_header =
      views::AsViewClass<views::MenuItemView>(submenu->children()[6]);
  ASSERT_NE(more_tools_header, nullptr);
  EXPECT_EQ(more_tools_header->title(),
            l10n_util::GetStringUTF16(IDS_APP_MENU_MORE_TOOLS_HEADER));

  // Existing items follow the "More tools" header.
  EXPECT_NE(more_tools->GetMenuItemByID(kActionDevTools), nullptr);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuWithSearchTest, SearchBarEnabledWithFeatureFlag) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  AppMenuSearchBarView* search_bar = menu.search_bar_for_testing();
  ASSERT_NE(search_bar, nullptr);

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);
  ASSERT_TRUE(root->HasSubmenu());

  const auto* provider = ChromeLayoutProvider::Get();

  // Search bar is hosted inside the first MenuItemView of submenu.
  views::MenuItemView* search_item = root->GetSubmenu()->GetMenuItemAt(0);
  ASSERT_NE(search_item, nullptr);
  ASSERT_EQ(search_item->children().size(), 1u);
  EXPECT_EQ(search_item->children()[0], search_bar);
  EXPECT_EQ(search_item->GetTopMargin(), 0);

  views::Textfield* search_field = GetSearchField(search_bar);
  const gfx::Insets* search_field_margins =
      search_field->GetProperty(views::kMarginsKey);
  ASSERT_TRUE(search_field_margins);
  EXPECT_EQ(
      *search_field_margins,
      provider->GetInsetsMetric(INSETS_ACTION_APP_MENU_SEARCH_BAR_MARGIN));
  EXPECT_EQ(*search_field_margins, gfx::Insets::VH(7, 12));
  EXPECT_EQ(search_field->height(), 28);

  // The separator below the search field spans the full width of the menu,
  // while the search field is inset by its horizontal margins.
  views::Separator* separator = GetSeparator(search_bar);
  ASSERT_TRUE(separator);
  EXPECT_EQ(separator->GetOrientation(),
            views::Separator::Orientation::kHorizontal);
  EXPECT_EQ(separator->GetColorId(), kColorAppMenuSeparator);
  const gfx::Insets* separator_margins =
      separator->GetProperty(views::kMarginsKey);
  ASSERT_TRUE(separator_margins);
  EXPECT_EQ(*separator_margins,
            gfx::Insets::TLBR(
                0, 0,
                provider->GetDistanceMetric(
                    DISTANCE_ACTION_APP_MENU_SEARCH_SEPARATOR_BOTTOM_MARGIN),
                0));
  EXPECT_EQ(*separator_margins, gfx::Insets::TLBR(0, 0, 8, 0));
  const int menu_width = root->GetSubmenu()->width();
  EXPECT_GT(menu_width, 0);
  EXPECT_EQ(separator->width(), menu_width);
  EXPECT_EQ(search_field->width(), menu_width - search_field_margins->width());
  EXPECT_EQ(separator->y() - search_field->bounds().bottom(),
            search_field_margins->bottom());
  EXPECT_EQ(separator->y(), 42);
  views::MenuScrollViewContainer* const container =
      root->GetSubmenu()->GetScrollViewContainer();
  ASSERT_TRUE(container);
  EXPECT_EQ(separator->GetBoundsInScreen().y() -
                (container->GetBoundsInScreen().y() +
                 container->outside_border_insets().top()),
            42);

  // The block section item follows the search bar and has 0dp top margin. Its
  // block view adds a top margin so that it sits 10dp below the separator.
  views::MenuItemView* block_item = root->GetSubmenu()->GetMenuItemAt(1);
  ASSERT_NE(block_item, nullptr);
  EXPECT_EQ(block_item->GetInsets(), gfx::Insets());
  EXPECT_EQ(block_item->GetTopMargin(), 0);
  ASSERT_EQ(block_item->children().size(), 1u);
  auto* block_view =
      views::AsViewClass<AppMenuBlockView>(block_item->children()[0]);
  ASSERT_TRUE(block_view);
  const gfx::Insets* block_margins =
      block_view->GetProperty(views::kMarginsKey);
  ASSERT_TRUE(block_margins);
  gfx::Insets expected_block_margins =
      provider->GetInsetsMetric(INSETS_ACTION_APP_MENU_BLOCK_MARGIN);
  expected_block_margins.set_top(
      expected_block_margins.top() +
      provider->GetDistanceMetric(
          DISTANCE_ACTION_APP_MENU_SEARCH_BLOCK_MARGIN));
  EXPECT_EQ(*block_margins, expected_block_margins);
  EXPECT_EQ(*block_margins, gfx::Insets::TLBR(2, 12, 10, 12));
  EXPECT_EQ(block_view->GetBoundsInScreen().y() -
                separator->GetBoundsInScreen().bottom(),
            10);
#if !BUILDFLAG(IS_CHROMEOS)
  views::MenuItemView* profile_item =
      root->GetMenuItemByID(kActionProfileSubmenu);
  ASSERT_TRUE(profile_item);
  EXPECT_EQ(profile_item->GetBoundsInScreen().y() -
                block_view->GetBoundsInScreen().bottom(),
            10);
#endif

  // Check initial empty state.
  views::View* icon = GetSearchIcon(search_bar);
  ASSERT_NE(icon, nullptr);

  EXPECT_TRUE(search_bar->GetText().empty());
  EXPECT_EQ(search_field->GetPlaceholderText(),
            l10n_util::GetStringUTF16(IDS_APP_MENU_SEARCH_PLACEHOLDER));
  EXPECT_EQ(search_field->GetPlaceholderText(),
            u"Search Chrome features and actions");
  EXPECT_EQ(search_field->placeholder_text_color_id(),
            ui::kColorTextfieldForegroundPlaceholder);
  EXPECT_TRUE(icon->GetVisible());

  // Verify empty border with insets and background is transparent.
  ASSERT_NE(search_field->GetBorder(), nullptr);
  int icon_size =
      provider->GetDistanceMetric(DISTANCE_ACTION_APP_MENU_DEFAULT_ICON_SIZE);
  int icon_padding = 12;
  int icon_text_spacing = provider->GetDistanceMetric(
      DISTANCE_ACTION_APP_MENU_SEARCH_ICON_TEXT_SPACING);
  int horizontal_inset = icon_padding + icon_size + icon_text_spacing;
  EXPECT_EQ(search_field->GetBorder()->GetInsets(),
            gfx::Insets::VH(6, horizontal_inset));
  EXPECT_EQ(search_field->GetBackgroundColor(), SK_ColorTRANSPARENT);

  // Verify inkdrop is enabled on the search field.
  EXPECT_EQ(views::InkDrop::Get(search_field)->GetMode(),
            views::InkDropHost::InkDropMode::ON);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuWithSearchTest,
       FullWidthDividersMatchTonalOutlineInLightAndDarkModes) {
#if !BUILDFLAG(IS_CHROMEOS)
  policy::ScopedManagementServiceOverrideForTesting profile_management(
      policy::ManagementServiceFactory::GetForProfile(profile_.get()),
      policy::EnterpriseManagementAuthority::DOMAIN_LOCAL);
#endif

  for (const auto color_mode : {ui::ColorProviderKey::ColorMode::kLight,
                                ui::ColorProviderKey::ColorMode::kDark}) {
    SCOPED_TRACE(color_mode == ui::ColorProviderKey::ColorMode::kDark
                     ? "dark"
                     : "light");
    widget_->SetColorModeOverride(color_mode);

    base::MockCallback<base::RepeatingClosure> on_menu_closed;
    ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
    menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
    ASSERT_TRUE(menu.IsShowing());

    views::MenuItemView* root = menu.root_menu_item_for_testing();
    ASSERT_TRUE(root);
    views::SubmenuView* submenu = root->GetSubmenu();
    ASSERT_TRUE(submenu);
    const ui::ColorProvider* color_provider = submenu->GetColorProvider();
    ASSERT_TRUE(color_provider);

    const SkColor tonal_outline =
        color_provider->GetColor(ui::kColorSysTonalOutline);
    EXPECT_NE(tonal_outline, gfx::kPlaceholderColor);
    EXPECT_EQ(color_provider->GetColor(kColorAppMenuBlockButtonBorder),
              tonal_outline);

    views::Separator* search_separator =
        GetSeparator(menu.search_bar_for_testing());
    ASSERT_TRUE(search_separator);
    EXPECT_EQ(search_separator->GetColorId(), kColorAppMenuSeparator);
    EXPECT_EQ(color_provider->GetColor(search_separator->GetColorId()),
              tonal_outline);

#if !BUILDFLAG(IS_CHROMEOS)
    views::MenuItemView* footer_item =
        submenu->GetMenuItemAt(submenu->GetMenuItems().size() - 1);
    ASSERT_TRUE(footer_item);
    auto* footer_view =
        views::AsViewClass<AppMenuFooterView>(footer_item->children()[0]);
    ASSERT_TRUE(footer_view);
    views::Separator* footer_separator = footer_view->separator_for_testing();
    ASSERT_TRUE(footer_separator);
    EXPECT_EQ(footer_separator->GetColorId(), kColorAppMenuSeparator);
    EXPECT_EQ(color_provider->GetColor(footer_separator->GetColorId()),
              tonal_outline);
#endif

    if (color_mode == ui::ColorProviderKey::ColorMode::kDark) {
      EXPECT_NE(color_provider->GetColor(search_separator->GetColorId()),
                color_provider->GetColor(ui::kColorMenuSeparator));
    }

    EXPECT_CALL(on_menu_closed, Run()).Times(1);
    menu.CloseMenu();
  }
}

TEST_F(ActionAppMenuWithSearchTest,
       ClearItemsBelowSearchBarPreservesSearchBar) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);
  views::SubmenuView* submenu = root->GetSubmenu();
  ASSERT_TRUE(submenu);

  AppMenuSearchBarView* search_bar = menu.search_bar_for_testing();
  ASSERT_NE(search_bar, nullptr);
  views::MenuItemView* search_item = submenu->GetMenuItemAt(0);
  ASSERT_NE(search_item, nullptr);
  ASSERT_GT(submenu->GetMenuItems().size(), 1u);
  ASSERT_NE(menu.GetLabelFontList(kActionPrint), nullptr);

  menu.ClearItemsBelowSearchBarForTesting();
  root->ChildrenChanged();

  // The search bar row is the same view object, not a rebuilt copy, and it is
  // the only one left.
  ASSERT_EQ(submenu->GetMenuItems().size(), 1u);
  EXPECT_EQ(submenu->GetMenuItemAt(0), search_item);
  EXPECT_EQ(menu.search_bar_for_testing(), search_bar);
  ASSERT_EQ(search_item->children().size(), 1u);
  EXPECT_EQ(search_item->children()[0], search_bar);
  // The removed rows' command mappings are gone too.
  EXPECT_EQ(menu.GetLabelFontList(kActionPrint), nullptr);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuWithSearchTest, ClearItemsBelowSearchBarKeepsNotification) {
  if (!browser_defaults::kShowUpgradeMenuItem) {
    GTEST_SKIP() << "Upgrade menu item is not supported on this platform.";
  }

  actions::ActionItem* upgrade_action =
      actions::ActionManager::Get().FindAction(
          kActionUpgradeDialog, browser_actions_->root_action_item());
  ASSERT_NE(upgrade_action, nullptr);
  upgrade_action->SetVisible(true);

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);
  views::SubmenuView* submenu = root->GetSubmenu();
  ASSERT_TRUE(submenu);

  views::MenuItemView* upgrade_item =
      root->GetMenuItemByID(kActionUpgradeDialog);
  ASSERT_NE(upgrade_item, nullptr);
  ASSERT_NE(menu.GetLabelFontList(kActionUpgradeDialog), nullptr);

  menu.ClearItemsBelowSearchBarForTesting();
  root->ChildrenChanged();

  // The notification row above the search bar stays, along with its command
  // mapping. Nothing is left below the search bar row.
  EXPECT_EQ(root->GetMenuItemByID(kActionUpgradeDialog), upgrade_item);
  EXPECT_NE(menu.GetLabelFontList(kActionUpgradeDialog), nullptr);
  EXPECT_EQ(submenu->GetMenuItems().back(),
            menu.search_bar_for_testing()->parent());

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuWithSearchTest, SearchBarSpacingUniformBelowNotification) {
  if (!browser_defaults::kShowUpgradeMenuItem) {
    GTEST_SKIP() << "Upgrade menu item is not supported on this platform.";
  }

  actions::ActionItem* upgrade_action =
      actions::ActionManager::Get().FindAction(
          kActionUpgradeDialog, browser_actions_->root_action_item());
  ASSERT_NE(upgrade_action, nullptr);
  upgrade_action->SetVisible(true);

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);
  views::MenuItemView* upgrade_item =
      root->GetMenuItemByID(kActionUpgradeDialog);
  ASSERT_NE(upgrade_item, nullptr);

  AppMenuSearchBarView* search_bar = menu.search_bar_for_testing();
  ASSERT_NE(search_bar, nullptr);
  views::Textfield* search_field = GetSearchField(search_bar);
  ASSERT_NE(search_field, nullptr);
  views::Separator* separator = GetSeparator(search_bar);
  ASSERT_NE(separator, nullptr);

  // With symmetric search bar margins
  // (`INSETS_ACTION_APP_MENU_SEARCH_BAR_MARGIN`), the gap between the
  // notification row and the search field matches the gap between the search
  // field and the divider below it, and the notification row keeps the menu's
  // top border inset.
  views::MenuScrollViewContainer* const container =
      root->GetSubmenu()->GetScrollViewContainer();
  ASSERT_TRUE(container);
  EXPECT_GT(upgrade_item->GetBoundsInScreen().y(),
            container->GetBoundsInScreen().y() +
                container->outside_border_insets().top());
  const int gap_above_search_field = search_field->GetBoundsInScreen().y() -
                                     upgrade_item->GetBoundsInScreen().bottom();
  const int gap_below_search_field = separator->GetBoundsInScreen().y() -
                                     search_field->GetBoundsInScreen().bottom();
  EXPECT_EQ(gap_above_search_field, gap_below_search_field);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuWithSearchTest, ShortSearchQueryKeepsNormalMenu) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  AppMenuSearchBarView* search_bar = menu.search_bar_for_testing();
  ASSERT_NE(search_bar, nullptr);
  const size_t row_count = root->GetSubmenu()->children().size();

  // One character is too short to search, so the menu is left as it is.
  search_bar->SetText(u"P");

  EXPECT_EQ(root->GetSubmenu()->children().size(), row_count);
  EXPECT_TRUE(GetSearchIcon(search_bar)->GetVisible());

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuWithSearchTest, SearchQueryShowsOnlyResults) {
  actions::ActionItem* downloads_action =
      actions::ActionManager::Get().FindAction(
          kActionShowDownloadsPage, browser_actions_->root_action_item());
  ASSERT_NE(downloads_action, nullptr);
  downloads_action->SetImage(
      ui::ImageModel::FromVectorIcon(kRocketLaunchIcon, ui::kColorIcon));

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  AppMenuSearchBarView* search_bar = menu.search_bar_for_testing();
  ASSERT_NE(search_bar, nullptr);
  // The search row is pinned in the header container, outside the SubmenuView.
  views::View* const search_row = search_bar->parent();
  views::View* const search_row_parent = search_row->parent();
  views::Textfield* search_field = GetSearchField(search_bar);
  ASSERT_NE(search_field, nullptr);
  const std::optional<size_t> search_row_index =
      search_row_parent->GetIndexOf(search_row);
  ASSERT_TRUE(search_row_index.has_value());
  ASSERT_NE(root->GetMenuItemByID(kActionPrint), nullptr);

  search_field->RequestFocus();
  ASSERT_TRUE(search_field->HasFocus());
  search_bar->SetText(u"Downloads");

  EXPECT_EQ(menu.search_bar_for_testing(), search_bar);
  EXPECT_TRUE(search_field->HasFocus());
  EXPECT_EQ(search_row->parent(), search_row_parent);
  EXPECT_EQ(search_row_parent->GetIndexOf(search_row), search_row_index);
  views::MenuItemView* result = root->GetMenuItemByID(kActionShowDownloadsPage);
  ASSERT_NE(result, nullptr);
  EXPECT_EQ(root->GetMenuItemByID(kActionPrint), nullptr);
  EXPECT_TRUE(GetSearchIcon(search_bar)->GetVisible());

  // Results are flat, full-width rows: no card insets, one line is kMedium.
  const auto* provider = ChromeLayoutProvider::Get();
  EXPECT_EQ(result->GetHighlightInsets(), gfx::Insets());
  EXPECT_EQ(result->height(), provider->GetDistanceMetric(
                                  DISTANCE_ACTION_APP_MENU_MEDIUM_ITEM_HEIGHT));
  // The title starts after the icon and the search results' wider gap, so the
  // row is as wide as that start, the title and the trailing padding.
  const views::SubmenuView* const results_submenu = root->GetSubmenu();
  const int title_start =
      results_submenu->content_start() +
      provider->GetDistanceMetric(DISTANCE_ACTION_APP_MENU_DEFAULT_ICON_SIZE) +
      provider->GetDistanceMetric(
          DISTANCE_ACTION_APP_MENU_SEARCH_ICON_LABEL_SPACING);
  EXPECT_EQ(
      result->GetDimensions().standard_width,
      title_start +
          gfx::GetStringWidth(result->title(),
                              *menu.GetLabelFontList(result->GetCommand())) +
          results_submenu->trailing_padding());

  // The matched text is highlighted and not treated as a mnemonic.
  EXPECT_EQ(result->title(), u"Downloads");
  EXPECT_THAT(result->highlight_ranges(),
              testing::ElementsAre(gfx::Range(0, 9)));
  EXPECT_FALSE(result->may_have_mnemonics());

  // The title and highlight overrides are kept when the bound action changes.
  downloads_action->SetText(u"Changed");
  EXPECT_EQ(result->title(), u"Downloads");
  EXPECT_THAT(result->highlight_ranges(),
              testing::ElementsAre(gfx::Range(0, 9)));

  // Clicking a result runs its action.
  EXPECT_CALL(mock_action_invoked_,
              Call(kActionShowDownloadsPage, testing::_, testing::_))
      .Times(1);
  menu.ExecuteCommand(kActionShowDownloadsPage, /*mouse_event_flags=*/0);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
  EXPECT_FALSE(menu.IsShowing());
  EXPECT_EQ(menu.search_controller_for_testing(), nullptr);
}

TEST_F(ActionAppMenuWithSearchTest, ZoomSearchResultPersistsMenu) {
#if BUILDFLAG(IS_MAC)
  // Accepting a menu item on Mac plays a closure animation before the menu
  // actually closes; skip it so WaitForMenuClosureAnimation() below suffices.
  views::MenuClosureAnimationMac::ScopedDisableAnimationsForTesting
      disable_closure_animations;
#endif
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  AppMenuSearchBarView* search_bar = menu.search_bar_for_testing();
  ASSERT_NE(search_bar, nullptr);

  search_bar->SetText(u"Zoom In");
  views::MenuItemView* zoom_in_item = root->GetMenuItemByID(kActionZoomPlus);
  ASSERT_NE(zoom_in_item, nullptr);

  EXPECT_CALL(on_menu_closed, Run()).Times(0);
  EXPECT_CALL(mock_action_invoked_,
              Call(kActionZoomPlus, testing::_, testing::_))
      .Times(2);
  ActivateMenuItemWithEnter(zoom_in_item);
  EXPECT_TRUE(menu.IsShowing());
  ActivateMenuItemWithEnter(zoom_in_item);
  EXPECT_TRUE(menu.IsShowing());
  EXPECT_EQ(root->GetMenuItemByID(kActionZoomPlus), zoom_in_item);
  testing::Mock::VerifyAndClearExpectations(&on_menu_closed);

  // Regression guard: a non-zoom result still closes the menu on activation.
  search_bar->SetText(u"Print");
  views::MenuItemView* print_item = root->GetMenuItemByID(kActionPrint);
  ASSERT_NE(print_item, nullptr);

  EXPECT_CALL(mock_action_invoked_, Call(kActionPrint, testing::_, testing::_))
      .Times(1);
  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  ActivateMenuItemWithEnter(print_item);
  views::test::WaitForMenuClosureAnimation();
  EXPECT_FALSE(menu.IsShowing());
}

TEST_F(ActionAppMenuWithSearchTest, SearchBarArrowNavigation) {
  // These steps cover wrapping between the top and bottom items, which macOS
  // turns off by default.
  base::AutoReset<bool> enable_wrap(
      &const_cast<views::MenuConfig&>(views::MenuConfig::instance())
           .arrow_key_selection_wraps,
      true);
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  AppMenuSearchBarView* search_bar = menu.search_bar_for_testing();
  ASSERT_NE(search_bar, nullptr);
  views::Textfield* search_field = GetSearchField(search_bar);
  ASSERT_NE(search_field, nullptr);

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);
  views::MenuController* controller = root->GetMenuController();
  ASSERT_TRUE(controller);
  views::SubmenuView* submenu = root->GetSubmenu();
  ASSERT_TRUE(submenu);
  views::MenuItemView* search_item = submenu->GetMenuItemAt(0);
  ASSERT_NE(search_item, nullptr);

  // When the menu opens, the search field is not focused and no child menu item
  // is selected.
  EXPECT_FALSE(search_field->HasFocus());
  EXPECT_FALSE(controller->HasFocusedTextfield());
  EXPECT_EQ(controller->GetSelectedMenuItem(), root);

  // Pressing Down arrow focuses the search field first.
  ui::KeyEvent down_event1(ui::EventType::kKeyPressed, ui::VKEY_DOWN,
                           ui::EF_NONE);
  controller->OnWillDispatchKeyEvent(&down_event1);
  EXPECT_TRUE(search_field->HasFocus());
  EXPECT_TRUE(controller->HasFocusedTextfield());
  EXPECT_EQ(controller->GetSelectedMenuItem(), search_item);

  // Pressing Down arrow again blurs the search field and selects the first menu
  // item below the search bar (the block section item).
  views::MenuItemView* block_item = submenu->GetMenuItemAt(1);
  ASSERT_NE(block_item, nullptr);
  ui::KeyEvent down_event2(ui::EventType::kKeyPressed, ui::VKEY_DOWN,
                           ui::EF_NONE);
  controller->OnWillDispatchKeyEvent(&down_event2);
  EXPECT_FALSE(search_field->HasFocus());
  EXPECT_FALSE(controller->HasFocusedTextfield());
  EXPECT_EQ(controller->GetSelectedMenuItem(), block_item);

  // Pressing Up arrow from the first menu item below the search bar re-focuses
  // the search field.
  ui::KeyEvent up_event1(ui::EventType::kKeyPressed, ui::VKEY_UP, ui::EF_NONE);
  controller->OnWillDispatchKeyEvent(&up_event1);
  EXPECT_TRUE(search_field->HasFocus());
  EXPECT_TRUE(controller->HasFocusedTextfield());
  EXPECT_EQ(controller->GetSelectedMenuItem(), search_item);

  // Pressing Up arrow again from the search field wraps around to the bottom
  // menu item (the footer item).
  views::MenuItemView* footer_item =
      submenu->GetMenuItemAt(submenu->GetMenuItems().size() - 1);
  ASSERT_NE(footer_item, nullptr);
  ui::KeyEvent up_event2(ui::EventType::kKeyPressed, ui::VKEY_UP, ui::EF_NONE);
  controller->OnWillDispatchKeyEvent(&up_event2);
  EXPECT_FALSE(search_field->HasFocus());
  EXPECT_FALSE(controller->HasFocusedTextfield());
  EXPECT_EQ(controller->GetSelectedMenuItem(), footer_item);

  // Pressing Down arrow from the bottom menu item wraps back to the top and
  // focuses the search field.
  ui::KeyEvent down_event3(ui::EventType::kKeyPressed, ui::VKEY_DOWN,
                           ui::EF_NONE);
  controller->OnWillDispatchKeyEvent(&down_event3);
  EXPECT_TRUE(search_field->HasFocus());
  EXPECT_TRUE(controller->HasFocusedTextfield());
  EXPECT_EQ(controller->GetSelectedMenuItem(), search_item);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(ActionAppMenuWithSearchTest,
       SearchBarUpArrowNavigationThroughNotificationWrapsToBottom) {
  if (!browser_defaults::kShowUpgradeMenuItem) {
    GTEST_SKIP() << "Upgrade menu item is not supported on this platform.";
  }
  // These steps cover wrapping between the top and bottom items, which macOS
  // turns off by default.
  base::AutoReset<bool> enable_wrap(
      &const_cast<views::MenuConfig&>(views::MenuConfig::instance())
           .arrow_key_selection_wraps,
      true);

  actions::ActionItem* upgrade_action =
      actions::ActionManager::Get().FindAction(
          kActionUpgradeDialog, browser_actions_->root_action_item());
  ASSERT_NE(upgrade_action, nullptr);
  upgrade_action->SetVisible(true);

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  AppMenuSearchBarView* search_bar = menu.search_bar_for_testing();
  ASSERT_NE(search_bar, nullptr);
  views::Textfield* search_field = GetSearchField(search_bar);
  ASSERT_NE(search_field, nullptr);

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);
  views::MenuController* controller = root->GetMenuController();
  ASSERT_TRUE(controller);
  views::SubmenuView* submenu = root->GetSubmenu();
  ASSERT_TRUE(submenu);

  views::MenuItemView* upgrade_item = submenu->GetMenuItemAt(0);
  views::MenuItemView* search_item = submenu->GetMenuItemAt(1);
  views::MenuItemView* block_item = submenu->GetMenuItemAt(2);
  views::MenuItemView* footer_item =
      submenu->GetMenuItemAt(submenu->GetMenuItems().size() - 1);
  ASSERT_NE(upgrade_item, nullptr);
  ASSERT_NE(search_item, nullptr);
  ASSERT_NE(block_item, nullptr);
  ASSERT_NE(footer_item, nullptr);

  // First Down arrow selects the top notification item (index 0).
  ui::KeyEvent down_event1(ui::EventType::kKeyPressed, ui::VKEY_DOWN,
                           ui::EF_NONE);
  controller->OnWillDispatchKeyEvent(&down_event1);
  EXPECT_FALSE(search_field->HasFocus());
  EXPECT_EQ(controller->GetSelectedMenuItem(), upgrade_item);

  // Second Down arrow focuses the search field (index 1).
  ui::KeyEvent down_event2(ui::EventType::kKeyPressed, ui::VKEY_DOWN,
                           ui::EF_NONE);
  controller->OnWillDispatchKeyEvent(&down_event2);
  EXPECT_TRUE(search_field->HasFocus());
  EXPECT_TRUE(controller->HasFocusedTextfield());
  EXPECT_EQ(controller->GetSelectedMenuItem(), search_item);

  // Third Down arrow selects the block item below the search bar (index 2).
  ui::KeyEvent down_event3(ui::EventType::kKeyPressed, ui::VKEY_DOWN,
                           ui::EF_NONE);
  controller->OnWillDispatchKeyEvent(&down_event3);
  EXPECT_FALSE(search_field->HasFocus());
  EXPECT_FALSE(controller->HasFocusedTextfield());
  EXPECT_EQ(controller->GetSelectedMenuItem(), block_item);

  // Up arrow from the block item moves back to the search field.
  ui::KeyEvent up_event1(ui::EventType::kKeyPressed, ui::VKEY_UP, ui::EF_NONE);
  controller->OnWillDispatchKeyEvent(&up_event1);
  EXPECT_TRUE(search_field->HasFocus());
  EXPECT_TRUE(controller->HasFocusedTextfield());
  EXPECT_EQ(controller->GetSelectedMenuItem(), search_item);

  // Up arrow from the search field selects the notification item above it.
  ui::KeyEvent up_event2(ui::EventType::kKeyPressed, ui::VKEY_UP, ui::EF_NONE);
  controller->OnWillDispatchKeyEvent(&up_event2);
  EXPECT_FALSE(search_field->HasFocus());
  EXPECT_FALSE(controller->HasFocusedTextfield());
  EXPECT_EQ(controller->GetSelectedMenuItem(), upgrade_item);

  // Up arrow from the top notification item wraps around to the bottom footer.
  ui::KeyEvent up_event3(ui::EventType::kKeyPressed, ui::VKEY_UP, ui::EF_NONE);
  controller->OnWillDispatchKeyEvent(&up_event3);
  EXPECT_FALSE(search_field->HasFocus());
  EXPECT_EQ(controller->GetSelectedMenuItem(), footer_item);

  // Down arrow from the bottom footer wraps back to the top notification item.
  ui::KeyEvent down_event4(ui::EventType::kKeyPressed, ui::VKEY_DOWN,
                           ui::EF_NONE);
  controller->OnWillDispatchKeyEvent(&down_event4);
  EXPECT_FALSE(search_field->HasFocus());
  EXPECT_EQ(controller->GetSelectedMenuItem(), upgrade_item);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}
#endif

TEST_F(ActionAppMenuWithSearchTest, ZoomSearchResultsShowLiveZoomPercent) {
  SetZoomSecondaryText(u"Zoom - 100%");
  ActionAppMenu menu(&mock_window_interface_, base::DoNothing());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());
  menu.search_bar_for_testing()->SetText(u"Zoom");

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  views::MenuItemView* zoom_in = root->GetMenuItemByID(kActionZoomPlus);
  views::MenuItemView* zoom_out = root->GetMenuItemByID(kActionZoomMinus);
  views::MenuItemView* fullscreen = root->GetMenuItemByID(kActionFullscreen);
  ASSERT_TRUE(zoom_in && zoom_out && fullscreen);
  views::test::AXEventCounter ax_counter(views::AXUpdateNotifier::Get());

  // The action's secondary text replaces the breadcrumb on the zoom in/out
  // rows only, and is exposed to screen readers as the description.
  EXPECT_EQ(zoom_in->secondary_title(), u"Zoom - 100%");
  EXPECT_EQ(zoom_out->secondary_title(), u"Zoom - 100%");
  EXPECT_EQ(fullscreen->secondary_title(), u"Zoom");
  EXPECT_EQ(zoom_in->GetViewAccessibility().GetCachedDescription(),
            u"Zoom - 100%");
  EXPECT_EQ(fullscreen->GetViewAccessibility().GetCachedDescription(), u"Zoom");

  SetZoomSecondaryText(u"Zoom - 110%");
  EXPECT_EQ(zoom_in->secondary_title(), u"Zoom - 110%");
  EXPECT_EQ(zoom_out->secondary_title(), u"Zoom - 110%");
  ASSERT_EQ(root->GetMenuItemByID(kActionZoomPlus), zoom_in);
  EXPECT_TRUE(menu.IsShowing());
  EXPECT_EQ(ax_counter.GetCount(ax::mojom::Event::kAlert), 0);

  views::MenuController* controller = zoom_in->GetMenuController();
  ASSERT_TRUE(controller);
  controller->SelectItemAndOpenSubmenu(zoom_in);
  SetZoomSecondaryText(u"Zoom - 125%");
  EXPECT_EQ(zoom_in->secondary_title(), u"Zoom - 125%");
  EXPECT_EQ(zoom_in->GetViewAccessibility().GetCachedDescription(),
            u"Zoom - 125%");
  EXPECT_EQ(controller->GetSelectedMenuItem(), zoom_in);
#if !BUILDFLAG(IS_MAC)
  // On Mac, AnnounceAlert() goes through NSAccessibility, not Event::kAlert.
  EXPECT_EQ(ax_counter.GetCount(ax::mojom::Event::kAlert), 1);
  SetZoomSecondaryText(u"Zoom - 125%");
  EXPECT_EQ(ax_counter.GetCount(ax::mojom::Event::kAlert), 1);
#endif

  // Clearing falls back to the breadcrumb, without announcing.
  SetZoomSecondaryText(u"");
  EXPECT_EQ(zoom_in->secondary_title(), u"Zoom");
  EXPECT_EQ(zoom_in->GetViewAccessibility().GetCachedDescription(), u"Zoom");
#if !BUILDFLAG(IS_MAC)
  EXPECT_EQ(ax_counter.GetCount(ax::mojom::Event::kAlert), 1);
#endif
  SetZoomSecondaryText(u"Zoom - 100%");
  EXPECT_EQ(zoom_in->secondary_title(), u"Zoom - 100%");

  menu.CloseMenu();
}

TEST_F(ActionAppMenuWithSearchTest,
       SearchQueryWithoutMatchesShowsNoResultsRow) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::SubmenuView* submenu = menu.root_menu_item_for_testing()->GetSubmenu();
  AppMenuSearchBarView* search_bar = menu.search_bar_for_testing();
  ASSERT_NE(search_bar, nullptr);
  // The search row is pinned in the header container, outside the SubmenuView.
  views::View* const search_row = search_bar->parent();
  views::View* const search_row_parent = search_row->parent();
  const std::optional<size_t> search_row_index =
      search_row_parent->GetIndexOf(search_row);
  ASSERT_TRUE(search_row_index.has_value());

  search_bar->SetText(u"qzxjqzxj");

  // A "No results" row, followed by a divider and the "Search in settings" row,
  // are the only scrollable rows.
  EXPECT_EQ(search_row->parent(), search_row_parent);
  EXPECT_EQ(search_row_parent->GetIndexOf(search_row), search_row_index);
  ASSERT_EQ(submenu->children().size(), 3u);
  auto* const no_results_item =
      views::AsViewClass<views::MenuItemView>(submenu->children()[0]);
  ASSERT_NE(no_results_item, nullptr);
  EXPECT_EQ(no_results_item->title(),
            l10n_util::GetStringUTF16(IDS_SEARCH_NO_RESULTS));
  EXPECT_FALSE(no_results_item->GetEnabled());
  EXPECT_NE(views::AsViewClass<views::MenuSeparator>(submenu->children()[1]),
            nullptr);
  auto* const settings_search_item =
      views::AsViewClass<views::MenuItemView>(submenu->children()[2]);
  ASSERT_NE(settings_search_item, nullptr);
  EXPECT_EQ(
      settings_search_item->title(),
      l10n_util::GetStringFUTF16(IDS_APP_MENU_SEARCH_IN_SETTINGS, u"qzxjqzxj"));
  EXPECT_TRUE(settings_search_item->GetEnabled());
  EXPECT_TRUE(GetSearchIcon(search_bar)->GetVisible());

  const views::Separator* separator = GetSeparator(search_bar);
  ASSERT_NE(separator, nullptr);
  EXPECT_EQ(no_results_item->GetBoundsInScreen().y() -
                separator->GetBoundsInScreen().bottom(),
            8);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuWithSearchTest, ChangingSearchQueryReplacesResults) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  AppMenuSearchBarView* search_bar = menu.search_bar_for_testing();
  ASSERT_NE(search_bar, nullptr);
  // The search row is pinned in the header container, outside the SubmenuView.
  views::View* const search_row = search_bar->parent();
  views::View* const search_row_parent = search_row->parent();
  const std::optional<size_t> search_row_index =
      search_row_parent->GetIndexOf(search_row);
  ASSERT_TRUE(search_row_index.has_value());

  search_bar->SetText(u"Print");
  ASSERT_NE(root->GetMenuItemByID(kActionPrint), nullptr);
  ASSERT_EQ(root->GetMenuItemByID(kActionShowDownloadsPage), nullptr);

  search_bar->SetText(u"Downloads");
  EXPECT_EQ(root->GetMenuItemByID(kActionPrint), nullptr);
  EXPECT_NE(root->GetMenuItemByID(kActionShowDownloadsPage), nullptr);
  EXPECT_EQ(search_row->parent(), search_row_parent);
  EXPECT_EQ(search_row_parent->GetIndexOf(search_row), search_row_index);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuWithSearchTest, SearchResultsPreserveCheckableItems) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      ntp_features::kNtpSimplificationBookmarkBar);

  actions::ActionItem* always_show_action =
      actions::ActionManager::Get().FindAction(
          kActionBookmarkBarSubmenuAlwaysShow,
          browser_actions_->root_action_item());
  ASSERT_NE(always_show_action, nullptr);
  always_show_action->SetChecked(true);
  always_show_action->SetImage(
      ui::ImageModel::FromVectorIcon(kRocketLaunchIcon, ui::kColorIcon));

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  AppMenuSearchBarView* search_bar = menu.search_bar_for_testing();
  ASSERT_NE(search_bar, nullptr);

  // The bookmark bar visibility rows are checkbox items in the normal menu,
  // and stay checkbox items bound to their action's checked state in search.
  search_bar->SetText(u"Always");

  views::MenuItemView* always_show =
      root->GetMenuItemByID(kActionBookmarkBarSubmenuAlwaysShow);
  ASSERT_NE(always_show, nullptr);
  EXPECT_EQ(always_show->GetType(), views::MenuItemView::Type::kCheckbox);
  EXPECT_TRUE(menu.IsItemChecked(kActionBookmarkBarSubmenuAlwaysShow));
  EXPECT_EQ(always_show->GetViewAccessibility().GetCheckedState(),
            ax::mojom::CheckedState::kTrue);

  // The row carries a breadcrumb, so it is a two-line, kExpanded flat row.
  ASSERT_FALSE(always_show->secondary_title().empty());
  EXPECT_EQ(always_show->GetHighlightInsets(), gfx::Insets());
  const int expected_margin =
      (ChromeLayoutProvider::Get()->GetDistanceMetric(
           DISTANCE_ACTION_APP_MENU_EXPANDED_ITEM_HEIGHT) -
       always_show->GetLabelTextHeight()) /
      2;
  EXPECT_EQ(always_show->GetTopMargin(), expected_margin);
  EXPECT_EQ(always_show->GetBottomMargin(), expected_margin);
  EXPECT_EQ(menu.GetSecondaryLabelFontList(always_show->GetCommand()),
            &views::TypographyProvider::Get().GetFont(
                views::style::CONTEXT_LABEL, views::style::STYLE_BODY_5));
  // The icon sits on the title line, not in the middle of the two lines.
  views::ImageView* const icon_view = always_show->icon_view();
  ASSERT_NE(icon_view, nullptr);
  const int title_height =
      menu.GetLabelFontList(always_show->GetCommand())->GetHeight();
  EXPECT_EQ(icon_view->y(),
            expected_margin + (title_height - icon_view->height()) / 2);
  EXPECT_LT(icon_view->y(), (always_show->height() - icon_view->height()) / 2);

  views::MenuItemView* always_hide =
      root->GetMenuItemByID(kActionBookmarkBarSubmenuAlwaysHide);
  ASSERT_NE(always_hide, nullptr);
  EXPECT_EQ(always_hide->GetType(), views::MenuItemView::Type::kCheckbox);
  EXPECT_FALSE(menu.IsItemChecked(kActionBookmarkBarSubmenuAlwaysHide));
  EXPECT_EQ(always_hide->GetViewAccessibility().GetCheckedState(),
            ax::mojom::CheckedState::kFalse);

  // The result row follows the checked state while the results are shown.
  always_show_action->SetChecked(false);
  EXPECT_FALSE(menu.IsItemChecked(kActionBookmarkBarSubmenuAlwaysShow));
  EXPECT_EQ(always_show->GetViewAccessibility().GetCheckedState(),
            ax::mojom::CheckedState::kFalse);

  // Non-checkable results stay plain items.
  search_bar->SetText(u"Downloads");
  views::MenuItemView* downloads =
      root->GetMenuItemByID(kActionShowDownloadsPage);
  ASSERT_NE(downloads, nullptr);
  EXPECT_EQ(downloads->GetType(), views::MenuItemView::Type::kNormal);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuWithSearchTest, ClearButtonRestoresNormalMenu) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  views::SubmenuView* submenu = root->GetSubmenu();
  AppMenuSearchBarView* search_bar = menu.search_bar_for_testing();
  ASSERT_NE(search_bar, nullptr);
  views::Textfield* search_field = GetSearchField(search_bar);
  ASSERT_NE(search_field, nullptr);
  const size_t row_count_at_open = submenu->children().size();

  search_field->RequestFocus();
  ASSERT_TRUE(search_field->HasFocus());
  views::Button* clear_button = GetClearButton(search_bar);
  ASSERT_NE(clear_button, nullptr);
  EXPECT_FALSE(clear_button->GetVisible());

  search_bar->SetText(u"Downloads");
  ASSERT_TRUE(clear_button->GetVisible());
  ASSERT_FALSE(search_bar->GetText().empty());
  ASSERT_NE(root->GetMenuItemByID(kActionShowDownloadsPage), nullptr);
  ASSERT_EQ(root->GetMenuItemByID(kActionPrint), nullptr);
  EXPECT_TRUE(search_field->HasFocus());
  EXPECT_TRUE(GetSearchIcon(search_bar)->GetVisible());

  views::test::ButtonTestApi(clear_button).NotifyDefaultMouseClick();

  // The query and the previous results are gone, and the normal menu is back.
  EXPECT_TRUE(search_field->HasFocus());
  EXPECT_FALSE(clear_button->GetVisible());
  EXPECT_TRUE(GetSearchIcon(search_bar)->GetVisible());
  EXPECT_TRUE(search_bar->GetText().empty());
  EXPECT_EQ(submenu->children().size(), row_count_at_open);
  views::MenuItemView* print_item = root->GetMenuItemByID(kActionPrint);
  ASSERT_NE(print_item, nullptr);

  // Rows are card-styled again, not flat search rows.
  ASSERT_TRUE(print_item->GetMenuItemBackground().has_value());
  EXPECT_EQ(print_item->GetMenuItemBackground()->horizontal_margin,
            ChromeLayoutProvider::Get()->GetDistanceMetric(
                DISTANCE_ACTION_APP_MENU_CONTAINER_MARGIN));

  views::Separator* separator = GetSeparator(search_bar);
  ASSERT_TRUE(separator);
  AppMenuBlockView* block_view = GetBlockView(root);
  ASSERT_TRUE(block_view);
  EXPECT_EQ(block_view->GetBoundsInScreen().y() -
                separator->GetBoundsInScreen().bottom(),
            10);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

// Regression test for crbug.com/582788980: canceling search rebuilds the menu
// while it is open, so disabled items must keep their disabled icon color.
TEST_F(ActionAppMenuWithSearchTest,
       CancelSearchPreservesDisabledItemIconColor) {
  actions::ActionItem* translate_action =
      actions::ActionManager::Get().FindAction(
          kActionShowTranslate, browser_actions_->root_action_item());
  ASSERT_NE(translate_action, nullptr);
  translate_action->SetImage(
      ui::ImageModel::FromVectorIcon(kRocketLaunchIcon, ui::kColorIcon));
  translate_action->SetEnabled(false);

  actions::ActionItem* print_action = actions::ActionManager::Get().FindAction(
      kActionPrint, browser_actions_->root_action_item());
  ASSERT_NE(print_action, nullptr);
  print_action->SetImage(
      ui::ImageModel::FromVectorIcon(kRocketLaunchIcon, ui::kColorIcon));

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_NE(root, nullptr);
  const ui::ColorProvider* color_provider =
      root->GetSubmenu()->GetColorProvider();
  ASSERT_NE(color_provider, nullptr);
  const SkColor disabled_icon_color =
      color_provider->GetColor(ui::kColorMenuIconDisabled);
  const SkColor enabled_section_color =
      color_provider->GetColor(kColorAppMenuToolsAndActionsForeground);
  ASSERT_NE(disabled_icon_color, enabled_section_color);

  views::MenuItemView* translate_item =
      root->GetMenuItemByID(kActionShowTranslate);
  ASSERT_NE(translate_item, nullptr);
  ASSERT_FALSE(translate_item->GetEnabled());
  ASSERT_TRUE(translate_item->GetIcon().IsVectorIcon());
  EXPECT_EQ(translate_item->GetIcon().GetVectorIcon().color().ResolveToSkColor(
                color_provider),
            disabled_icon_color);

  AppMenuSearchBarView* search_bar = menu.search_bar_for_testing();
  ASSERT_NE(search_bar, nullptr);
  views::Textfield* search_field = GetSearchField(search_bar);
  ASSERT_NE(search_field, nullptr);
  search_field->RequestFocus();
  search_bar->SetText(u"Print");
  ASSERT_EQ(root->GetMenuItemByID(kActionShowTranslate), nullptr);
  ASSERT_NE(root->GetMenuItemByID(kActionPrint), nullptr);

  views::test::ButtonTestApi(GetClearButton(search_bar))
      .NotifyDefaultMouseClick();

  translate_item = root->GetMenuItemByID(kActionShowTranslate);
  ASSERT_NE(translate_item, nullptr);
  EXPECT_FALSE(translate_item->GetEnabled());
  EXPECT_EQ(menu.GetLabelColor(translate_item->GetCommand()), std::nullopt);
  ASSERT_TRUE(translate_item->GetIcon().IsVectorIcon());
  EXPECT_EQ(translate_item->GetIcon().GetVectorIcon().color().ResolveToSkColor(
                color_provider),
            disabled_icon_color);

  views::MenuItemView* print_item = root->GetMenuItemByID(kActionPrint);
  ASSERT_NE(print_item, nullptr);
  EXPECT_TRUE(print_item->GetEnabled());
  ASSERT_TRUE(print_item->GetIcon().IsVectorIcon());
  EXPECT_EQ(print_item->GetIcon().GetVectorIcon().color(),
            ui::ColorVariant(kColorAppMenuToolsAndActionsForeground));

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

// Every way of emptying the query restores the normal menu, not only the clear
// button.
TEST_F(ActionAppMenuWithSearchTest, EscapeAndDeletingQueryRestoreNormalMenu) {
  widget_->Show();
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  views::MenuController* controller = root->GetMenuController();
  ASSERT_NE(controller, nullptr);
  AppMenuSearchBarView* search_bar = menu.search_bar_for_testing();
  ASSERT_NE(search_bar, nullptr);
  GetSearchField(search_bar)->RequestFocus();
  ASSERT_TRUE(controller->HasFocusedTextfield());

  // Escape clears the query and restores the normal menu without closing it.
  search_bar->SetText(u"Downloads");
  ASSERT_EQ(root->GetMenuItemByID(kActionPrint), nullptr);
  ui::KeyEvent escape_event(ui::EventType::kKeyPressed, ui::VKEY_ESCAPE,
                            ui::EF_NONE);
  controller->OnWillDispatchKeyEvent(&escape_event);
  EXPECT_TRUE(menu.IsShowing());
  EXPECT_TRUE(search_bar->GetText().empty());
  EXPECT_NE(root->GetMenuItemByID(kActionPrint), nullptr);
  EXPECT_TRUE(GetSearchIcon(search_bar)->GetVisible());

  // Deleting the last characters of the query also restores the normal menu.
  // A query that is too short to search keeps the results until it is empty.
  search_bar->SetText(u"Do");
  ASSERT_EQ(root->GetMenuItemByID(kActionPrint), nullptr);
  ui::KeyEvent back_event(ui::EventType::kKeyPressed, ui::VKEY_BACK,
                          ui::EF_NONE);
  controller->OnWillDispatchKeyEvent(&back_event);
  ASSERT_EQ(search_bar->GetText(), u"D");
  EXPECT_EQ(root->GetMenuItemByID(kActionPrint), nullptr);
  controller->OnWillDispatchKeyEvent(&back_event);
  EXPECT_TRUE(search_bar->GetText().empty());
  EXPECT_NE(root->GetMenuItemByID(kActionPrint), nullptr);
  EXPECT_TRUE(GetSearchIcon(search_bar)->GetVisible());

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

// Counts how often the search field loses focus. The menu puts focus back on
// the field after a rebuild, so checking HasFocus() afterwards cannot tell
// whether it was blurred in between.
class SearchFieldBlurCounter : public views::FocusChangeListener {
 public:
  explicit SearchFieldBlurCounter(views::Textfield* search_field)
      : search_field_(search_field) {
    focus_observation_.Observe(search_field->GetFocusManager());
  }
  ~SearchFieldBlurCounter() override = default;

  int blur_count() const { return blur_count_; }

  // views::FocusChangeListener:
  void OnDidChangeFocus(views::View* focused_before,
                        views::View* focused_now) override {
    if (focused_before == search_field_ && focused_now != search_field_) {
      ++blur_count_;
    }
  }

 private:
  const raw_ptr<views::Textfield> search_field_;
  int blur_count_ = 0;
  base::ScopedObservation<views::FocusManager, views::FocusChangeListener>
      focus_observation_{this};
};

// Records whether a row for `kActionPrint` is added to the observed submenu.
// Only the full menu has that row, so it tells a rebuild of the full menu
// apart from a rebuild of the search results.
class FullMenuRowObserver : public views::ViewObserver {
 public:
  explicit FullMenuRowObserver(views::View* submenu) {
    observation_.Observe(submenu);
  }
  ~FullMenuRowObserver() override = default;

  bool full_menu_row_added() const { return full_menu_row_added_; }

  // views::ViewObserver:
  void OnChildViewAdded(views::View* observed_view,
                        views::View* child) override {
    auto* item = views::AsViewClass<views::MenuItemView>(child);
    if (item && item->GetCommand() == kActionPrint) {
      full_menu_row_added_ = true;
    }
  }

 private:
  bool full_menu_row_added_ = false;
  base::ScopedObservation<views::View, views::ViewObserver> observation_{this};
};

// Regression test: an IME composition (e.g. pinyin) in
// the search field must survive the menu rebuild that each query change
// triggers, and later composition updates and the commit must not rebuild the
// full menu on the way to the new results, which resized the menu for a frame.
TEST_F(ActionAppMenuWithSearchTest, ImeCompositionSurvivesSearchResultRebuild) {
  ActionAppMenu menu(&mock_window_interface_, base::DoNothing());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::Textfield* search_field =
      GetSearchField(menu.search_bar_for_testing());
  ASSERT_NE(search_field, nullptr);
  views::MenuItemView* root = menu.root_menu_item_for_testing();

  search_field->RequestFocus();
  ASSERT_TRUE(search_field->HasFocus());
  ui::InputMethod* input_method = search_field->GetInputMethod();
  ASSERT_NE(input_method, nullptr);
  ASSERT_EQ(input_method->GetTextInputClient(), search_field);

  SearchFieldBlurCounter counter(search_field);

  // The first pinyin letter is below the minimum query length, so the menu is
  // not rebuilt.
  ui::CompositionText composition;
  composition.text = u"n";
  search_field->SetCompositionText(composition);
  EXPECT_NE(root->GetMenuItemByID(kActionPrint), nullptr);
  EXPECT_EQ(counter.blur_count(), 0);

  // The second letter makes the query long enough to search, which rebuilds
  // the rows below the search bar. The IME must not be interrupted.
  composition.text = u"ni";
  search_field->SetCompositionText(composition);
  ASSERT_EQ(root->GetMenuItemByID(kActionPrint), nullptr);
  EXPECT_EQ(counter.blur_count(), 0);
  EXPECT_EQ(input_method->GetTextInputClient(), search_field);
  EXPECT_TRUE(search_field->HasCompositionText());

  // With results showing, updating the composition and committing it must go
  // straight to the new results, without the full menu in between.
  FullMenuRowObserver row_observer(root->GetSubmenu());
  composition.text = u"nih";
  search_field->SetCompositionText(composition);
  EXPECT_FALSE(row_observer.full_menu_row_added());
  EXPECT_EQ(root->GetMenuItemByID(kActionNewTab), nullptr);
  EXPECT_EQ(counter.blur_count(), 0);

  // Committing different text shows its results: "New Tab" is a result row
  // for "new", while the normal menu has it as a block button, not a row.
  search_field->InsertText(
      u"new",
      ui::TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  EXPECT_FALSE(row_observer.full_menu_row_added());
  EXPECT_NE(root->GetMenuItemByID(kActionNewTab), nullptr);
  EXPECT_EQ(root->GetMenuItemByID(kActionPrint), nullptr);
  EXPECT_FALSE(search_field->HasCompositionText());
  EXPECT_EQ(counter.blur_count(), 0);

  menu.CloseMenu();
}

TEST_F(ActionAppMenuWithSearchTest, SearchResultsKeepMenuWidth) {
  actions::ActionItem* payment_methods_action =
      actions::ActionManager::Get().FindAction(
          kActionShowPaymentMethods, browser_actions_->root_action_item());
  ASSERT_NE(payment_methods_action, nullptr);
  payment_methods_action->SetText(u"Payment methods " +
                                  std::u16string(120, u'w'));

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  views::SubmenuView* submenu = root->GetSubmenu();
  views::View* const container = submenu->GetScrollViewContainer();
  AppMenuSearchBarView* search_bar = menu.search_bar_for_testing();
  ASSERT_NE(search_bar, nullptr);
  const int menu_width = container->width();
  const int submenu_width = submenu->width();
  ASSERT_GT(submenu_width, 0);

  // A result wider than the menu doesn't widen it; the row is elided instead.
  search_bar->SetText(u"Payment methods");
  views::MenuItemView* long_item =
      root->GetMenuItemByID(kActionShowPaymentMethods);
  ASSERT_NE(long_item, nullptr);
  EXPECT_EQ(container->width(), menu_width);
  EXPECT_EQ(submenu->width(), submenu_width);
  EXPECT_GT(long_item->GetPreferredSize({}).width(), long_item->width());

  // Results narrower than the normal rows don't shrink the menu.
  search_bar->SetText(u"qzxjqzxj");
  // "No results", a divider and the "Search in settings" row.
  ASSERT_EQ(submenu->children().size(), 3u);
  EXPECT_EQ(container->width(), menu_width);
  EXPECT_EQ(submenu->width(), submenu_width);

  // Clearing the query restores the normal menu, which lays out at its own
  // width again.
  views::test::ButtonTestApi(GetClearButton(search_bar))
      .NotifyDefaultMouseClick();
  EXPECT_EQ(container->width(), menu_width);
  EXPECT_EQ(submenu->width(), submenu_width);
  EXPECT_EQ(menu.GetMaxWidthForMenu(root),
            ChromeLayoutProvider::Get()->GetDistanceMetric(
                DISTANCE_ACTION_APP_MENU_MAX_WIDTH));

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuWithSearchTest, SearchResultsRestoreBottomInset) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  views::SubmenuView* submenu = root->GetSubmenu();
  views::MenuScrollViewContainer* const container =
      submenu->GetScrollViewContainer();
  AppMenuSearchBarView* search_bar = menu.search_bar_for_testing();
  ASSERT_NE(search_bar, nullptr);
  ASSERT_FALSE(container->pinned_footer_region().empty());
  const gfx::Insets insets_with_footer = container->GetInsets();

  // The search results have no footer, so the rows end above the corners.
  search_bar->SetText(u"Downloads");
  ASSERT_TRUE(container->pinned_footer_region().empty());
  const gfx::Insets insets_with_results = container->GetInsets();
  EXPECT_GT(insets_with_results.bottom(), insets_with_footer.bottom());
  EXPECT_EQ(insets_with_results.top(), insets_with_footer.top());
  ASSERT_FALSE(submenu->children().empty());
  const views::View* const last_row = submenu->children().back();
  EXPECT_EQ(
      last_row->GetBoundsInScreen().bottom() + insets_with_results.bottom(),
      container->GetBoundsInScreen().bottom());

  // Clearing the query restores the footer, which is flush with the bottom
  // again.
  views::test::ButtonTestApi(GetClearButton(search_bar))
      .NotifyDefaultMouseClick();
  ASSERT_FALSE(container->pinned_footer_region().empty());
  EXPECT_EQ(container->GetInsets(), insets_with_footer);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuWithSearchTest,
       NotificationStaysAboveSearchBarDuringSearch) {
  if (!browser_defaults::kShowUpgradeMenuItem) {
    GTEST_SKIP() << "Upgrade menu item is not supported on this platform.";
  }

  actions::ActionItem* upgrade_action =
      actions::ActionManager::Get().FindAction(
          kActionUpgradeDialog, browser_actions_->root_action_item());
  ASSERT_NE(upgrade_action, nullptr);
  upgrade_action->SetVisible(true);
  upgrade_action->SetImage(
      ui::ImageModel::FromVectorIcon(kRocketLaunchIcon, ui::kColorIcon));
  // Give the search result an icon, so the results have an icon column.
  actions::ActionItem* downloads_action =
      actions::ActionManager::Get().FindAction(
          kActionShowDownloadsPage, browser_actions_->root_action_item());
  ASSERT_NE(downloads_action, nullptr);
  downloads_action->SetImage(
      ui::ImageModel::FromVectorIcon(kRocketLaunchIcon, ui::kColorIcon));

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  views::SubmenuView* submenu = root->GetSubmenu();
  AppMenuSearchBarView* search_bar = menu.search_bar_for_testing();
  ASSERT_NE(search_bar, nullptr);
  views::MenuItemView* upgrade_item =
      root->GetMenuItemByID(kActionUpgradeDialog);
  ASSERT_NE(upgrade_item, nullptr);
  // The notification and search rows are pinned in the header container,
  // outside the SubmenuView, with the notification above the search row.
  views::View* const search_row = search_bar->parent();
  views::View* const header = search_row->parent();
  ASSERT_EQ(upgrade_item->parent(), header);
  const std::optional<size_t> search_row_index_at_open =
      header->GetIndexOf(search_row);
  ASSERT_GT(search_row_index_at_open, header->GetIndexOf(upgrade_item));
  const size_t row_count_at_open = submenu->children().size();
  ASSERT_NE(upgrade_item->icon_view(), nullptr);
  const int label_start_at_open = submenu->GetLabelStartFor(*upgrade_item);
  const int upgrade_icon_x_at_open = upgrade_item->icon_view()->x();
  views::MenuItemView* profile_item =
      root->GetMenuItemByID(kActionProfileSubmenu);
  ASSERT_NE(profile_item, nullptr);
  const int rows_label_start_at_open = submenu->GetLabelStartFor(*profile_item);

  views::Separator* separator = GetSeparator(search_bar);
  ASSERT_TRUE(separator);
  AppMenuBlockView* block_view = GetBlockView(root);
  ASSERT_TRUE(block_view);
  EXPECT_EQ(block_view->GetBoundsInScreen().y() -
                separator->GetBoundsInScreen().bottom(),
            10);

  // The same notification row stays above the search bar while the results
  // are shown.
  search_bar->SetText(u"Downloads");
  ASSERT_TRUE(GetClearButton(search_bar)->GetVisible());
  EXPECT_EQ(root->GetMenuItemByID(kActionUpgradeDialog), upgrade_item);
  EXPECT_EQ(upgrade_item->parent(), header);
  EXPECT_EQ(search_row->parent(), header);
  EXPECT_EQ(header->GetIndexOf(search_row), search_row_index_at_open);
  // The results' icon column is narrower than the normal rows' (which has the
  // profile avatar), but the notification has its own column, so neither its
  // icon nor its text moves.
  views::MenuItemView* const result =
      root->GetMenuItemByID(kActionShowDownloadsPage);
  ASSERT_NE(result, nullptr);
  ASSERT_LT(submenu->GetLabelStartFor(*result), rows_label_start_at_open);
  EXPECT_EQ(submenu->GetLabelStartFor(*upgrade_item), label_start_at_open);
  upgrade_item->InvalidateLayout();
  views::test::RunScheduledLayout(upgrade_item);
  EXPECT_EQ(upgrade_item->icon_view()->x(), upgrade_icon_x_at_open);

  views::test::ButtonTestApi(GetClearButton(search_bar))
      .NotifyDefaultMouseClick();

  // Clearing the query adds the normal rows below the search bar again, but
  // not the notification.
  EXPECT_EQ(root->GetMenuItemByID(kActionUpgradeDialog), upgrade_item);
  EXPECT_EQ(upgrade_item->parent(), header);
  EXPECT_EQ(search_row->parent(), header);
  EXPECT_EQ(header->GetIndexOf(search_row), search_row_index_at_open);
  EXPECT_EQ(submenu->children().size(), row_count_at_open);
  profile_item = root->GetMenuItemByID(kActionProfileSubmenu);
  ASSERT_NE(profile_item, nullptr);
  EXPECT_EQ(submenu->GetLabelStartFor(*profile_item), rows_label_start_at_open);
  EXPECT_EQ(submenu->GetLabelStartFor(*upgrade_item), label_start_at_open);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuWithSearchTest, FlatHeadersKeepDefaultMargin) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  views::SubmenuView* submenu = root->GetSubmenu();
  const int header_margin = ChromeLayoutProvider::Get()->GetDistanceMetric(
      DISTANCE_ACTION_APP_MENU_HEADER_VERTICAL_MARGIN);

  auto root_titles = [submenu]() {
    std::vector<views::MenuItemView*> titles;
    for (views::MenuItemView* item : submenu->GetMenuItems()) {
      if (item->GetType() == views::MenuItemView::Type::kTitle) {
        titles.push_back(item);
      }
    }
    return titles;
  };

  // Two sections, each with a flat header and one row, like search results.
  auto results = actions::ActionItem::Builder().Build();
  for (const char16_t* title : {u"Bookmarks", u"Tab groups"}) {
    auto section = actions::ActionItem::Builder().Build();
    section->SetProperty(AppMenuActionItem::kDisplayTypeKey,
                         AppMenuActionItem::DisplayType::kSection);
    section->AddChild(AppMenuActionItem::CreateHeader(title));
    section->AddChild(actions::ActionItem::Builder().SetText(title).Build());
    results->AddChild(std::move(section));
  }
  menu.ShowSearchResults(results.get());

  std::vector<views::MenuItemView*> flat_titles = root_titles();
  ASSERT_EQ(flat_titles.size(), 2u);
  EXPECT_EQ(flat_titles[0]->GetTopMargin(), header_margin);
  EXPECT_EQ(flat_titles[1]->GetTopMargin(), header_margin);

  // Restoring the normal menu (the results were injected directly, so call the
  // delegate method) brings back the normal root header.
  menu.RestoreMenu();
  std::vector<views::MenuItemView*> card_titles = root_titles();
  ASSERT_EQ(card_titles.size(), 1u);
  EXPECT_EQ(card_titles[0]->GetTopMargin(), header_margin);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

// Verifies that clicking dynamically generated submenu rows from app menu
// search results records the matching menu action and time-to-action metrics.
TEST_F(ActionAppMenuWithSearchTest, DynamicSearchResultClickLogsMetrics) {
  RecentTabsDynamicMenu recent_tabs_menu(&mock_window_interface_,
                                         &mock_drag_and_drop_host_);

  auto run_search_and_click =
      [&](actions::ActionId submenu_id,
          base::FunctionRef<void(actions::BaseAction*)> populate_submenu,
          const std::u16string& query) {
        base::MockCallback<base::RepeatingClosure> on_menu_closed;
        ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

        actions::BaseAction* submenu = FindBaseAction(root_action_, submenu_id);
        if (!submenu) {
          submenu = AddChildBeforeFooter(
              root_action_,
              AppMenuActionItem::CreateIndirect(
                  submenu_id, browser_actions_->root_action_item()));
        }
        ASSERT_NE(submenu, nullptr);
        populate_submenu(submenu);

        base::HistogramTester search_histogram_tester;
        menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
        ASSERT_TRUE(menu.IsShowing());

        task_environment()->FastForwardBy(base::Milliseconds(400));
        SetSearchQuery(menu, query);
        task_environment()->FastForwardBy(base::Milliseconds(250));

        views::MenuItemView* root = menu.root_menu_item_for_testing();
        ASSERT_NE(root, nullptr);
        views::MenuItemView* match = nullptr;
        for (views::MenuItemView* item : root->GetSubmenu()->GetMenuItems()) {
          if (item->title() == query) {
            match = item;
            break;
          }
        }
        ASSERT_NE(match, nullptr) << "Missing search result for: " << query;

        menu.ExecuteCommand(match->GetCommand(), /*mouse_event_flags=*/0);
        ExpectSearchMetrics(search_histogram_tester, std::nullopt,
                            base::Milliseconds(650), base::Milliseconds(250));

        EXPECT_CALL(on_menu_closed, Run()).Times(1);
        menu.CloseMenu();
      };

  // Nested bookmark inside a folder under kActionBookmarksSubmenu.
  {
    base::HistogramTester histogram_tester;
    run_search_and_click(
        kActionBookmarksSubmenu,
        [](actions::BaseAction* submenu) {
          auto folder = actions::ActionItem::Builder().SetText(u"Work").Build();
          folder->AddChild(actions::ActionItem::Builder()
                               .SetText(u"Quarterly Roadmap")
                               .Build());
          submenu->AddChild(std::move(folder));
        },
        u"Quarterly Roadmap");
    histogram_tester.ExpectBucketCount("WrenchMenu.MenuAction",
                                       MENU_ACTION_BOOKMARK_OPEN, 1);
    histogram_tester.ExpectTotalCount("WrenchMenu.TimeToAction.OpenBookmark",
                                      1);
    histogram_tester.ExpectTotalCount("WrenchMenu.TimeToAction", 1);
  }

  // Local recent tab under kActionRecentTabsSubmenu.
  {
    base::HistogramTester histogram_tester;
    run_search_and_click(
        kActionRecentTabsSubmenu,
        [&recent_tabs_menu](actions::BaseAction* submenu) {
          RecentTabItem tab(RecentTabItem::Type::kTab, u"Closed Article");
          tab.set_is_local(true);
          tab.set_session_id(SessionID::FromSerializedValue(1));
          tab.set_url(GURL("https://example.com/article"));
          recent_tabs_menu.CreateRecentTabsActionForTesting(submenu,
                                                            {std::move(tab)});
        },
        u"Closed Article");
    histogram_tester.ExpectBucketCount("WrenchMenu.MenuAction",
                                       MENU_ACTION_RECENT_TAB, 1);
    histogram_tester.ExpectTotalCount("WrenchMenu.TimeToAction.OpenRecentTab",
                                      1);
    histogram_tester.ExpectTotalCount("WrenchMenu.TimeToAction", 1);
  }

  // Synced tab from another device under kActionOtherDeviceTabsSubmenu.
  {
    base::HistogramTester histogram_tester;
    run_search_and_click(
        kActionOtherDeviceTabsSubmenu,
        [&recent_tabs_menu](actions::BaseAction* submenu) {
          RecentTabItem tab(RecentTabItem::Type::kTab, u"Phone Browser Tab");
          tab.set_is_local(false);
          tab.set_session_tag("phone_session");
          tab.set_session_id(SessionID::FromSerializedValue(2));
          tab.set_url(GURL("https://example.com/phone"));
          recent_tabs_menu.CreateRecentTabsActionForTesting(submenu,
                                                            {std::move(tab)});
        },
        u"Phone Browser Tab");
    histogram_tester.ExpectBucketCount("WrenchMenu.MenuAction",
                                       MENU_ACTION_OTHER_DEVICE_TAB, 1);
    histogram_tester.ExpectTotalCount(
        "WrenchMenu.TimeToAction.OpenOtherDeviceTab", 1);
    histogram_tester.ExpectTotalCount("WrenchMenu.TimeToAction", 1);
  }

  // Other profile under kActionProfileSubmenu.
  {
    base::HistogramTester histogram_tester;
    run_search_and_click(
        kActionProfileSubmenu,
        [](actions::BaseAction* submenu) {
          submenu->AddChild(
              actions::ActionItem::Builder().SetText(u"Work Profile").Build());
        },
        u"Work Profile");
    histogram_tester.ExpectBucketCount(
        "WrenchMenu.MenuAction", MENU_ACTION_SWITCH_TO_ANOTHER_PROFILE, 1);
    histogram_tester.ExpectTotalCount(
        "WrenchMenu.TimeToAction.SwitchToAnotherProfile", 1);
    histogram_tester.ExpectTotalCount("WrenchMenu.TimeToAction", 1);
  }

  // Saved tab group under kActionSavedTabGroupsSubmenu.
  {
    base::HistogramTester histogram_tester;
    base::UserActionTester user_action_tester;
    run_search_and_click(
        kActionSavedTabGroupsSubmenu,
        [](actions::BaseAction* submenu) {
          submenu->AddChild(
              actions::ActionItem::Builder().SetText(u"Trip Planning").Build());
        },
        u"Trip Planning");
    EXPECT_EQ(user_action_tester.GetActionCount(
                  "TabGroups_SavedTabGroups_OpenedFromAppMenu"),
              1);
    histogram_tester.ExpectTotalCount("WrenchMenu.TimeToAction", 1);
  }

  // Target device under kActionSendTabToSelf.
  {
    base::HistogramTester histogram_tester;
    run_search_and_click(
        kActionSendTabToSelf,
        [](actions::BaseAction* submenu) {
          submenu->AddChild(
              actions::ActionItem::Builder().SetText(u"Work Laptop").Build());
        },
        u"Work Laptop");
    histogram_tester.ExpectBucketCount("WrenchMenu.MenuAction",
                                       MENU_ACTION_SEND_TO_DEVICES, 1);
    histogram_tester.ExpectTotalCount("WrenchMenu.TimeToAction.SendToDevices",
                                      1);
    histogram_tester.ExpectTotalCount("WrenchMenu.TimeToAction", 1);
  }
}

TEST_F(ActionAppMenuWithSearchTest,
       EmitsSearchQueryEnteredOnceAndResultClickedOnSearchResult) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  int query_entered_count = 0;
  int result_clicked_count = 0;
  auto* const tracker = ui::ElementTracker::GetElementTracker();
  auto query_sub = tracker->AddCustomEventInAnyContextCallback(
      kAppMenuSearchQueryEnteredEventId,
      base::BindLambdaForTesting(
          [&](ui::TrackedElement*) { ++query_entered_count; }));
  auto result_sub = tracker->AddCustomEventInAnyContextCallback(
      kAppMenuSearchResultClickedEventId,
      base::BindLambdaForTesting(
          [&](ui::TrackedElement*) { ++result_clicked_count; }));

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  EXPECT_CALL(mock_action_invoked_, Call(kActionShowDownloadsPage, _, _))
      .Times(2);
  // Normal menu execution does not emit result clicked.
  menu.ExecuteCommand(kActionShowDownloadsPage, ui::EF_NONE);
  EXPECT_EQ(result_clicked_count, 0);

  AppMenuSearchBarView* search_bar = menu.search_bar_for_testing();
  ASSERT_NE(search_bar, nullptr);

  // Queries below minimum length do not emit; further edits in the same open
  // emit only once.
  search_bar->SetText(u"d");
  EXPECT_EQ(query_entered_count, 0);
  search_bar->SetText(u"do");
  EXPECT_EQ(query_entered_count, 1);
  search_bar->SetText(u"dow");
  search_bar->SetText(u"");
  search_bar->SetText(u"downloads");
  EXPECT_EQ(query_entered_count, 1);

  menu.ExecuteCommand(kActionShowDownloadsPage, ui::EF_NONE);
  EXPECT_EQ(result_clicked_count, 1);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuWithSearchTest,
       SearchResultStaticActionClickLogsSearchMetrics) {
  base::HistogramTester histogram_tester;
  RunMenuSession([&](ActionAppMenu& menu) {
    // First keystroke starts the timer even below the minimum query length,
    // and subsequent edits do not reset it.
    task_environment()->FastForwardBy(base::Milliseconds(500));
    SetSearchQuery(menu, u"P");
    task_environment()->FastForwardBy(base::Milliseconds(200));
    SetSearchQuery(menu, u"Print");
    task_environment()->FastForwardBy(base::Milliseconds(300));
    ExecuteMenuItem(menu, kActionPrint);
  });

  histogram_tester.ExpectBucketCount("WrenchMenu.MenuAction", MENU_ACTION_PRINT,
                                     1);
  ExpectSearchMetrics(histogram_tester, MENU_ACTION_PRINT,
                      base::Milliseconds(1000), base::Milliseconds(500));
}

TEST_F(ActionAppMenuWithSearchTest,
       SearchResultRepeatableZoomDoesNotDoubleLogMetrics) {
  base::HistogramTester histogram_tester;
  RunMenuSession([&](ActionAppMenu& menu) {
    task_environment()->FastForwardBy(base::Milliseconds(400));
    SetSearchQuery(menu, u"Zoom");
    task_environment()->FastForwardBy(base::Milliseconds(250));

    views::MenuItemView* root = menu.root_menu_item_for_testing();
    ASSERT_NE(root, nullptr);
    views::MenuItemView* zoom_in = root->GetMenuItemByID(kActionZoomPlus);
    views::MenuItemView* zoom_out = root->GetMenuItemByID(kActionZoomMinus);
    ASSERT_NE(zoom_in, nullptr);
    ASSERT_NE(zoom_out, nullptr);

    EXPECT_CALL(mock_action_invoked_, Call(kActionZoomPlus, _, _)).Times(2);
    EXPECT_CALL(mock_action_invoked_, Call(kActionZoomMinus, _, _)).Times(1);

    menu.ExecuteCommand(zoom_in->GetCommand(), /*mouse_event_flags=*/0);
    task_environment()->FastForwardBy(base::Milliseconds(100));
    menu.ExecuteCommand(zoom_in->GetCommand(), /*mouse_event_flags=*/0);
    menu.ExecuteCommand(zoom_out->GetCommand(), /*mouse_event_flags=*/0);
  });

  ExpectSearchMetrics(histogram_tester, MENU_ACTION_ZOOM_PLUS,
                      base::Milliseconds(650), base::Milliseconds(250));
}

TEST_F(ActionAppMenuWithSearchTest,
       NormalZoomThenSearchResultLogsSearchTimingOnce) {
  base::HistogramTester histogram_tester;
  RunMenuSession([&](ActionAppMenu& menu) {
    views::MenuItemView* root = menu.root_menu_item_for_testing();
    ASSERT_NE(root, nullptr);
    views::MenuItemView* zoom_item = root->GetMenuItemByID(kActionZoomSubmenu);
    ASSERT_NE(zoom_item, nullptr);
    auto* zoom_view =
        views::AsViewClass<AppMenuZoomView>(zoom_item->children()[0]);
    ASSERT_NE(zoom_view, nullptr);

    task_environment()->FastForwardBy(base::Milliseconds(200));
    EXPECT_CALL(mock_action_invoked_, Call(kActionZoomPlus, _, _)).Times(1);
    views::test::ButtonTestApi(zoom_view->zoom_plus_button_for_testing())
        .NotifyDefaultMouseClick();

    histogram_tester.ExpectTotalCount("WrenchMenu.TimeToAction", 1);
    ExpectNoSearchMetrics(histogram_tester);

    task_environment()->FastForwardBy(base::Milliseconds(300));
    SetSearchQuery(menu, u"Print");
    task_environment()->FastForwardBy(base::Milliseconds(100));
    ExecuteMenuItem(menu, kActionPrint);
  });

  histogram_tester.ExpectTotalCount("WrenchMenu.TimeToAction", 1);
  ExpectSearchMetrics(histogram_tester, MENU_ACTION_PRINT,
                      base::Milliseconds(600), base::Milliseconds(100));
}

TEST_F(ActionAppMenuWithSearchTest, NonSearchClicksDoNotLogSearchMetrics) {
  auto expect_no_search_metrics_after =
      [&](base::FunctionRef<void(ActionAppMenu&)> click_action) {
        base::HistogramTester histogram_tester;
        RunMenuSession(click_action);
        ExpectNoSearchMetrics(histogram_tester);
      };

  // Normal menu click without searching.
  expect_no_search_metrics_after([&](ActionAppMenu& menu) {
    EXPECT_CALL(mock_action_invoked_, Call(kActionPrint, _, _)).Times(1);
    menu.ExecuteCommand(kActionPrint, /*mouse_event_flags=*/0);
  });

  // Click after clearing a search query back to the normal menu.
  expect_no_search_metrics_after([&](ActionAppMenu& menu) {
    SetSearchQuery(menu, u"Print");
    SetSearchQuery(menu, u"");
    EXPECT_CALL(mock_action_invoked_, Call(kActionPrint, _, _)).Times(1);
    menu.ExecuteCommand(kActionPrint, /*mouse_event_flags=*/0);
  });

  // Pinned notification above the search bar while search results are visible.
  if (browser_defaults::kShowUpgradeMenuItem) {
    actions::ActionItem* upgrade_action =
        actions::ActionManager::Get().FindAction(
            kActionUpgradeDialog, browser_actions_->root_action_item());
    ASSERT_NE(upgrade_action, nullptr);
    upgrade_action->SetVisible(true);

    expect_no_search_metrics_after([&](ActionAppMenu& menu) {
      SetSearchQuery(menu, u"Downloads");
      ExecuteMenuItem(menu, kActionUpgradeDialog);
    });
  }
}

TEST_F(ActionAppMenuWithSearchTest,
       QueryRefinementCountRecordedOnCloseMenuWithoutDoubleLogging) {
  base::HistogramTester histogram_tester;
  auto menu = std::make_unique<ActionAppMenu>(&mock_window_interface_,
                                              base::DoNothing());
  menu->RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu->IsShowing());

  AppMenuSearchBarView* search_bar = menu->search_bar_for_testing();
  ASSERT_NE(search_bar, nullptr);
  search_bar->SetText(u"book");
  search_bar->SetText(u"hist");

  menu->CloseMenu();
  ASSERT_FALSE(menu->IsShowing());

  // Record when the menu closes rather than waiting for deferred view teardown.
  histogram_tester.ExpectUniqueSample("WrenchMenu.Search.QueryRefinementCount",
                                      1, 1);

  menu.reset();
  histogram_tester.ExpectUniqueSample("WrenchMenu.Search.QueryRefinementCount",
                                      1, 1);
}

TEST_F(ActionAppMenuTest, PopupAndComponentLayoutInsets) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;

  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);
  views::SubmenuView* submenu = root->GetSubmenu();
  ASSERT_TRUE(submenu);

  const auto* provider = ChromeLayoutProvider::Get();

  // Outer popup insets.
  EXPECT_EQ(submenu->GetInsets(), gfx::Insets());

  // The block section item has no border. Margins are applied to the child
  // block view (0px top margin and 12px horizontal insets).
  views::MenuItemView* block_item = submenu->GetMenuItemAt(0);
  ASSERT_NE(block_item, nullptr);
  EXPECT_EQ(block_item->GetInsets(), gfx::Insets());
  EXPECT_EQ(block_item->GetTopMargin(), 0);
  ASSERT_EQ(block_item->children().size(), 1u);
  auto* block_view =
      views::AsViewClass<AppMenuBlockView>(block_item->children()[0]);
  ASSERT_TRUE(block_view);
  const gfx::Insets* block_margins =
      block_view->GetProperty(views::kMarginsKey);
  ASSERT_TRUE(block_margins);
  EXPECT_EQ(*block_margins,
            provider->GetInsetsMetric(INSETS_ACTION_APP_MENU_BLOCK_MARGIN));
  EXPECT_EQ(*block_margins, gfx::Insets::TLBR(0, 12, 10, 12));
  EXPECT_EQ(block_view->GetInsideBorderInsets(), gfx::Insets());
#if !BUILDFLAG(IS_CHROMEOS)
  views::MenuItemView* profile_item =
      root->GetMenuItemByID(kActionProfileSubmenu);
  ASSERT_TRUE(profile_item);
  EXPECT_EQ(profile_item->GetBoundsInScreen().y() -
                block_view->GetBoundsInScreen().bottom(),
            10);
#endif

  // The footer item has 0 vertical margin, 0 insets (border removed).
  views::MenuItemView* footer_item =
      submenu->GetMenuItemAt(submenu->GetMenuItems().size() - 1);
  ASSERT_NE(footer_item, nullptr);
  EXPECT_EQ(footer_item->GetInsets(), gfx::Insets());
  EXPECT_EQ(footer_item->GetTopMargin(), 0);
  ASSERT_EQ(footer_item->children().size(), 1u);
  auto* footer_view =
      views::AsViewClass<AppMenuFooterView>(footer_item->children()[0]);
  ASSERT_TRUE(footer_view);
  EXPECT_EQ(footer_view->GetInsets(), gfx::Insets());
  EXPECT_EQ(footer_view->GetProperty(views::kMarginsKey), nullptr);
  views::BoxLayoutView* top_container =
      footer_view->top_container_for_testing();
  ASSERT_TRUE(top_container);
  EXPECT_EQ(top_container->GetInsideBorderInsets(),
            provider->GetInsetsMetric(INSETS_ACTION_APP_MENU_FOOTER_MARGIN));
  EXPECT_EQ(top_container->GetInsideBorderInsets(), gfx::Insets::VH(6, 12));

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, HeaderAndMenuItemBorderLayout) {
  FaviconServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), base::BindRepeating([](content::BrowserContext* context)
                                              -> std::unique_ptr<KeyedService> {
        return std::make_unique<
            testing::NiceMock<favicon::MockFaviconService>>();
      }));

  auto* sync_service = static_cast<tab_groups::FakeTabGroupSyncService*>(
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile_.get()));
  ASSERT_TRUE(sync_service);

  base::Uuid group_guid = base::Uuid::GenerateRandomV4();
  tab_groups::SavedTabGroupTab tab(GURL("https://example.com/1"), u"Test Tab 1",
                                   group_guid,
                                   /*position=*/0);
  tab_groups::SavedTabGroup group(u"My Test Tab Group",
                                  tab_groups::TabGroupColorId::kBlue, {tab},
                                  /*position=*/std::nullopt, group_guid);
  sync_service->AddGroup(std::move(group));

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);
  views::SubmenuView* submenu = root->GetSubmenu();
  ASSERT_TRUE(submenu);

  const auto* provider = ChromeLayoutProvider::Get();

  // 1. Root menu item border and content start.
  ASSERT_TRUE(root->GetBorder());
  EXPECT_EQ(root->GetInsets(),
            provider->GetInsetsMetric(INSETS_ACTION_APP_MENU_ITEM));
  EXPECT_EQ(submenu->content_start(), root->GetInsets().left());
  EXPECT_EQ(submenu->trailing_padding(), root->GetInsets().right());

  // 2. Regular card menu items do not set an individual border, avoiding
  // leaking a custom content start to child submenus. Instead, trailing
  // padding and icon/label positioning are inherited from the root menu.
  views::MenuItemView* password_item =
      root->GetMenuItemByID(kActionPasswordsAndAutofillSubmenu);
  ASSERT_TRUE(password_item);
  EXPECT_FALSE(password_item->GetBorder());
  EXPECT_EQ(password_item->GetContentStart(), 20);

  views::MenuItemView* downloads_item =
      root->GetMenuItemByID(kActionShowDownloadsPage);
  ASSERT_TRUE(downloads_item);
  EXPECT_FALSE(downloads_item->GetBorder());
  EXPECT_EQ(downloads_item->GetContentStart(), 20);

  // 3. Headers directly under root.
  std::vector<views::MenuItemView*> root_titles;
  for (views::MenuItemView* item : submenu->GetMenuItems()) {
    if (item->GetType() == views::MenuItemView::Type::kTitle) {
      root_titles.push_back(item);
    }
  }
  ASSERT_EQ(root_titles.size(), 1u);

  // Section header ("Tools and actions"):
  // - Starts flush with the card (12dp horizontal insets, content start 12)
  // - 9dp top margin, 5dp bottom margin.
  EXPECT_EQ(root_titles[0]->GetParentMenuItem(), root);
  ASSERT_TRUE(root_titles[0]->GetBorder());
  EXPECT_EQ(root_titles[0]->GetInsets(),
            provider->GetInsetsMetric(INSETS_ACTION_APP_MENU_HEADER));
  EXPECT_EQ(root_titles[0]->GetInsets(), gfx::Insets::VH(0, 12));
  EXPECT_EQ(root_titles[0]->GetContentStart(), 12);
  EXPECT_EQ(root_titles[0]->GetTopMargin(), 9);
  EXPECT_EQ(root_titles[0]->GetBottomMargin(), 5);
  EXPECT_EQ(root_titles[0]->GetViewAccessibility().GetRoleDescription(),
            l10n_util::GetStringUTF16(IDS_AX_ROLE_HEADING));
  EXPECT_TRUE(root_titles[0]->GetViewAccessibility().GetIsEnabled());

  // 4. Headers in submenus (not under root).
  views::MenuItemView* tab_groups_item =
      root->GetMenuItemByID(kActionSavedTabGroupsSubmenu);
  ASSERT_TRUE(tab_groups_item);
  menu.WillShowMenu(tab_groups_item);
  views::SubmenuView* tab_groups_submenu = tab_groups_item->GetSubmenu();
  ASSERT_TRUE(tab_groups_submenu);

  views::MenuItemView* group_item = nullptr;
  for (views::MenuItemView* item : tab_groups_submenu->GetMenuItems()) {
    if (item->title() == u"My Test Tab Group") {
      group_item = item;
      break;
    }
  }
  ASSERT_NE(group_item, nullptr);
  views::SubmenuView* group_submenu = group_item->GetSubmenu();
  ASSERT_TRUE(group_submenu);

  views::MenuItemView* submenu_header = nullptr;
  for (views::MenuItemView* item : group_submenu->GetMenuItems()) {
    if (item->GetType() == views::MenuItemView::Type::kTitle) {
      submenu_header = item;
      break;
    }
  }
  ASSERT_NE(submenu_header, nullptr);
  EXPECT_NE(submenu_header->GetParentMenuItem(), root);
  EXPECT_EQ(submenu_header->GetParentMenuItem(), group_item);
  // Submenu headers do NOT receive the empty border or doubled top margin.
  EXPECT_EQ(submenu_header->GetBorder(), nullptr);
  EXPECT_NE(submenu_header->GetContentStart(), 0);
  EXPECT_EQ(submenu_header->GetTopMargin(), 9);
  EXPECT_EQ(submenu_header->GetBottomMargin(), 9);
  EXPECT_EQ(submenu_header->GetViewAccessibility().GetRoleDescription(),
            l10n_util::GetStringUTF16(IDS_AX_ROLE_HEADING));
  EXPECT_TRUE(submenu_header->GetViewAccessibility().GetIsEnabled());

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, BlockSectionAndMenuHostWidth) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;

  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);
  views::SubmenuView* submenu = root->GetSubmenu();
  ASSERT_TRUE(submenu);

  // 1. Verify SubmenuView (the menu host content) preferred width and laid-out
  // width is 322dp.
  EXPECT_EQ(submenu->GetPreferredSize({}).width(), 322);
  EXPECT_EQ(submenu->width(), 322);

  // 2. Verify block container row MenuItemView width is 322dp.
  views::MenuItemView* block_item = submenu->GetMenuItemAt(0);
  ASSERT_NE(block_item, nullptr);
  EXPECT_EQ(block_item->GetDimensions().children_width, 322);
  EXPECT_EQ(block_item->width(), 322);

  // 3. Verify AppMenuBlockView preferred width (298dp = 3 * 94dp + 2 *
  // 8dp) and laid-out width (322dp - 24dp margins = 298dp), and baseline
  // height of 52dp.
  ASSERT_EQ(block_item->children().size(), 1u);
  auto* block_view =
      views::AsViewClass<AppMenuBlockView>(block_item->children()[0]);
  ASSERT_TRUE(block_view);
  EXPECT_EQ(block_view->GetPreferredSize({}).width(), 298);
  EXPECT_EQ(block_view->width(), 298);
  EXPECT_EQ(block_view->GetPreferredSize({}).height(), 52);
  EXPECT_EQ(block_view->height(), 52);

  // 4. Verify each of the 3 block buttons has preferred width and laid-out
  // width of 94dp, and preferred and laid-out height of 52dp.
  ASSERT_EQ(block_view->children().size(), 3u);
  for (views::View* child : block_view->children()) {
    auto* button = views::AsViewClass<AppMenuBlockButton>(child);
    ASSERT_TRUE(button);
    EXPECT_EQ(button->GetPreferredSize({}).width(), 94);
    EXPECT_EQ(button->width(), 94);
    EXPECT_EQ(button->GetPreferredSize({}).height(), 52);
    EXPECT_EQ(button->height(), 52);
  }

  // 5. Verify AppMenuBlockView uses the flexed button width when calculating
  // height for a wider menu, so text that only wraps at 94dp stays 52dp tall.
  views::AsViewClass<AppMenuBlockButton>(block_view->children()[0])
      ->SetText(u"New window extra");
  EXPECT_GT(block_view->GetPreferredSize(views::SizeBounds(298, {})).height(),
            52);
  EXPECT_EQ(block_view->GetPreferredSize(views::SizeBounds(406, {})).height(),
            52);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, MaxWidthForMenu) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);
  EXPECT_EQ(menu.GetMaxWidthForMenu(root),
            ChromeLayoutProvider::Get()->GetDistanceMetric(
                DISTANCE_ACTION_APP_MENU_MAX_WIDTH));
  EXPECT_EQ(menu.GetMaxWidthForMenu(root), 800);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

// Dynamic submenus, such as Bookmarks, and their nested submenus, such as
// bookmark folders and subfolders, list page titles, so they are narrower than
// other submenus.
TEST_F(ActionAppMenuTest, DynamicSubmenusAreNarrower) {
  BookmarkModelFactory::GetInstance()->SetTestingFactory(
      profile_.get(), BookmarkModelFactory::GetDefaultFactory());
  BookmarkMergedSurfaceServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), BookmarkMergedSurfaceServiceFactory::GetDefaultFactory());
  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile_.get());
  ASSERT_TRUE(bookmark_model);
  bookmark_model->LoadEmptyForTest();
  BookmarkMergedSurfaceServiceFactory::GetForProfile(profile_.get())
      ->LoadForTesting({});
  const bookmarks::BookmarkNode* folder = bookmark_model->AddFolder(
      bookmark_model->bookmark_bar_node(), 0, u"Folder");
  bookmark_model->AddFolder(folder, 0, u"Subfolder");

  ActionAppMenu menu(&mock_window_interface_, base::DoNothing());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  views::MenuItemView* root = menu.root_menu_item_for_testing();
  views::MenuItemView* bookmarks_item =
      root->GetMenuItemByID(kActionBookmarksSubmenu);
  ASSERT_TRUE(bookmarks_item);
  menu.WillShowMenu(bookmarks_item);
  const auto find_child = [](views::MenuItemView* parent,
                             std::u16string_view title) {
    for (views::MenuItemView* item : parent->GetSubmenu()->GetMenuItems()) {
      if (item->title() == title) {
        return item;
      }
    }
    return static_cast<views::MenuItemView*>(nullptr);
  };
  views::MenuItemView* folder_item = find_child(bookmarks_item, u"Folder");
  ASSERT_TRUE(folder_item);
  views::MenuItemView* subfolder_item = find_child(folder_item, u"Subfolder");
  ASSERT_TRUE(subfolder_item);
  views::MenuItemView* passwords_item =
      root->GetMenuItemByID(kActionPasswordsAndAutofillSubmenu);
  ASSERT_TRUE(passwords_item);

  const ChromeLayoutProvider* const provider = ChromeLayoutProvider::Get();
  const int max_width =
      provider->GetDistanceMetric(DISTANCE_ACTION_APP_MENU_MAX_WIDTH);
  const int dynamic_max_width = provider->GetDistanceMetric(
      DISTANCE_ACTION_APP_MENU_DYNAMIC_SUBMENU_MAX_WIDTH);
  const int nested_dynamic_max_width = provider->GetDistanceMetric(
      DISTANCE_ACTION_APP_MENU_NESTED_DYNAMIC_SUBMENU_MAX_WIDTH);
  EXPECT_EQ(menu.GetMaxWidthForMenu(root), max_width);
  EXPECT_EQ(menu.GetMaxWidthForMenu(passwords_item), max_width);
  EXPECT_EQ(menu.GetMaxWidthForMenu(bookmarks_item), dynamic_max_width);
  EXPECT_EQ(menu.GetMaxWidthForMenu(folder_item), nested_dynamic_max_width);
  EXPECT_EQ(menu.GetMaxWidthForMenu(subfolder_item), nested_dynamic_max_width);

  menu.CloseMenu();
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(ActionAppMenuTest, UpgradeNotificationRowStyling) {
  if (!browser_defaults::kShowUpgradeMenuItem) {
    GTEST_SKIP() << "Upgrade menu item is not supported on this platform.";
  }

  actions::ActionItem* upgrade_action =
      actions::ActionManager::Get().FindAction(
          kActionUpgradeDialog, browser_actions_->root_action_item());
  ASSERT_NE(upgrade_action, nullptr);
  upgrade_action->SetVisible(true);
  upgrade_action->SetImage(ui::ImageModel::FromVectorIcon(
      kRocketLaunchIcon, ui::kColorMenuIconOnEmphasizedBackground));

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  actions::ActionItem* app_menu_root = actions::ActionManager::Get().FindAction(
      kActionAppMenuRoot, browser_actions_->root_action_item());
  ASSERT_NE(app_menu_root, nullptr);
  actions::BaseAction* upgrade_indirect_item = app_menu_root->GetChildren()
                                                   .children()[0]
                                                   ->GetChildren()
                                                   .children()[0]
                                                   .get();
  upgrade_indirect_item->SetProperty(
      AppMenuActionItem::kMinorTextKey,
      std::make_unique<std::u16string>(u"Restart to update"));

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* upgrade_item =
      root->GetMenuItemByID(kActionUpgradeDialog);
  ASSERT_TRUE(upgrade_item);
  EXPECT_TRUE(upgrade_item->GetVisible());
  EXPECT_EQ(upgrade_item->title(), u"Update Chrome");
  // Notification rows use the default icon size, centered in the medium row.
  const auto* provider = ChromeLayoutProvider::Get();
  const int icon_size =
      provider->GetDistanceMetric(DISTANCE_ACTION_APP_MENU_DEFAULT_ICON_SIZE);
  const int expected_margin =
      (provider->GetDistanceMetric(
           DISTANCE_ACTION_APP_MENU_MEDIUM_ITEM_HEIGHT) -
       icon_size) /
      2;
  EXPECT_EQ(upgrade_item->GetIcon().Size(), gfx::Size(icon_size, icon_size));
  EXPECT_EQ(upgrade_item->GetTopMargin(), expected_margin);
  EXPECT_EQ(upgrade_item->GetBottomMargin(), expected_margin);
  AppMenuMinorTextView* minor_text_view = nullptr;
  for (views::View* child : upgrade_item->children()) {
    if (auto* candidate = views::AsViewClass<AppMenuMinorTextView>(child)) {
      minor_text_view = candidate;
      break;
    }
  }
  ASSERT_NE(minor_text_view, nullptr);
  EXPECT_EQ(minor_text_view->label_for_testing()->GetText(),
            u"Restart to update");
  EXPECT_EQ(upgrade_item->GetViewAccessibility().GetCachedName(),
            views::MenuItemView::GetAccessibleNameForMenuItem(
                u"Update Chrome", u"Restart to update", std::nullopt));

  // Upgrade row should have container background with rounded top and bottom
  // corners.
  ASSERT_TRUE(upgrade_item->GetMenuItemBackground().has_value());
  EXPECT_EQ(upgrade_item->GetMenuItemBackground()->background_color_id,
            ui::kColorAppMenuUpgradeRowBackground);
  EXPECT_EQ(upgrade_item->GetMenuItemBackground()->top_radius, 12);
  EXPECT_EQ(upgrade_item->GetMenuItemBackground()->bottom_radius, 12);

  // Verify the following block section item has
  // DISTANCE_ACTION_APP_MENU_NOTIFICATION_MARGIN added to its top margin,
  // creating 12px of whitespace below the notification banner.
  views::MenuItemView* block_item = root->GetSubmenu()->GetMenuItemAt(1);
  ASSERT_NE(block_item, nullptr);
  ASSERT_EQ(block_item->children().size(), 1u);
  auto* block_view =
      views::AsViewClass<AppMenuBlockView>(block_item->children()[0]);
  ASSERT_TRUE(block_view);
  const gfx::Insets* block_margins =
      block_view->GetProperty(views::kMarginsKey);
  ASSERT_TRUE(block_margins);
  gfx::Insets expected_margins =
      provider->GetInsetsMetric(INSETS_ACTION_APP_MENU_BLOCK_MARGIN);
  expected_margins.set_top(expected_margins.top() +
                           provider->GetDistanceMetric(
                               DISTANCE_ACTION_APP_MENU_NOTIFICATION_MARGIN));
  EXPECT_EQ(*block_margins, expected_margins);

  // Verify block view preferred height and laid out height is 52dp (consistent
  // with no notification).
  EXPECT_EQ(block_view->GetPreferredSize({}).height(), 52);
  EXPECT_EQ(block_view->height(), 52);

  // Verify the 12px notification margin is applied outside the block view /
  // button border.
  EXPECT_EQ(block_view->y(), provider->GetDistanceMetric(
                                 DISTANCE_ACTION_APP_MENU_NOTIFICATION_MARGIN));

  // Verify each button has height of 52dp (does not increase height when menu
  // expands or when notification is shown).
  ASSERT_EQ(block_view->children().size(), 3u);
  for (views::View* child : block_view->children()) {
    auto* button = views::AsViewClass<AppMenuBlockButton>(child);
    ASSERT_TRUE(button);
    EXPECT_EQ(button->GetPreferredSize({}).height(), 52);
    EXPECT_EQ(button->height(), 52);
  }

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, UpgradeNotificationWithoutMinorText) {
  if (!browser_defaults::kShowUpgradeMenuItem) {
    GTEST_SKIP() << "Upgrade menu item is not supported on this platform.";
  }

  actions::ActionItem* upgrade_action =
      actions::ActionManager::Get().FindAction(
          kActionUpgradeDialog, browser_actions_->root_action_item());
  ASSERT_NE(upgrade_action, nullptr);
  upgrade_action->SetVisible(true);

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  actions::ActionItem* app_menu_root = actions::ActionManager::Get().FindAction(
      kActionAppMenuRoot, browser_actions_->root_action_item());
  ASSERT_NE(app_menu_root, nullptr);
  actions::BaseAction* upgrade_indirect_item = app_menu_root->GetChildren()
                                                   .children()[0]
                                                   ->GetChildren()
                                                   .children()[0]
                                                   .get();
  upgrade_indirect_item->SetProperty(AppMenuActionItem::kMinorTextKey,
                                     std::make_unique<std::u16string>());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* upgrade_item =
      root->GetMenuItemByID(kActionUpgradeDialog);
  ASSERT_TRUE(upgrade_item);
  EXPECT_TRUE(upgrade_item->GetVisible());
  EXPECT_EQ(upgrade_item->GetViewAccessibility().GetCachedName(),
            u"Update Chrome");

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, UpgradeNotificationHiddenWhenInvisible) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* upgrade_item =
      root->GetMenuItemByID(kActionUpgradeDialog);
  EXPECT_FALSE(upgrade_item);

  // Block section should be at index 0 and use standard block margins when the
  // notification is hidden.
  views::MenuItemView* block_item = root->GetSubmenu()->GetMenuItemAt(0);
  ASSERT_NE(block_item, nullptr);
  ASSERT_EQ(block_item->children().size(), 1u);
  auto* block_view =
      views::AsViewClass<AppMenuBlockView>(block_item->children()[0]);
  ASSERT_TRUE(block_view);
  const gfx::Insets* block_margins =
      block_view->GetProperty(views::kMarginsKey);
  ASSERT_TRUE(block_margins);
  EXPECT_EQ(*block_margins, ChromeLayoutProvider::Get()->GetInsetsMetric(
                                INSETS_ACTION_APP_MENU_BLOCK_MARGIN));

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}
#endif

TEST_F(ActionAppMenuTest, MenuItemVerticalMarginExpandedHeight) {
  actions::ActionItem* global_error_action =
      actions::ActionManager::Get().FindAction(
          kActionGlobalError, browser_actions_->root_action_item());
  ASSERT_NE(global_error_action, nullptr);
  global_error_action->SetVisible(true);

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  const auto* provider = ChromeLayoutProvider::Get();
  const int expected_normal_margin =
      (provider->GetDistanceMetric(DISTANCE_ACTION_APP_MENU_FULL_ITEM_HEIGHT) -
       provider->GetDistanceMetric(
           DISTANCE_ACTION_APP_MENU_DEFAULT_ICON_SIZE)) /
      2;
  const int expected_notification_margin =
      (provider->GetDistanceMetric(
           DISTANCE_ACTION_APP_MENU_MEDIUM_ITEM_HEIGHT) -
       provider->GetDistanceMetric(
           DISTANCE_ACTION_APP_MENU_DEFAULT_ICON_SIZE)) /
      2;
  const int expected_large_margin =
      (provider->GetDistanceMetric(DISTANCE_ACTION_APP_MENU_LARGE_ITEM_HEIGHT) -
       provider->GetDistanceMetric(
           DISTANCE_ACTION_APP_MENU_DEFAULT_ICON_SIZE)) /
      2;
#if !BUILDFLAG(IS_CHROMEOS)
  const int expected_profile_margin =
      (provider->GetDistanceMetric(
           DISTANCE_ACTION_APP_MENU_EXTRA_LARGE_ITEM_HEIGHT) -
       GetLayoutConstant(LayoutConstant::kAppMenuProfileRowAvatarIconSize)) /
      2;
#endif

  views::MenuItemView* global_error_item =
      root->GetMenuItemByID(kActionGlobalError);
  ASSERT_TRUE(global_error_item);
  EXPECT_EQ(global_error_item->GetTopMargin(), expected_notification_margin);
  EXPECT_EQ(global_error_item->GetBottomMargin(), expected_notification_margin);

#if !BUILDFLAG(IS_CHROMEOS)
  views::MenuItemView* profile_item =
      root->GetMenuItemByID(kActionProfileSubmenu);
  ASSERT_TRUE(profile_item);
  EXPECT_EQ(profile_item->GetTopMargin(), expected_profile_margin);
  EXPECT_EQ(profile_item->GetBottomMargin(), expected_profile_margin);
#endif

  views::MenuItemView* zoom_item = root->GetMenuItemByID(kActionZoomSubmenu);
  ASSERT_TRUE(zoom_item);
  EXPECT_EQ(zoom_item->GetTopMargin(), expected_large_margin);
  EXPECT_EQ(zoom_item->GetBottomMargin(), expected_large_margin);

  views::MenuItemView* print_item = root->GetMenuItemByID(kActionPrint);
  ASSERT_TRUE(print_item);
  EXPECT_EQ(print_item->GetTopMargin(), expected_normal_margin);
  EXPECT_EQ(print_item->GetBottomMargin(), expected_normal_margin);
  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
TEST_F(ActionAppMenuTest, DefaultBrowserNotificationRowStyling) {
  actions::ActionItem* default_browser_action =
      actions::ActionManager::Get().FindAction(
          kActionSetBrowserAsDefault, browser_actions_->root_action_item());
  ASSERT_NE(default_browser_action, nullptr);
  default_browser_action->SetVisible(true);

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* default_browser_item =
      root->GetMenuItemByID(kActionSetBrowserAsDefault);
  ASSERT_TRUE(default_browser_item);
  EXPECT_TRUE(default_browser_item->GetVisible());
  EXPECT_EQ(default_browser_item->title(), u"Set Chrome as default browser");

  // Default browser row should have container background with rounded top and
  // bottom corners.
  ASSERT_TRUE(default_browser_item->GetMenuItemBackground().has_value());
  EXPECT_EQ(default_browser_item->GetMenuItemBackground()->background_color_id,
            ui::kColorAppMenuUpgradeRowBackground);
  EXPECT_EQ(default_browser_item->GetMenuItemBackground()->top_radius, 12);
  EXPECT_EQ(default_browser_item->GetMenuItemBackground()->bottom_radius, 12);

  // Verify the following block section item has
  // DISTANCE_ACTION_APP_MENU_NOTIFICATION_MARGIN added to its top margin,
  // creating 12px of whitespace below the notification banner.
  views::MenuItemView* block_item = root->GetSubmenu()->GetMenuItemAt(1);
  ASSERT_NE(block_item, nullptr);
  ASSERT_EQ(block_item->children().size(), 1u);
  auto* block_view =
      views::AsViewClass<AppMenuBlockView>(block_item->children()[0]);
  ASSERT_TRUE(block_view);
  const gfx::Insets* block_margins =
      block_view->GetProperty(views::kMarginsKey);
  ASSERT_TRUE(block_margins);
  const auto* provider = ChromeLayoutProvider::Get();
  gfx::Insets expected_margins =
      provider->GetInsetsMetric(INSETS_ACTION_APP_MENU_BLOCK_MARGIN);
  expected_margins.set_top(expected_margins.top() +
                           provider->GetDistanceMetric(
                               DISTANCE_ACTION_APP_MENU_NOTIFICATION_MARGIN));
  EXPECT_EQ(*block_margins, expected_margins);

  // Verify block view preferred height and laid out height is 52dp (consistent
  // with no notification).
  EXPECT_EQ(block_view->GetPreferredSize({}).height(), 52);
  EXPECT_EQ(block_view->height(), 52);

  // Verify the 12px notification margin is applied outside the block view /
  // button border.
  EXPECT_EQ(block_view->y(), provider->GetDistanceMetric(
                                 DISTANCE_ACTION_APP_MENU_NOTIFICATION_MARGIN));

  // Verify each button has height of 52dp (does not increase height when menu
  // expands or when notification is shown).
  ASSERT_EQ(block_view->children().size(), 3u);
  for (views::View* child : block_view->children()) {
    auto* button = views::AsViewClass<AppMenuBlockButton>(child);
    ASSERT_TRUE(button);
    EXPECT_EQ(button->GetPreferredSize({}).height(), 52);
    EXPECT_EQ(button->height(), 52);
  }

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, DefaultBrowserNotificationHiddenWhenInvisible) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* default_browser_item =
      root->GetMenuItemByID(kActionSetBrowserAsDefault);
  EXPECT_FALSE(default_browser_item);

  // Block section should be at index 0 and use standard block margins when the
  // notification is hidden.
  views::MenuItemView* block_item = root->GetSubmenu()->GetMenuItemAt(0);
  ASSERT_NE(block_item, nullptr);
  ASSERT_EQ(block_item->children().size(), 1u);
  auto* block_view =
      views::AsViewClass<AppMenuBlockView>(block_item->children()[0]);
  ASSERT_TRUE(block_view);
  const gfx::Insets* block_margins =
      block_view->GetProperty(views::kMarginsKey);
  ASSERT_TRUE(block_margins);
  EXPECT_EQ(*block_margins, ChromeLayoutProvider::Get()->GetInsetsMetric(
                                INSETS_ACTION_APP_MENU_BLOCK_MARGIN));
}
#endif

TEST_F(ActionAppMenuTest, MenuItemNewBadgeProperty) {
  MockBrowserUserEducationInterface user_education(&mock_window_interface_);
  EXPECT_CALL(user_education,
              MaybeShowNewBadgeFor(testing::Ref(kTestNewBadgeFeature)))
      .WillOnce(testing::Return(
          user_education::DisplayNewBadge::create_for_test(true)));

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  actions::ActionItem* app_menu_root = actions::ActionManager::Get().FindAction(
      kActionAppMenuRoot, browser_actions_->root_action_item());
  ASSERT_NE(app_menu_root, nullptr);

  actions::BaseAction* print_action =
      FindBaseAction(app_menu_root, kActionPrint);
  ASSERT_NE(print_action, nullptr);
  print_action->SetProperty(AppMenuActionItem::kNewBadgeFeatureKey,
                            &kTestNewBadgeFeature);

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* print_item = root->GetMenuItemByID(kActionPrint);
  ASSERT_TRUE(print_item);
  EXPECT_EQ(print_item->new_badge_type(), ui::NewBadgeType::kNew);

  views::MenuItemView* downloads_item =
      root->GetMenuItemByID(kActionShowDownloadsPage);
  ASSERT_TRUE(downloads_item);
  EXPECT_EQ(downloads_item->new_badge_type(), std::nullopt);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

#if !BUILDFLAG(CHROME_FOR_TESTING)
TEST_F(ActionAppMenuTest, MenuItemIsAlertedProperty) {
  UserEducationServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), base::BindRepeating([](content::BrowserContext* context)
                                              -> std::unique_ptr<KeyedService> {
        return std::make_unique<UserEducationService>(
            Profile::FromBrowserContext(context), /*allows_promos=*/true);
      }));
  auto* const user_ed_service =
      UserEducationServiceFactory::GetForBrowserContext(profile_.get());
  user_education::TutorialDescription desc;
  desc.steps.push_back(user_education::TutorialDescription::BubbleStep(
                           AppMenuModel::kDownloadsMenuItem)
                           .SetBubbleBodyText(IDS_OK));
  user_ed_service->tutorial_registry().AddTutorial("TestTutorial",
                                                   std::move(desc));
  user_ed_service->tutorial_service()->StartTutorial(
      "TestTutorial", ui::ElementContext::CreateFakeContextForTesting(1));

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* downloads_item =
      root->GetMenuItemByID(kActionShowDownloadsPage);
  ASSERT_TRUE(downloads_item);
  EXPECT_TRUE(downloads_item->is_alerted());

  views::MenuItemView* print_item = root->GetMenuItemByID(kActionPrint);
  ASSERT_TRUE(print_item);
  EXPECT_FALSE(print_item->is_alerted());

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}
#endif  // !BUILDFLAG(CHROME_FOR_TESTING)

TEST_F(ActionAppMenuTest, MenuItemSecondaryTextProperty) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  actions::ActionItem* app_menu_root = actions::ActionManager::Get().FindAction(
      kActionAppMenuRoot, browser_actions_->root_action_item());
  ASSERT_NE(app_menu_root, nullptr);
  app_menu_root->ResetActionList();

  std::unique_ptr<actions::IndirectActionItem> print_indirect =
      AppMenuActionItem::CreateIndirect(
          kActionPrint, browser_actions_->root_action_item(),
          {.secondary_text = u"Print secondary text"});
  ASSERT_NE(print_indirect, nullptr);
  const std::u16string* secondary_text =
      print_indirect->GetProperty(AppMenuActionItem::kSecondaryTextKey);
  ASSERT_NE(secondary_text, nullptr);
  EXPECT_EQ(*secondary_text, u"Print secondary text");
  app_menu_root->AddChild(std::move(print_indirect));

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* print_item = root->GetMenuItemByID(kActionPrint);
  ASSERT_TRUE(print_item);
  EXPECT_EQ(print_item->secondary_title(), u"Print secondary text");

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

// A row shows its action's text with the mnemonic marker, and keeps it when the
// action changes.
TEST_F(ActionAppMenuTest, RowKeepsMnemonicTextWhenActionChanges) {
  actions::ActionItem* translate_action =
      actions::ActionManager::Get().FindAction(
          kActionShowTranslate, browser_actions_->root_action_item());
  ASSERT_NE(translate_action, nullptr);
  translate_action->SetText(u"&Translate");

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);
  views::MenuItemView* translate_item =
      root->GetMenuItemByID(kActionShowTranslate);
  ASSERT_TRUE(translate_item);
  EXPECT_EQ(translate_item->title(), u"&Translate");

  translate_action->SetEnabled(false);

  EXPECT_FALSE(translate_item->GetEnabled());
  EXPECT_EQ(translate_item->title(), u"&Translate");

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

// A row's text override is kept when its action changes.
TEST_F(ActionAppMenuTest, RowKeepsTextOverrideWhenActionChanges) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  actions::ActionItem* app_menu_root = actions::ActionManager::Get().FindAction(
      kActionAppMenuRoot, browser_actions_->root_action_item());
  ASSERT_NE(app_menu_root, nullptr);
  app_menu_root->ResetActionList();

  std::unique_ptr<actions::IndirectActionItem> print_indirect =
      AppMenuActionItem::CreateIndirect(kActionPrint,
                                        browser_actions_->root_action_item(),
                                        {.text_override = u"&Print override"});
  ASSERT_NE(print_indirect, nullptr);
  actions::ActionItem* print_action = print_indirect->GetActionItem();
  ASSERT_NE(print_action, nullptr);
  app_menu_root->AddChild(std::move(print_indirect));

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);
  views::MenuItemView* print_item = root->GetMenuItemByID(kActionPrint);
  ASSERT_TRUE(print_item);
  EXPECT_EQ(print_item->title(), u"&Print override");

  print_action->SetText(u"Changed");
  print_action->SetEnabled(false);

  EXPECT_FALSE(print_item->GetEnabled());
  EXPECT_EQ(print_item->title(), u"&Print override");

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, GlobalErrorNotificationRowStyling) {
  actions::ActionItem* global_error_action =
      actions::ActionManager::Get().FindAction(
          kActionGlobalError, browser_actions_->root_action_item());
  ASSERT_NE(global_error_action, nullptr);
  global_error_action->SetVisible(true);
  global_error_action->SetText(u"Extension error");

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* global_error_item =
      root->GetMenuItemByID(kActionGlobalError);
  ASSERT_TRUE(global_error_item);
  EXPECT_TRUE(global_error_item->GetVisible());
  EXPECT_EQ(global_error_item->title(), u"Extension error");

  ASSERT_TRUE(global_error_item->GetMenuItemBackground().has_value());
  EXPECT_EQ(global_error_item->GetMenuItemBackground()->background_color_id,
            ui::kColorAppMenuUpgradeRowBackground);
  EXPECT_EQ(global_error_item->GetMenuItemBackground()->top_radius, 12);
  EXPECT_EQ(global_error_item->GetMenuItemBackground()->bottom_radius, 12);

  views::MenuItemView* block_item = root->GetSubmenu()->GetMenuItemAt(1);
  ASSERT_NE(block_item, nullptr);
  ASSERT_EQ(block_item->children().size(), 1u);
  auto* block_view =
      views::AsViewClass<AppMenuBlockView>(block_item->children()[0]);
  ASSERT_TRUE(block_view);
  const gfx::Insets* block_margins =
      block_view->GetProperty(views::kMarginsKey);
  ASSERT_TRUE(block_margins);
  const auto* provider = ChromeLayoutProvider::Get();
  gfx::Insets expected_margins =
      provider->GetInsetsMetric(INSETS_ACTION_APP_MENU_BLOCK_MARGIN);
  expected_margins.set_top(expected_margins.top() +
                           provider->GetDistanceMetric(
                               DISTANCE_ACTION_APP_MENU_NOTIFICATION_MARGIN));
  EXPECT_EQ(*block_margins, expected_margins);

  // Verify block view preferred height and laid out height is 52dp (consistent
  // with no notification).
  EXPECT_EQ(block_view->GetPreferredSize({}).height(), 52);
  EXPECT_EQ(block_view->height(), 52);

  // Verify the 12px notification margin is applied outside the block view /
  // button border.
  EXPECT_EQ(block_view->y(), provider->GetDistanceMetric(
                                 DISTANCE_ACTION_APP_MENU_NOTIFICATION_MARGIN));

  // Verify each button has height of 52dp (does not increase height when menu
  // expands or when notification is shown).
  ASSERT_EQ(block_view->children().size(), 3u);
  for (views::View* child : block_view->children()) {
    auto* button = views::AsViewClass<AppMenuBlockButton>(child);
    ASSERT_TRUE(button);
    EXPECT_EQ(button->GetPreferredSize({}).height(), 52);
    EXPECT_EQ(button->height(), 52);
  }

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest,
       SafetyHubPrioritizedOverGlobalErrorAndDefaultBrowser) {
  SafetyHubMenuNotificationServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), base::BindRepeating([](content::BrowserContext* context)
                                              -> std::unique_ptr<KeyedService> {
        Profile* profile = Profile::FromBrowserContext(context);
        auto service = std::make_unique<SafetyHubMenuNotificationService>(
            profile->GetPrefs(), nullptr,
#if !BUILDFLAG(IS_ANDROID)
            nullptr,
#endif
            profile);
        auto getter = base::BindRepeating(
            []() -> std::optional<std::unique_ptr<SafetyHubResult>> {
              return std::make_unique<SafetyHubSafeBrowsingResult>(
                  SafeBrowsingState::kDisabledByUser);
            });
        service->UpdateResultGetterForTesting(
            safety_hub::SafetyHubModuleType::UNUSED_SITE_PERMISSIONS, getter);
        return service;
      }));

  actions::ActionItem* global_error_action =
      actions::ActionManager::Get().FindAction(
          kActionGlobalError, browser_actions_->root_action_item());
  ASSERT_NE(global_error_action, nullptr);
  global_error_action->SetVisible(true);

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
  actions::ActionItem* default_browser_action =
      actions::ActionManager::Get().FindAction(
          kActionSetBrowserAsDefault, browser_actions_->root_action_item());
  ASSERT_NE(default_browser_action, nullptr);
  default_browser_action->SetVisible(true);
#endif

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  // Only the Safety Hub notification should be populated in the menu, and it
  // should still round its bottom corners.
  views::MenuItemView* safety_hub_item =
      root->GetMenuItemByID(kActionOpenSafetyHub);
  ASSERT_TRUE(safety_hub_item);
  ASSERT_TRUE(safety_hub_item->GetMenuItemBackground().has_value());
  EXPECT_EQ(safety_hub_item->GetMenuItemBackground()->top_radius, 12);
  EXPECT_EQ(safety_hub_item->GetMenuItemBackground()->bottom_radius, 12);

  EXPECT_FALSE(root->GetMenuItemByID(kActionGlobalError));
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
  EXPECT_FALSE(root->GetMenuItemByID(kActionSetBrowserAsDefault));
#endif

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
TEST_F(ActionAppMenuTest, GlobalErrorPrioritizedOverDefaultBrowser) {
  actions::ActionItem* global_error_action =
      actions::ActionManager::Get().FindAction(
          kActionGlobalError, browser_actions_->root_action_item());
  ASSERT_NE(global_error_action, nullptr);
  global_error_action->SetVisible(true);

  actions::ActionItem* default_browser_action =
      actions::ActionManager::Get().FindAction(
          kActionSetBrowserAsDefault, browser_actions_->root_action_item());
  ASSERT_NE(default_browser_action, nullptr);
  default_browser_action->SetVisible(true);

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  // Only the Global Error notification should be populated in the menu, and it
  // should still round its bottom corners.
  views::MenuItemView* global_error_item =
      root->GetMenuItemByID(kActionGlobalError);
  ASSERT_TRUE(global_error_item);
  ASSERT_TRUE(global_error_item->GetMenuItemBackground().has_value());
  EXPECT_EQ(global_error_item->GetMenuItemBackground()->top_radius, 12);
  EXPECT_EQ(global_error_item->GetMenuItemBackground()->bottom_radius, 12);

  EXPECT_FALSE(root->GetMenuItemByID(kActionSetBrowserAsDefault));

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}
#endif

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(ActionAppMenuTest, MultipleNotificationsSeparatedBySpacingSeparator) {
  if (!browser_defaults::kShowUpgradeMenuItem) {
    GTEST_SKIP() << "Upgrade menu item is not supported on this platform.";
  }

  actions::ActionItem* upgrade_action =
      actions::ActionManager::Get().FindAction(
          kActionUpgradeDialog, browser_actions_->root_action_item());
  ASSERT_NE(upgrade_action, nullptr);
  upgrade_action->SetVisible(true);

  actions::ActionItem* global_error_action =
      actions::ActionManager::Get().FindAction(
          kActionGlobalError, browser_actions_->root_action_item());
  ASSERT_NE(global_error_action, nullptr);
  global_error_action->SetVisible(true);

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);
  views::SubmenuView* submenu = root->GetSubmenu();
  ASSERT_TRUE(submenu);

  views::MenuItemView* upgrade_item =
      root->GetMenuItemByID(kActionUpgradeDialog);
  ASSERT_TRUE(upgrade_item);
  ASSERT_TRUE(upgrade_item->GetMenuItemBackground().has_value());
  EXPECT_EQ(upgrade_item->GetMenuItemBackground()->top_radius, 12);
  EXPECT_EQ(upgrade_item->GetMenuItemBackground()->bottom_radius, 12);
  EXPECT_EQ(upgrade_item->GetMenuItemBackground()->top_padding, 0);
  EXPECT_EQ(upgrade_item->GetMenuItemBackground()->bottom_padding, 0);

  views::MenuItemView* global_error_item =
      root->GetMenuItemByID(kActionGlobalError);
  ASSERT_TRUE(global_error_item);
  ASSERT_TRUE(global_error_item->GetMenuItemBackground().has_value());
  EXPECT_EQ(global_error_item->GetMenuItemBackground()->top_radius, 12);
  EXPECT_EQ(global_error_item->GetMenuItemBackground()->bottom_radius, 12);
  EXPECT_EQ(global_error_item->GetMenuItemBackground()->top_padding, 0);
  EXPECT_EQ(global_error_item->GetMenuItemBackground()->bottom_padding, 0);

  views::View* header_container = upgrade_item->parent();
  ASSERT_NE(header_container, nullptr);
  ASSERT_GE(header_container->children().size(), 3u);
  EXPECT_EQ(header_container->children()[0], upgrade_item);
  auto* separator =
      views::AsViewClass<views::MenuSeparator>(header_container->children()[1]);
  ASSERT_NE(separator, nullptr);
  EXPECT_EQ(separator->GetType(), ui::MenuSeparatorType::SPACING_SEPARATOR);
  EXPECT_EQ(header_container->children()[2], global_error_item);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
TEST_F(ActionAppMenuTest,
       UpgradeAndScheduledRestartGroupedInSingleNotificationCard) {
  if (!browser_defaults::kShowUpgradeMenuItem) {
    GTEST_SKIP() << "Upgrade menu item is not supported on this platform.";
  }

  actions::ActionItem* upgrade_action =
      actions::ActionManager::Get().FindAction(
          kActionUpgradeDialog, browser_actions_->root_action_item());
  ASSERT_NE(upgrade_action, nullptr);
  upgrade_action->SetVisible(true);

  actions::ActionItem* scheduled_restart_action =
      actions::ActionManager::Get().FindAction(
          kActionScheduledRestartDialog, browser_actions_->root_action_item());
  ASSERT_NE(scheduled_restart_action, nullptr);
  scheduled_restart_action->SetVisible(true);

  actions::ActionItem* global_error_action =
      actions::ActionManager::Get().FindAction(
          kActionGlobalError, browser_actions_->root_action_item());
  ASSERT_NE(global_error_action, nullptr);
  global_error_action->SetVisible(true);

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);
  views::SubmenuView* submenu = root->GetSubmenu();
  ASSERT_TRUE(submenu);

  // When both upgrade and scheduled restart are available, the upgrade
  // notification is a single pinned submenu card containing "Relaunch now"
  // followed by "Schedule for later".
  views::MenuItemView* upgrade_submenu_item =
      root->GetMenuItemByID(kActionUpgradeSubmenu);
  ASSERT_TRUE(upgrade_submenu_item);
  EXPECT_EQ(upgrade_submenu_item->GetType(),
            views::MenuItemView::Type::kSubMenu);
  EXPECT_TRUE(upgrade_submenu_item->IsPinned());
  ASSERT_TRUE(upgrade_submenu_item->GetMenuItemBackground().has_value());
  EXPECT_EQ(upgrade_submenu_item->GetMenuItemBackground()->top_radius, 12);
  EXPECT_EQ(upgrade_submenu_item->GetMenuItemBackground()->bottom_radius, 12);

  ASSERT_TRUE(upgrade_submenu_item->HasSubmenu());
  const auto upgrade_submenu_items =
      upgrade_submenu_item->GetSubmenu()->GetMenuItems();
  ASSERT_EQ(upgrade_submenu_items.size(), 2u);

  views::MenuItemView* upgrade_item = upgrade_submenu_items[0];
  EXPECT_EQ(upgrade_item->GetCommand(), kActionUpgradeDialog);
  EXPECT_EQ(upgrade_item->title(),
            l10n_util::GetStringUTF16(IDS_RELAUNCH_RECOMMENDED_RESTART_NOW));

  views::MenuItemView* scheduled_restart_item = upgrade_submenu_items[1];
  EXPECT_EQ(scheduled_restart_item->GetCommand(),
            kActionScheduledRestartDialog);
  EXPECT_EQ(scheduled_restart_item->GetProperty(views::kElementIdentifierKey),
            AppMenuModel::kScheduledRestartMenuItem);
  EXPECT_EQ(scheduled_restart_item->title(),
            l10n_util::GetStringUTF16(IDS_SCHEDULED_RESTART_SUBMENU_ITEM));

  // Subsequent non-upgrade notifications remain in a separate card after a
  // spacing separator.
  views::MenuItemView* global_error_item =
      root->GetMenuItemByID(kActionGlobalError);
  ASSERT_TRUE(global_error_item);
  ASSERT_TRUE(global_error_item->GetMenuItemBackground().has_value());
  EXPECT_EQ(global_error_item->GetMenuItemBackground()->top_radius, 12);
  EXPECT_EQ(global_error_item->GetMenuItemBackground()->bottom_radius, 12);

  // Notification rows are pinned, so they live in the header container rather
  // than directly in the SubmenuView.
  views::View* header_container = upgrade_submenu_item->parent();
  ASSERT_NE(header_container, nullptr);
  ASSERT_GE(header_container->children().size(), 3u);
  EXPECT_EQ(header_container->children()[0], upgrade_submenu_item);
  auto* separator =
      views::AsViewClass<views::MenuSeparator>(header_container->children()[1]);
  ASSERT_NE(separator, nullptr);
  EXPECT_EQ(separator->GetType(), ui::MenuSeparatorType::SPACING_SEPARATOR);
  EXPECT_EQ(header_container->children()[2], global_error_item);

  base::HistogramTester histogram_tester;
  EXPECT_CALL(mock_action_invoked_, Call(kActionScheduledRestartDialog, _, _));
  menu.ExecuteCommand(kActionScheduledRestartDialog, /*mouse_event_flags=*/0);
  histogram_tester.ExpectBucketCount("WrenchMenu.MenuAction",
                                     MENU_ACTION_SCHEDULED_RESTART_DIALOG, 1);
  histogram_tester.ExpectTotalCount(
      "WrenchMenu.TimeToAction.ScheduledRestartDialog", 1);

  EXPECT_CALL(on_menu_closed, Run());
  menu.CloseMenu();
}
#endif

TEST_F(ActionAppMenuTest, MenuOpenAndCommandExecutionMetrics) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  base::MockCallback<base::RepeatingClosure> on_menu_closed;

  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  EXPECT_EQ(user_action_tester.GetActionCount("ShowAppMenu"), 1);
  histogram_tester.ExpectBucketCount("WrenchMenu.MenuAction",
                                     MENU_ACTION_MENU_OPENED, 1);

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* tab_groups_item =
      root->GetMenuItemByID(kActionSavedTabGroupsSubmenu);
  ASSERT_TRUE(tab_groups_item);
  menu.WillShowMenu(tab_groups_item);

  histogram_tester.ExpectBucketCount("WrenchMenu.MenuAction",
                                     MENU_ACTION_SHOW_SAVED_TAB_GROUPS, 1);
  histogram_tester.ExpectTotalCount(
      "WrenchMenu.TimeToAction.ShowSavedTabGroups", 1);

  menu.WillShowMenu(tab_groups_item);

  histogram_tester.ExpectBucketCount("WrenchMenu.MenuAction",
                                     MENU_ACTION_SHOW_SAVED_TAB_GROUPS, 2);
  histogram_tester.ExpectTotalCount(
      "WrenchMenu.TimeToAction.ShowSavedTabGroups", 2);

  EXPECT_CALL(mock_action_invoked_, Call(kActionPrint, testing::_, testing::_))
      .Times(1);
  menu.ExecuteCommand(kActionPrint, /*mouse_event_flags=*/0);

  histogram_tester.ExpectBucketCount("WrenchMenu.MenuAction", MENU_ACTION_PRINT,
                                     1);
  histogram_tester.ExpectTotalCount("WrenchMenu.TimeToAction.Print", 1);
  histogram_tester.ExpectTotalCount("WrenchMenu.TimeToAction", 1);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, OtherDeviceTabsSubmenuOpenMetrics) {
  base::test::ScopedFeatureList feature_list(syncer::kCrossDeviceTabsInAppMenu);
  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(profile_.get()), "test@example.com",
      signin::ConsentLevel::kSignin);

  base::HistogramTester histogram_tester;
  base::MockCallback<base::RepeatingClosure> on_menu_closed;

  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* other_device_tabs_item =
      root->GetMenuItemByID(kActionOtherDeviceTabsSubmenu);
  ASSERT_TRUE(other_device_tabs_item);
  menu.WillShowMenu(other_device_tabs_item);
  histogram_tester.ExpectBucketCount("WrenchMenu.MenuAction",
                                     MENU_ACTION_SHOW_OTHER_DEVICE_TABS, 1);

  menu.WillShowMenu(other_device_tabs_item);
  histogram_tester.ExpectBucketCount("WrenchMenu.MenuAction",
                                     MENU_ACTION_SHOW_OTHER_DEVICE_TABS, 2);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, ManageSkillsMetrics) {
  actions::ActionItem* skills_and_extensions_action =
      actions::ActionManager::Get().FindAction(
          kActionSkillsAndExtensionsSubmenu,
          browser_actions_->root_action_item());
  ASSERT_NE(skills_and_extensions_action, nullptr);
  skills_and_extensions_action->SetVisible(true);

  base::HistogramTester histogram_tester;
  base::MockCallback<base::RepeatingClosure> on_menu_closed;

  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* skills_and_extensions_item =
      root->GetMenuItemByID(kActionSkillsAndExtensionsSubmenu);
  ASSERT_TRUE(skills_and_extensions_item);
  menu.WillShowMenu(skills_and_extensions_item);

  histogram_tester.ExpectBucketCount("WrenchMenu.MenuAction",
                                     MENU_ACTION_SHOW_SKILLS_AND_EXTENSIONS, 1);
  histogram_tester.ExpectTotalCount(
      "WrenchMenu.TimeToAction.ShowSkillsAndExtensions", 1);

  EXPECT_CALL(mock_action_invoked_,
              Call(kActionManageSkills, testing::_, testing::_))
      .Times(1);
  menu.ExecuteCommand(kActionManageSkills, /*mouse_event_flags=*/0);

  histogram_tester.ExpectBucketCount("WrenchMenu.MenuAction",
                                     MENU_ACTION_MANAGE_SKILLS, 1);
  histogram_tester.ExpectTotalCount("WrenchMenu.TimeToAction.ManageSkills", 1);
  histogram_tester.ExpectTotalCount("WrenchMenu.TimeToAction", 1);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, ZoomAndBlockButtonMetrics) {
  base::HistogramTester histogram_tester;
  base::MockCallback<base::RepeatingClosure> on_menu_closed;

  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* zoom_item = root->GetMenuItemByID(kActionZoomSubmenu);
  ASSERT_TRUE(zoom_item);
  auto* zoom_view =
      views::AsViewClass<AppMenuZoomView>(zoom_item->children()[0]);
  ASSERT_TRUE(zoom_view);

  EXPECT_CALL(mock_action_invoked_,
              Call(kActionZoomPlus, testing::_, testing::_))
      .Times(2);
  views::test::ButtonTestApi(zoom_view->zoom_plus_button_for_testing())
      .NotifyDefaultMouseClick();
  // Second click while menu stays open should not record a duplicate
  // TimeToAction or ZoomPlus action.
  views::test::ButtonTestApi(zoom_view->zoom_plus_button_for_testing())
      .NotifyDefaultMouseClick();

  histogram_tester.ExpectBucketCount("WrenchMenu.MenuAction",
                                     MENU_ACTION_ZOOM_PLUS, 1);
  histogram_tester.ExpectTotalCount("WrenchMenu.TimeToAction.ZoomPlus", 1);
  histogram_tester.ExpectTotalCount("WrenchMenu.TimeToAction", 1);

  // Clicking a block button closes the menu and records its MenuAction,
  // without recording a second TimeToAction.
  views::MenuItemView* block_item = root->GetSubmenu()->GetMenuItemAt(0);
  ASSERT_NE(block_item, nullptr);
  auto* block_section_view =
      views::AsViewClass<AppMenuBlockView>(block_item->children()[0]);
  ASSERT_TRUE(block_section_view);
  auto* new_tab_button =
      views::AsViewClass<AppMenuBlockButton>(block_section_view->children()[0]);
  ASSERT_TRUE(new_tab_button);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  EXPECT_CALL(mock_action_invoked_, Call(kActionNewTab, testing::_, testing::_))
      .Times(1);
  views::test::ButtonTestApi(new_tab_button).NotifyDefaultMouseClick();

  histogram_tester.ExpectBucketCount("WrenchMenu.MenuAction",
                                     MENU_ACTION_NEW_TAB, 1);
  histogram_tester.ExpectTotalCount("WrenchMenu.TimeToAction.NewTab", 0);
  histogram_tester.ExpectTotalCount("WrenchMenu.TimeToAction", 1);
}

// Regression test for b/576555601: invoking a zoom row button action (such as
// fullscreen) can synchronously close and destroy ActionAppMenu while
// MenuController is still on the stack and defers MenuRunnerImpl and
// AppMenuZoomView destruction.
TEST_F(ActionAppMenuTest, ZoomButtonDestroyingMenuDuringEventDispatch) {
  widget_->Show();
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  auto menu = std::make_unique<ActionAppMenu>(&mock_window_interface_,
                                              on_menu_closed.Get());
  menu->RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu->IsShowing());

  views::MenuItemView* root = menu->root_menu_item_for_testing();
  ASSERT_TRUE(root);
  views::MenuItemView* zoom_item = root->GetMenuItemByID(kActionZoomSubmenu);
  ASSERT_TRUE(zoom_item);
  zoom_item->ScrollViewToVisible();
  auto* zoom_view =
      views::AsViewClass<AppMenuZoomView>(zoom_item->children()[0]);
  ASSERT_TRUE(zoom_view);
  views::ImageButton* plus_button = zoom_view->zoom_plus_button_for_testing();
  ASSERT_TRUE(plus_button);

  views::Widget* menu_widget = zoom_view->GetWidget();
  ASSERT_TRUE(menu_widget);
  menu_widget->LayoutRootViewIfNecessary();
  // Scrolling away from the top reveals the scroll-up button and shrinks the
  // viewport on layout, so scroll once more into the post-layout viewport.
  zoom_item->ScrollViewToVisible();
  menu_widget->LayoutRootViewIfNecessary();

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  EXPECT_CALL(mock_action_invoked_,
              Call(kActionZoomPlus, testing::_, testing::_))
      .Times(1)
      .WillOnce([&](actions::ActionId, actions::ActionItem*,
                    actions::ActionInvocationContext) {
        // Synchronously close and destroy ActionAppMenu (matching
        // AppMenuButton::CloseMenu()) while MenuController is handling the
        // mouse release event, deferring MenuRunnerImpl and AppMenuZoomView
        // destruction until OnMouseReleased() unwinds.
        menu->CloseMenu();
        menu.reset();
        // Clicking the still-alive button while ActionAppMenu is destroyed must
        // be a safe no-op rather than dereferencing freed ActionAppMenu state.
        views::test::ButtonTestApi(plus_button).NotifyDefaultMouseClick();
      });

  const gfx::Point point_in_screen =
      plus_button->GetBoundsInScreen().CenterPoint();
  gfx::Point point_in_menu = point_in_screen;
  views::View::ConvertPointFromScreen(menu_widget->GetRootView(),
                                      &point_in_menu);

  ui::MouseEvent press_event(
      ui::EventType::kMousePressed, point_in_menu, point_in_screen,
      base::TimeTicks(), ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
  menu_widget->OnMouseEvent(&press_event);

  ui::MouseEvent release_event(
      ui::EventType::kMouseReleased, point_in_menu, point_in_screen,
      base::TimeTicks(), ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
  menu_widget->OnMouseEvent(&release_event);

  EXPECT_EQ(menu, nullptr);
}

TEST_F(ActionAppMenuTest, SafetyHubNotificationMetrics) {
  SafetyHubMenuNotificationServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), base::BindRepeating([](content::BrowserContext* context)
                                              -> std::unique_ptr<KeyedService> {
        Profile* profile = Profile::FromBrowserContext(context);
        auto service = std::make_unique<SafetyHubMenuNotificationService>(
            profile->GetPrefs(), nullptr,
#if !BUILDFLAG(IS_ANDROID)
            nullptr,
#endif
            profile);
        auto getter = base::BindRepeating(
            []() -> std::optional<std::unique_ptr<SafetyHubResult>> {
              return std::make_unique<SafetyHubSafeBrowsingResult>(
                  SafeBrowsingState::kDisabledByUser);
            });
        service->UpdateResultGetterForTesting(
            safety_hub::SafetyHubModuleType::UNUSED_SITE_PERMISSIONS, getter);
        return service;
      }));

  base::HistogramTester histogram_tester;
  base::MockCallback<base::RepeatingClosure> on_menu_closed;

  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  histogram_tester.ExpectUniqueSample(
      "Settings.SafetyHub.Impression",
      safety_hub::SafetyHubSurfaces::kThreeDotMenu, 1);
  histogram_tester.ExpectUniqueSample(
      "Settings.SafetyHub.EntryPointImpression",
      safety_hub::SafetyHubEntryPoint::kMenuNotifications, 1);
  histogram_tester.ExpectUniqueSample(
      "Settings.SafetyHub.MenuNotificationImpression",
      safety_hub::SafetyHubModuleType::UNUSED_SITE_PERMISSIONS, 1);

  EXPECT_CALL(mock_action_invoked_,
              Call(kActionOpenSafetyHub, testing::_, testing::_))
      .WillOnce([this](actions::ActionId id, actions::ActionItem* item,
                       actions::ActionInvocationContext context) {
        EXPECT_EQ(
            context.GetProperty(AppMenuActionItem::kActionParamKey),
            static_cast<int>(
                safety_hub::SafetyHubModuleType::UNUSED_SITE_PERMISSIONS));
        safety_hub_util::LogMenuNotificationClicked(
            profile_.get(),
            static_cast<safety_hub::SafetyHubModuleType>(
                context.GetProperty(AppMenuActionItem::kActionParamKey)));
      });
  menu.ExecuteCommand(kActionOpenSafetyHub, /*mouse_event_flags=*/0);

  histogram_tester.ExpectUniqueSample(
      "Settings.SafetyHub.Interaction",
      safety_hub::SafetyHubSurfaces::kThreeDotMenu, 1);
  histogram_tester.ExpectUniqueSample(
      "Settings.SafetyHub.EntryPointInteraction",
      safety_hub::SafetyHubEntryPoint::kMenuNotifications, 1);
  histogram_tester.ExpectUniqueSample(
      "Settings.SafetyHub.MenuNotificationClicked",
      safety_hub::SafetyHubModuleType::UNUSED_SITE_PERMISSIONS, 1);
  histogram_tester.ExpectBucketCount("WrenchMenu.MenuAction",
                                     MENU_ACTION_SHOW_SAFETY_HUB, 1);
  histogram_tester.ExpectTotalCount(
      "WrenchMenu.TimeToAction.SafetyHubNotificationOpenSafetyHub", 1);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, RecentTabsDynamicMenuMetrics) {
  base::UserActionTester user_action_tester;
  RecentTabsDynamicMenu dynamic_menu(&mock_window_interface_,
                                     &mock_drag_and_drop_host_);
  auto parent = actions::ActionItem::Builder().Build();

  RecentTabItem local_tab(RecentTabItem::Type::kTab, u"Local Tab");
  local_tab.set_is_local(true);
  local_tab.set_session_id(SessionID::FromSerializedValue(1));

  RecentTabItem window_item(RecentTabItem::Type::kWindow, u"Restore Window");
  window_item.set_session_id(SessionID::FromSerializedValue(2));

  RecentTabItem group_item(RecentTabItem::Type::kGroup, u"Restore Group");
  group_item.set_session_id(SessionID::FromSerializedValue(3));

  RecentTabItem split_item(RecentTabItem::Type::kSplit, u"Restore Split");
  split_item.set_session_id(SessionID::FromSerializedValue(4));

  dynamic_menu.CreateRecentTabsActionForTesting(
      parent.get(), {local_tab, window_item, group_item, split_item});

  const auto& children = parent->GetChildren().children();
  ASSERT_EQ(children.size(), 4u);

  children[0]->GetActionItem()->InvokeAction();
  EXPECT_EQ(
      user_action_tester.GetActionCount("WrenchMenu_OpenRecentTabFromLocal"),
      1);

  children[1]->GetActionItem()->InvokeAction();
  EXPECT_EQ(user_action_tester.GetActionCount("WrenchMenu_OpenRecentWindow"),
            1);

  children[2]->GetActionItem()->InvokeAction();
  EXPECT_EQ(user_action_tester.GetActionCount("WrenchMenu_OpenRecentGroup"), 1);

  children[3]->GetActionItem()->InvokeAction();
  EXPECT_EQ(user_action_tester.GetActionCount("WrenchMenu_OpenRecentSplit"), 1);
}

TEST_F(ActionAppMenuTest, SavedTabGroupsAndSidePanelMetrics) {
  base::UserActionTester user_action_tester;
  base::HistogramTester histogram_tester;
  base::MockCallback<base::RepeatingClosure> on_menu_closed;

  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* tab_groups_item =
      root->GetMenuItemByID(kActionSavedTabGroupsSubmenu);
  ASSERT_TRUE(tab_groups_item);
  menu.WillShowMenu(tab_groups_item);

  EXPECT_CALL(mock_action_invoked_,
              Call(kActionCreateNewTabGroup, testing::_, testing::_))
      .Times(1);
  menu.ExecuteCommand(kActionCreateNewTabGroup, /*mouse_event_flags=*/0);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "TabGroups_SavedTabGroups_"
                "CreateNewGroupTriggeredFromTabGroupsAppMenu"),
            1);
  histogram_tester.ExpectBucketCount("WrenchMenu.MenuAction",
                                     MENU_ACTION_CREATE_NEW_TAB_GROUP, 1);
  histogram_tester.ExpectTotalCount("WrenchMenu.TimeToAction.CreateNewTabGroup",
                                    1);
  histogram_tester.ExpectTotalCount("WrenchMenu.TimeToAction", 1);

  actions::ActionInvocationContext captured_context;
  EXPECT_CALL(mock_action_invoked_,
              Call(kActionShowReadingModeSidePanel, testing::_, testing::_))
      .WillOnce([&captured_context](actions::ActionId id,
                                    actions::ActionItem* item,
                                    actions::ActionInvocationContext context) {
        captured_context = std::move(context);
      });
  menu.ExecuteCommand(kActionShowReadingModeSidePanel, /*mouse_event_flags=*/0);
  EXPECT_EQ(static_cast<SidePanelOpenTrigger>(
                captured_context.GetProperty(kSidePanelOpenTriggerKey)),
            SidePanelOpenTrigger::kAppMenu);
  EXPECT_EQ(captured_context.GetProperty(chrome::kActionInvocationSourceKey),
            chrome::ActionInvocationSource::kAppMenu);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, TabsFromOtherDevicesAndSendTabToSelfMetrics) {
  base::HistogramTester histogram_tester;

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  // TargetDeviceCount should not be logged when the menu hierarchy is
  // constructed.
  histogram_tester.ExpectTotalCount(
      "Sharing.SendTabToSelf.TargetDeviceCount.ShareMenu", 0);
  menu_manager.OnMenuClosed();

  // Logging kActionSidePanelShowTabsFromOtherDevices should record
  // WrenchMenu.MenuAction, its per-action TimeToAction variant, and
  // WrenchMenu.TimeToAction.
  ActionAppMenuMetrics metrics;
  metrics.OnMenuOpened();
  auto tabs_from_other_devices =
      actions::ActionItem::Builder()
          .SetActionId(kActionSidePanelShowTabsFromOtherDevices)
          .Build();
  metrics.LogMenuAction(tabs_from_other_devices.get());
  histogram_tester.ExpectBucketCount(
      "WrenchMenu.MenuAction",
      MENU_ACTION_SHOW_TABS_FROM_OTHER_DEVICES_SIDE_PANEL, 1);
  histogram_tester.ExpectTotalCount(
      "WrenchMenu.TimeToAction.ShowTabsFromOtherDevicesSidePanel", 1);
  histogram_tester.ExpectTotalCount("WrenchMenu.TimeToAction", 1);
}

// Verifies that opening the Send Tab to Self submenu in ActionAppMenu records
// the target device count on submenu display (not on menu creation) and that
// executing a dynamic device row logs the SendToDevices app menu metrics.
TEST_F(ActionAppMenuTest, SendTabToSelfSubmenuShowsAndExecutesLogsMetrics) {
  content::RenderViewHostTestEnabler rvh_test_enabler;
  base::test::ScopedFeatureList scoped_feature_list(
      send_tab_to_self::kSendTabToSelfEnhancedDesktopUIv2);

  auto* sync_service =
      static_cast<send_tab_to_self::StubSendTabToSelfSyncService*>(
          SendTabToSelfSyncServiceFactory::GetInstance()
              ->SetTestingFactoryAndUse(
                  profile_.get(),
                  base::BindRepeating([](content::BrowserContext*)
                                          -> std::unique_ptr<KeyedService> {
                    return std::make_unique<
                        send_tab_to_self::StubSendTabToSelfSyncService>();
                  })));
  sync_service->SetEntryPointDisplayReason(
      send_tab_to_self::EntryPointDisplayReason::kOfferFeature);
  sync_service->GetFakeSendTabToSelfModel()->SetTargetDeviceInfoSortedList(
      {syncer::RemoteDeviceInfo(
           "My Phone", "guid1", syncer::DeviceInfo::FormFactor::kPhone,
           syncer::DeviceInfo::OsType::kAndroid, base::Time::Now(),
           /*has_high_precision_timestamp=*/false),
       syncer::RemoteDeviceInfo(
           "Work Laptop", "guid2", syncer::DeviceInfo::FormFactor::kDesktop,
           syncer::DeviceInfo::OsType::kLinux, base::Time::Now(),
           /*has_high_precision_timestamp=*/false)});

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  content::WebContentsTester::For(web_contents.get())
      ->NavigateAndCommit(GURL("https://example.com"));
  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetContents()).WillByDefault(Return(web_contents.get()));
  ON_CALL(mock_window_interface_, GetActiveTabInterface())
      .WillByDefault(Return(&mock_tab));

  base::HistogramTester histogram_tester;
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  // Target device count is not logged until the submenu itself is shown.
  histogram_tester.ExpectTotalCount(
      "Sharing.SendTabToSelf.TargetDeviceCount.ShareMenu", 0);

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_NE(root, nullptr);
  views::MenuItemView* stts_item = root->GetMenuItemByID(kActionSendTabToSelf);
  ASSERT_NE(stts_item, nullptr);
  ASSERT_TRUE(stts_item->HasSubmenu());

  menu.WillShowMenu(stts_item);
  histogram_tester.ExpectUniqueSample(
      "Sharing.SendTabToSelf.TargetDeviceCount",
      send_tab_to_self::SendTabToSelfDeviceCount::kTwoDevices, 1);
  histogram_tester.ExpectUniqueSample(
      "Sharing.SendTabToSelf.TargetDeviceCount.ShareMenu",
      send_tab_to_self::SendTabToSelfDeviceCount::kTwoDevices, 1);

  const auto& stts_items = stts_item->GetSubmenu()->GetMenuItems();
  ASSERT_GE(stts_items.size(), 2u);
  menu.ExecuteCommand(stts_items[0]->GetCommand(), /*mouse_event_flags=*/0);

  histogram_tester.ExpectBucketCount("WrenchMenu.MenuAction",
                                     MENU_ACTION_SEND_TO_DEVICES, 1);
  histogram_tester.ExpectTotalCount("WrenchMenu.TimeToAction.SendToDevices", 1);
  histogram_tester.ExpectTotalCount("WrenchMenu.TimeToAction", 1);
  histogram_tester.ExpectUniqueSample(
      "Sharing.SendTabToSelf.InvokedEntryPoint",
      send_tab_to_self::ShareEntryPoint::kShareMenu, 1);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

class MockAppMenuDragAndDropDelegate : public AppMenuDragAndDropDelegate {
 public:
  MOCK_METHOD(bool,
              GetDropFormats,
              (actions::BaseAction*, int*, std::set<ui::ClipboardFormatType>*),
              (override));
  MOCK_METHOD(bool, AreDropTypesRequired, (actions::BaseAction*), (override));
  MOCK_METHOD(bool,
              CanDrop,
              (actions::BaseAction*, const ui::OSExchangeData&),
              (override));
  MOCK_METHOD(ui::mojom::DragOperation,
              GetDropOperation,
              (actions::BaseAction*,
               const ui::DropTargetEvent&,
               views::MenuDelegate::DropPosition*),
              (override));
  MOCK_METHOD(views::View::DropCallback,
              GetDropCallback,
              (actions::BaseAction*,
               views::MenuDelegate::DropPosition,
               const ui::DropTargetEvent&),
              (override));
  MOCK_METHOD(bool, CanDrag, (actions::BaseAction*), (override));
  MOCK_METHOD(void,
              WriteDragData,
              (actions::BaseAction*, ui::OSExchangeData*),
              (override));
  MOCK_METHOD(int, GetDragOperations, (actions::BaseAction*), (override));
};

TEST_F(ActionAppMenuTest, DragAndDropDelegateForwarding) {
  testing::StrictMock<MockAppMenuDragAndDropDelegate> mock_delegate;
  base::MockCallback<base::RepeatingClosure> on_menu_closed;

  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  actions::ActionItem* app_menu_root = actions::ActionManager::Get().FindAction(
      kActionAppMenuRoot,
      BrowserActions::From(&mock_window_interface_)->root_action_item());
  ASSERT_TRUE(app_menu_root);

  auto submenu_action = actions::ActionItem::Builder()
                            .SetText(u"Test DnD Submenu")
                            .SetProperty(AppMenuActionItem::kIsSubmenuKey, true)
                            .SetPopulateChildrenCallback(base::DoNothing())
                            .Build();
  submenu_action->SetProperty(
      AppMenuActionItem::kDragAndDropDelegateKey,
      static_cast<AppMenuDragAndDropDelegate*>(&mock_delegate));

  auto* item_a_action = submenu_action->AddChild(
      actions::ActionItem::Builder().SetText(u"Item A").Build());
  AddChildBeforeFooter(app_menu_root, std::move(submenu_action));

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* submenu_item = nullptr;
  for (views::MenuItemView* item : root->GetSubmenu()->GetMenuItems()) {
    if (item->title() == u"Test DnD Submenu") {
      submenu_item = item;
      break;
    }
  }
  ASSERT_TRUE(submenu_item);
  ASSERT_TRUE(submenu_item->HasSubmenu());
  menu.WillShowMenu(submenu_item);
  ASSERT_EQ(submenu_item->GetSubmenu()->GetMenuItems().size(), 1u);
  views::MenuItemView* item_a_view =
      submenu_item->GetSubmenu()->GetMenuItemAt(0);
  EXPECT_EQ(item_a_view->title(), u"Item A");

  // Verify drag-and-drop calls on child MenuItemView route to mock_delegate
  // with item_a_action.
  int formats = 0;
  std::set<ui::ClipboardFormatType> format_types;
  EXPECT_CALL(mock_delegate,
              GetDropFormats(item_a_action, &formats, &format_types))
      .WillOnce(testing::Return(true));
  EXPECT_TRUE(menu.GetDropFormats(item_a_view, &formats, &format_types));

  EXPECT_CALL(mock_delegate, AreDropTypesRequired(item_a_action))
      .WillOnce(testing::Return(true));
  EXPECT_TRUE(menu.AreDropTypesRequired(item_a_view));

  ui::OSExchangeData data;
  EXPECT_CALL(mock_delegate, CanDrop(item_a_action, testing::_))
      .WillOnce(testing::Return(true));
  EXPECT_TRUE(menu.CanDrop(item_a_view, data));

  ui::DropTargetEvent drop_event(data, gfx::PointF(), gfx::PointF(),
                                 ui::DragDropTypes::DRAG_MOVE);
  views::MenuDelegate::DropPosition position =
      views::MenuDelegate::DropPosition::kBefore;
  EXPECT_CALL(mock_delegate,
              GetDropOperation(item_a_action, testing::_, &position))
      .WillOnce(testing::Return(ui::mojom::DragOperation::kMove));
  EXPECT_EQ(menu.GetDropOperation(item_a_view, drop_event, &position),
            ui::mojom::DragOperation::kMove);

  bool drop_callback_ran = false;
  EXPECT_CALL(mock_delegate,
              GetDropCallback(item_a_action, position, testing::_))
      .WillOnce(testing::Return(base::BindLambdaForTesting(
          [&](const ui::DropTargetEvent&, ui::mojom::DragOperation& output_op,
              std::unique_ptr<ui::LayerTreeOwner>) {
            drop_callback_ran = true;
            output_op = ui::mojom::DragOperation::kMove;
          })));
  views::View::DropCallback cb =
      menu.GetDropCallback(item_a_view, position, drop_event);
  ui::mojom::DragOperation output_op = ui::mojom::DragOperation::kNone;
  std::move(cb).Run(drop_event, output_op, nullptr);
  EXPECT_TRUE(drop_callback_ran);
  EXPECT_EQ(output_op, ui::mojom::DragOperation::kMove);

  EXPECT_CALL(mock_delegate, CanDrag(item_a_action))
      .WillOnce(testing::Return(true));
  EXPECT_TRUE(menu.CanDrag(item_a_view));

  EXPECT_CALL(mock_delegate, WriteDragData(item_a_action, &data));
  menu.WriteDragData(item_a_view, &data);

  EXPECT_CALL(mock_delegate, GetDragOperations(item_a_action))
      .WillOnce(testing::Return(ui::DragDropTypes::DRAG_MOVE));
  EXPECT_EQ(menu.GetDragOperations(item_a_view), ui::DragDropTypes::DRAG_MOVE);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, UpdateMenuItem) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;

  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  actions::ActionItem* app_menu_root = actions::ActionManager::Get().FindAction(
      kActionAppMenuRoot,
      BrowserActions::From(&mock_window_interface_)->root_action_item());
  ASSERT_TRUE(app_menu_root);

  bool item_a_invoked = false;
  bool item_b_invoked = false;
  actions::BaseAction* item_a_action = nullptr;
  auto submenu_action = actions::ActionItem::Builder()
                            .SetText(u"Test Update Submenu")
                            .SetProperty(AppMenuActionItem::kIsSubmenuKey, true)
                            .Build();
  item_a_action = submenu_action->AddChild(
      actions::ActionItem::Builder()
          .SetText(u"Item A")
          .SetInvokeActionCallback(base::BindLambdaForTesting(
              [&](actions::ActionItem*, actions::ActionInvocationContext) {
                item_a_invoked = true;
              }))
          .Build());
  actions::BaseAction* submenu_action_ptr =
      AddChildBeforeFooter(app_menu_root, std::move(submenu_action));

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* submenu_item = nullptr;
  for (views::MenuItemView* item : root->GetSubmenu()->GetMenuItems()) {
    if (item->title() == u"Test Update Submenu") {
      submenu_item = item;
      break;
    }
  }
  ASSERT_TRUE(submenu_item);
  ASSERT_TRUE(submenu_item->HasSubmenu());
  menu.WillShowMenu(submenu_item);
  ASSERT_EQ(submenu_item->GetSubmenu()->GetMenuItems().size(), 1u);

  // Add Item B after Item A.
  actions::BaseAction* item_b_action = submenu_action_ptr->AddChild(
      actions::ActionItem::Builder()
          .SetText(u"Item B")
          .SetInvokeActionCallback(base::BindLambdaForTesting(
              [&](actions::ActionItem*, actions::ActionInvocationContext) {
                item_b_invoked = true;
              }))
          .Build());
  menu.UpdateMenuItem(item_b_action, submenu_action_ptr, item_a_action);

  ASSERT_EQ(submenu_item->GetSubmenu()->GetMenuItems().size(), 2u);
  EXPECT_EQ(submenu_item->GetSubmenu()->GetMenuItemAt(0)->title(), u"Item A");
  EXPECT_EQ(submenu_item->GetSubmenu()->GetMenuItemAt(1)->title(), u"Item B");

  // Move Item B before Item A.
  menu.UpdateMenuItem(item_b_action, submenu_action_ptr,
                      /*insert_after=*/nullptr);
  ASSERT_EQ(submenu_item->GetSubmenu()->GetMenuItems().size(), 2u);
  EXPECT_EQ(submenu_item->GetSubmenu()->GetMenuItemAt(0)->title(), u"Item B");
  EXPECT_EQ(submenu_item->GetSubmenu()->GetMenuItemAt(1)->title(), u"Item A");

  menu.ExecuteCommand(
      submenu_item->GetSubmenu()->GetMenuItemAt(0)->GetCommand(), ui::EF_NONE);
  EXPECT_TRUE(item_b_invoked);
  menu.ExecuteCommand(
      submenu_item->GetSubmenu()->GetMenuItemAt(1)->GetCommand(), ui::EF_NONE);
  EXPECT_TRUE(item_a_invoked);

  // Remove Item B.
  menu.UpdateMenuItem(item_b_action, /*target_parent_action=*/nullptr);
  ASSERT_EQ(submenu_item->GetSubmenu()->GetMenuItems().size(), 1u);
  EXPECT_EQ(submenu_item->GetSubmenu()->GetMenuItemAt(0)->title(), u"Item A");

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, RebuildSubmenu) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;

  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  actions::ActionItem* app_menu_root = actions::ActionManager::Get().FindAction(
      kActionAppMenuRoot,
      BrowserActions::From(&mock_window_interface_)->root_action_item());
  ASSERT_TRUE(app_menu_root);

  // Past the last real action ID, so it's unused and needs no registration.
  constexpr actions::ActionId submenu_id = kChromeActionsEnd;
  std::vector<std::u16string> labels = {u"Item A"};
  std::u16string invoked;
  auto submenu_action =
      actions::ActionItem::Builder()
          .SetActionId(submenu_id)
          .SetText(u"Test Rebuild Submenu")
          .SetProperty(AppMenuActionItem::kIsSubmenuKey, true)
          .SetPopulateChildrenCallback(
              base::BindLambdaForTesting([&](actions::BaseAction* parent) {
                parent->ResetActionList();
                for (const std::u16string& label : labels) {
                  parent->AddChild(
                      actions::ActionItem::Builder()
                          .SetText(label)
                          .SetInvokeActionCallback(base::BindLambdaForTesting(
                              [&invoked, label](
                                  actions::ActionItem*,
                                  actions::ActionInvocationContext) {
                                invoked = label;
                              }))
                          .Build());
                }
              }))
          .Build();
  actions::BaseAction* submenu_action_ptr =
      AddChildBeforeFooter(app_menu_root, std::move(submenu_action));
  submenu_action_ptr->PopulateChildItems();

  // No-op while the menu isn't showing.
  labels = {u"Item B"};
  menu.RebuildSubmenu(submenu_id);
  ASSERT_EQ(submenu_action_ptr->GetChildren().children().size(), 1u);
  EXPECT_EQ(submenu_action_ptr->GetChildren()
                .children()[0]
                ->GetActionItem()
                ->GetText(),
            u"Item A");

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* submenu_item = nullptr;
  for (views::MenuItemView* item : root->GetSubmenu()->GetMenuItems()) {
    if (item->title() == u"Test Rebuild Submenu") {
      submenu_item = item;
      break;
    }
  }
  ASSERT_TRUE(submenu_item);
  ASSERT_TRUE(submenu_item->HasSubmenu());

  // Rows not built yet: only the actions are rebuilt.
  menu.RebuildSubmenu(submenu_id);
  EXPECT_TRUE(submenu_item->GetSubmenu()->GetMenuItems().empty());
  menu.WillShowMenu(submenu_item);
  ASSERT_EQ(submenu_item->GetSubmenu()->GetMenuItems().size(), 1u);
  EXPECT_EQ(submenu_item->GetSubmenu()->GetMenuItemAt(0)->title(), u"Item B");

  // Built rows are replaced in place.
  const int old_command =
      submenu_item->GetSubmenu()->GetMenuItemAt(0)->GetCommand();
  labels = {u"Item C", u"Item D"};
  menu.RebuildSubmenu(submenu_id);
  ASSERT_EQ(submenu_item->GetSubmenu()->GetMenuItems().size(), 2u);
  EXPECT_EQ(submenu_item->GetSubmenu()->GetMenuItemAt(0)->title(), u"Item C");
  EXPECT_EQ(submenu_item->GetSubmenu()->GetMenuItemAt(1)->title(), u"Item D");
  EXPECT_FALSE(menu.command_to_action_map_for_testing().contains(old_command));

  menu.ExecuteCommand(
      submenu_item->GetSubmenu()->GetMenuItemAt(1)->GetCommand(), ui::EF_NONE);
  EXPECT_EQ(invoked, u"Item D");

  // IDs that aren't in the showing menu are ignored.
  menu.RebuildSubmenu(submenu_id + 1);
  EXPECT_EQ(submenu_item->GetSubmenu()->GetMenuItems().size(), 2u);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, BookmarksDynamicMenuUpdatesOnModelChange) {
  BookmarkModelFactory::GetInstance()->SetTestingFactory(
      profile_.get(), BookmarkModelFactory::GetDefaultFactory());
  BookmarkMergedSurfaceServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), BookmarkMergedSurfaceServiceFactory::GetDefaultFactory());

  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(profile_.get());
  ASSERT_TRUE(model);
  model->LoadEmptyForTest();

  BookmarkMergedSurfaceService* bookmark_service =
      BookmarkMergedSurfaceServiceFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(bookmark_service);
  bookmark_service->LoadForTesting({});

  const bookmarks::BookmarkNode* first_node =
      model->AddURL(model->bookmark_bar_node(), 0, u"First Bookmark",
                    GURL("https://first.com"));

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* bookmarks_submenu_item =
      root->GetMenuItemByID(kActionBookmarksSubmenu);
  ASSERT_TRUE(bookmarks_submenu_item);
  menu.WillShowMenu(bookmarks_submenu_item);

  auto find_item_by_title =
      [](views::MenuItemView* parent,
         const std::u16string& title) -> views::MenuItemView* {
    for (views::MenuItemView* item : parent->GetSubmenu()->GetMenuItems()) {
      if (item->title() == title) {
        return item;
      }
    }
    return nullptr;
  };

  EXPECT_TRUE(find_item_by_title(bookmarks_submenu_item, u"First Bookmark"));
  EXPECT_FALSE(find_item_by_title(bookmarks_submenu_item, u"Second Bookmark"));

  // Add a second bookmark while the menu is open.
  const bookmarks::BookmarkNode* second_node =
      model->AddURL(model->bookmark_bar_node(), 1, u"Second Bookmark",
                    GURL("https://second.com"));

  views::MenuItemView* first_item =
      find_item_by_title(bookmarks_submenu_item, u"First Bookmark");
  views::MenuItemView* second_item =
      find_item_by_title(bookmarks_submenu_item, u"Second Bookmark");
  ASSERT_TRUE(first_item);
  ASSERT_TRUE(second_item);
  EXPECT_LT(bookmarks_submenu_item->GetSubmenu()->GetIndexOf(first_item),
            bookmarks_submenu_item->GetSubmenu()->GetIndexOf(second_item));

  // Move Second Bookmark before First Bookmark.
  model->Move(second_node, model->bookmark_bar_node(), 0);
  first_item = find_item_by_title(bookmarks_submenu_item, u"First Bookmark");
  second_item = find_item_by_title(bookmarks_submenu_item, u"Second Bookmark");
  ASSERT_TRUE(first_item);
  ASSERT_TRUE(second_item);
  EXPECT_LT(bookmarks_submenu_item->GetSubmenu()->GetIndexOf(second_item),
            bookmarks_submenu_item->GetSubmenu()->GetIndexOf(first_item));

  // Rename First Bookmark.
  model->SetTitle(first_node, u"Renamed First Bookmark",
                  bookmarks::metrics::BookmarkEditSource::kOther);
  EXPECT_FALSE(find_item_by_title(bookmarks_submenu_item, u"First Bookmark"));
  EXPECT_TRUE(
      find_item_by_title(bookmarks_submenu_item, u"Renamed First Bookmark"));

  // Remove Second Bookmark.
  model->Remove(second_node, bookmarks::metrics::BookmarkEditSource::kOther,
                FROM_HERE);
  EXPECT_FALSE(find_item_by_title(bookmarks_submenu_item, u"Second Bookmark"));
  EXPECT_TRUE(
      find_item_by_title(bookmarks_submenu_item, u"Renamed First Bookmark"));

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, BookmarksDynamicMenuDragAndDrop) {
  BookmarkModelFactory::GetInstance()->SetTestingFactory(
      profile_.get(), BookmarkModelFactory::GetDefaultFactory());
  BookmarkMergedSurfaceServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), BookmarkMergedSurfaceServiceFactory::GetDefaultFactory());

  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile_.get());
  ASSERT_TRUE(bookmark_model);
  bookmark_model->LoadEmptyForTest();

  BookmarkMergedSurfaceService* bookmark_service =
      BookmarkMergedSurfaceServiceFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(bookmark_service);
  bookmark_service->LoadForTesting({});

  const bookmarks::BookmarkNode* bar_node = bookmark_model->bookmark_bar_node();
  const bookmarks::BookmarkNode* node_a = bookmark_model->AddURL(
      bar_node, 0, u"Bookmark A", GURL("https://a.example.com"));
  const bookmarks::BookmarkNode* node_b = bookmark_model->AddURL(
      bar_node, 1, u"Bookmark B", GURL("https://b.example.com"));
  const bookmarks::BookmarkNode* folder_c =
      bookmark_model->AddFolder(bar_node, 2, u"Folder C");

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);
  views::MenuItemView* bookmarks_item =
      root->GetMenuItemByID(kActionBookmarksSubmenu);
  ASSERT_TRUE(bookmarks_item);
  menu.WillShowMenu(bookmarks_item);

  // Static items inside the Bookmarks submenu cannot be dragged or dropped on.
  views::MenuItemView* bookmark_this_tab =
      root->GetMenuItemByID(kActionBookmarkThisTab);
  ASSERT_TRUE(bookmark_this_tab);
  EXPECT_FALSE(menu.CanDrag(bookmark_this_tab));

  auto find_item = [](views::MenuItemView* parent,
                      const std::u16string& title) -> views::MenuItemView* {
    if (!parent || !parent->HasSubmenu()) {
      return nullptr;
    }
    for (views::MenuItemView* item : parent->GetSubmenu()->GetMenuItems()) {
      if (item->title() == title) {
        return item;
      }
    }
    return nullptr;
  };

  views::MenuItemView* item_a = find_item(bookmarks_item, u"Bookmark A");
  views::MenuItemView* item_b = find_item(bookmarks_item, u"Bookmark B");
  ASSERT_TRUE(item_a);
  ASSERT_TRUE(item_b);

  // Drag Bookmark B before Bookmark A.
  ASSERT_TRUE(menu.CanDrag(item_b));
  EXPECT_NE(menu.GetDragOperations(item_b), ui::DragDropTypes::DRAG_NONE);

  ui::OSExchangeData drag_data;
  menu.WriteDragData(item_b, &drag_data);

  int formats = 0;
  std::set<ui::ClipboardFormatType> format_types;
  EXPECT_TRUE(menu.GetDropFormats(bookmarks_item, &formats, &format_types));
  EXPECT_TRUE(menu.AreDropTypesRequired(bookmarks_item));
  ASSERT_TRUE(menu.CanDrop(bookmarks_item, drag_data));

  ui::DropTargetEvent target_event(drag_data, gfx::PointF(), gfx::PointF(),
                                   ui::DragDropTypes::DRAG_MOVE);
  views::MenuDelegate::DropPosition drop_position =
      views::MenuDelegate::DropPosition::kBefore;
  EXPECT_EQ(menu.GetDropOperation(item_a, target_event, &drop_position),
            ui::mojom::DragOperation::kMove);

  views::View::DropCallback drop_cb =
      menu.GetDropCallback(item_a, drop_position, target_event);
  ui::mojom::DragOperation output_drag_op = ui::mojom::DragOperation::kNone;
  std::move(drop_cb).Run(target_event, output_drag_op,
                         /*drag_image_layer_owner=*/nullptr);
  EXPECT_EQ(output_drag_op, ui::mojom::DragOperation::kMove);

  EXPECT_EQ(bar_node->children()[0], node_b);
  EXPECT_EQ(bar_node->children()[1], node_a);

  // Verify the Bookmarks submenu repopulated in place with Bookmark B before
  // Bookmark A, while preserving static items.
  EXPECT_NE(root->GetMenuItemByID(kActionBookmarkThisTab), nullptr);
  views::MenuItemView* updated_b = find_item(bookmarks_item, u"Bookmark B");
  views::MenuItemView* updated_a = find_item(bookmarks_item, u"Bookmark A");
  views::MenuItemView* updated_c = find_item(bookmarks_item, u"Folder C");
  ASSERT_TRUE(updated_b);
  ASSERT_TRUE(updated_a);
  ASSERT_TRUE(updated_c);
  EXPECT_LT(bookmarks_item->GetSubmenu()->GetIndexOf(updated_b),
            bookmarks_item->GetSubmenu()->GetIndexOf(updated_a));

  // Drop Bookmark A onto Folder C.
  ui::OSExchangeData drag_data_a;
  menu.WriteDragData(updated_a, &drag_data_a);
  ASSERT_TRUE(menu.CanDrop(bookmarks_item, drag_data_a));

  ui::DropTargetEvent target_event_c(drag_data_a, gfx::PointF(), gfx::PointF(),
                                     ui::DragDropTypes::DRAG_MOVE);
  views::MenuDelegate::DropPosition drop_on =
      views::MenuDelegate::DropPosition::kOn;
  EXPECT_EQ(menu.GetDropOperation(updated_c, target_event_c, &drop_on),
            ui::mojom::DragOperation::kMove);
  views::View::DropCallback drop_cb_c =
      menu.GetDropCallback(updated_c, drop_on, target_event_c);
  output_drag_op = ui::mojom::DragOperation::kNone;
  std::move(drop_cb_c).Run(target_event_c, output_drag_op,
                           /*drag_image_layer_owner=*/nullptr);
  EXPECT_EQ(output_drag_op, ui::mojom::DragOperation::kMove);
  ASSERT_EQ(folder_c->children().size(), 1u);
  EXPECT_EQ(folder_c->children()[0], node_a);

  views::MenuItemView* repopulated_c = find_item(bookmarks_item, u"Folder C");
  ASSERT_TRUE(repopulated_c);
  views::MenuItemView* a_in_c = find_item(repopulated_c, u"Bookmark A");
  ASSERT_TRUE(a_in_c);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

namespace {

class MockAppMenuContextMenuDelegate : public AppMenuContextMenuDelegate {
 public:
  MOCK_METHOD(bool,
              ShowContextMenu,
              (actions::BaseAction * action,
               views::Widget* parent_widget,
               const gfx::Point& p,
               ui::mojom::MenuSourceType source_type),
              (override));
};

}  // namespace

TEST_F(ActionAppMenuTest, ShowContextMenuDelegatesToContextMenuDelegate) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);
  views::MenuItemView* bookmarks_item =
      root->GetMenuItemByID(kActionBookmarksSubmenu);
  ASSERT_TRUE(bookmarks_item);

  actions::BaseAction* bookmarks_action =
      menu.GetActionForMenuItemForTesting(bookmarks_item);
  ASSERT_TRUE(bookmarks_action);

  testing::StrictMock<MockAppMenuContextMenuDelegate> mock_delegate;
  bookmarks_action->SetProperty(
      AppMenuActionItem::kContextMenuDelegateKey,
      static_cast<AppMenuContextMenuDelegate*>(&mock_delegate));

  menu.WillShowMenu(bookmarks_item);
  views::MenuItemView* child_item =
      root->GetMenuItemByID(kActionBookmarkThisTab);
  ASSERT_TRUE(child_item);
  actions::BaseAction* child_action =
      menu.GetActionForMenuItemForTesting(child_item);
  ASSERT_TRUE(child_action);

  const gfx::Point point(42, 84);
  EXPECT_CALL(mock_delegate,
              ShowContextMenu(child_action, button_->GetWidget(), point,
                              ui::mojom::MenuSourceType::kMouse))
      .WillOnce(testing::Return(true));
  EXPECT_TRUE(menu.ShowContextMenu(child_item, child_item->GetCommand(), point,
                                   ui::mojom::MenuSourceType::kMouse));

  // Unrelated command IDs return false.
  EXPECT_FALSE(menu.ShowContextMenu(child_item, /*id=*/-1, point,
                                    ui::mojom::MenuSourceType::kMouse));

  bookmarks_action->SetProperty(
      AppMenuActionItem::kContextMenuDelegateKey,
      static_cast<AppMenuContextMenuDelegate*>(nullptr));

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, BookmarksDynamicMenuShowsContextMenu) {
  ManagedBookmarkServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), ManagedBookmarkServiceFactory::GetDefaultFactory());
  BookmarkModelFactory::GetInstance()->SetTestingFactory(
      profile_.get(), BookmarkModelFactory::GetDefaultFactory());
  BookmarkMergedSurfaceServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), BookmarkMergedSurfaceServiceFactory::GetDefaultFactory());

  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile_.get());
  ASSERT_TRUE(bookmark_model);
  bookmark_model->LoadEmptyForTest();

  BookmarkMergedSurfaceService* bookmark_service =
      BookmarkMergedSurfaceServiceFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(bookmark_service);
  bookmark_service->LoadForTesting({});

  const bookmarks::BookmarkNode* bar_node = bookmark_model->bookmark_bar_node();
  bookmark_model->AddURL(bar_node, 0, u"Bookmark A",
                         GURL("https://a.example.com"));
  bookmark_model->AddFolder(bar_node, 1, u"Folder B");

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);
  views::MenuItemView* bookmarks_item =
      root->GetMenuItemByID(kActionBookmarksSubmenu);
  ASSERT_TRUE(bookmarks_item);
  menu.WillShowMenu(bookmarks_item);

  // The root "Bookmarks and lists" item and static items inside the submenu do
  // not show a bookmark context menu.
  EXPECT_FALSE(menu.ShowContextMenu(bookmarks_item,
                                    bookmarks_item->GetCommand(), gfx::Point(),
                                    ui::mojom::MenuSourceType::kMouse));
  views::MenuItemView* bookmark_this_tab =
      root->GetMenuItemByID(kActionBookmarkThisTab);
  ASSERT_TRUE(bookmark_this_tab);
  EXPECT_FALSE(
      menu.ShowContextMenu(bookmark_this_tab, bookmark_this_tab->GetCommand(),
                           gfx::Point(), ui::mojom::MenuSourceType::kMouse));

  auto find_item = [](views::MenuItemView* parent,
                      const std::u16string& title) -> views::MenuItemView* {
    for (views::MenuItemView* item : parent->GetSubmenu()->GetMenuItems()) {
      if (item->title() == title) {
        return item;
      }
    }
    return nullptr;
  };

  // Right-clicking a bookmark URL opens the BookmarkContextMenu.
  views::MenuItemView* item_a = find_item(bookmarks_item, u"Bookmark A");
  ASSERT_TRUE(item_a);
  {
    base::RunLoop run_loop;
    BookmarkContextMenu::InstallPreRunCallback(run_loop.QuitClosure());
    EXPECT_TRUE(menu.ShowContextMenu(item_a, item_a->GetCommand(),
                                     gfx::Point(10, 20),
                                     ui::mojom::MenuSourceType::kMouse));
    run_loop.Run();
  }

  // Right-clicking a bookmark folder also opens the BookmarkContextMenu.
  views::MenuItemView* folder_b = find_item(bookmarks_item, u"Folder B");
  ASSERT_TRUE(folder_b);
  {
    base::RunLoop run_loop;
    BookmarkContextMenu::InstallPreRunCallback(run_loop.QuitClosure());
    EXPECT_TRUE(menu.ShowContextMenu(folder_b, folder_b->GetCommand(),
                                     gfx::Point(10, 20),
                                     ui::mojom::MenuSourceType::kMouse));
    run_loop.Run();
  }

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, BookmarkSearchResultShowsContextMenu) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kChroMenuSearch);

  ManagedBookmarkServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), ManagedBookmarkServiceFactory::GetDefaultFactory());
  BookmarkModelFactory::GetInstance()->SetTestingFactory(
      profile_.get(), BookmarkModelFactory::GetDefaultFactory());
  BookmarkMergedSurfaceServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), BookmarkMergedSurfaceServiceFactory::GetDefaultFactory());

  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile_.get());
  ASSERT_TRUE(bookmark_model);
  bookmark_model->LoadEmptyForTest();

  BookmarkMergedSurfaceService* bookmark_service =
      BookmarkMergedSurfaceServiceFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(bookmark_service);
  bookmark_service->LoadForTesting({});

  bookmark_model->AddURL(bookmark_model->bookmark_bar_node(), 0,
                         u"UniqueSearchableBookmark",
                         GURL("https://unique.example.com"));

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  ASSERT_NE(menu.search_bar_for_testing(), nullptr);
  menu.search_bar_for_testing()->SetText(u"UniqueSearchableBookmark");

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);
  views::MenuItemView* bookmark_result = nullptr;
  for (views::MenuItemView* item : root->GetSubmenu()->GetMenuItems()) {
    if (item->title() == u"UniqueSearchableBookmark") {
      bookmark_result = item;
      break;
    }
  }
  ASSERT_TRUE(bookmark_result);

  base::RunLoop run_loop;
  BookmarkContextMenu::InstallPreRunCallback(run_loop.QuitClosure());
  EXPECT_TRUE(menu.ShowContextMenu(
      bookmark_result, bookmark_result->GetCommand(), gfx::Point(10, 20),
      ui::mojom::MenuSourceType::kMouse));
  run_loop.Run();

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, BookmarksDynamicMenuMiddleClick) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kChroMenuSearch);

  ManagedBookmarkServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), ManagedBookmarkServiceFactory::GetDefaultFactory());
  BookmarkModelFactory::GetInstance()->SetTestingFactory(
      profile_.get(), BookmarkModelFactory::GetDefaultFactory());
  BookmarkMergedSurfaceServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), BookmarkMergedSurfaceServiceFactory::GetDefaultFactory());

  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile_.get());
  ASSERT_TRUE(bookmark_model);
  bookmark_model->LoadEmptyForTest();
  BookmarkMergedSurfaceService* bookmark_service =
      BookmarkMergedSurfaceServiceFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(bookmark_service);
  bookmark_service->LoadForTesting({});

  const bookmarks::BookmarkNode* bar_node = bookmark_model->bookmark_bar_node();
  bookmark_model->AddURL(bar_node, 0, u"Bookmark A",
                         GURL("https://a.example.com"));
  const bookmarks::BookmarkNode* folder_b =
      bookmark_model->AddFolder(bar_node, 1, u"Folder B");
  bookmark_model->AddURL(folder_b, 0, u"Child B1",
                         GURL("https://b1.example.com"));
  bookmark_model->AddURL(bookmark_model->other_node(), 0, u"Other Bookmark",
                         GURL("https://other.example.com"));

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  views::MenuItemView* bookmarks_item =
      root->GetMenuItemByID(kActionBookmarksSubmenu);
  ASSERT_TRUE(bookmarks_item);
  menu.WillShowMenu(bookmarks_item);

  auto find_item = [](views::MenuItemView* parent,
                      const std::u16string& title) -> views::MenuItemView* {
    for (views::MenuItemView* item : parent->GetSubmenu()->GetMenuItems()) {
      if (item->title() == title) {
        return item;
      }
    }
    return nullptr;
  };

  views::MenuItemView* item_a = find_item(bookmarks_item, u"Bookmark A");
  views::MenuItemView* folder_b_item = find_item(bookmarks_item, u"Folder B");
  views::MenuItemView* other_folder_item =
      find_item(bookmarks_item, bookmark_model->other_node()->GetTitle());
  views::MenuItemView* bookmark_this_tab =
      root->GetMenuItemByID(kActionBookmarkThisTab);
  ASSERT_TRUE(item_a && folder_b_item && other_folder_item &&
              bookmark_this_tab);

  auto mouse_release = [](int flags, int changed) {
    return ui::MouseEvent(ui::EventType::kMouseReleased, gfx::Point(),
                          gfx::Point(), base::TimeTicks(), flags, changed);
  };
  const ui::MouseEvent middle_click =
      mouse_release(ui::EF_MIDDLE_MOUSE_BUTTON, ui::EF_MIDDLE_MOUSE_BUTTON);
  const ui::MouseEvent shift_middle_click =
      mouse_release(ui::EF_MIDDLE_MOUSE_BUTTON | ui::EF_SHIFT_DOWN,
                    ui::EF_MIDDLE_MOUSE_BUTTON);
  const ui::MouseEvent left_click =
      mouse_release(ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
  const ui::MouseEvent right_click =
      mouse_release(ui::EF_RIGHT_MOUSE_BUTTON, ui::EF_RIGHT_MOUSE_BUTTON);
  const ui::MouseEvent command_left_click = mouse_release(
      ui::EF_LEFT_MOUSE_BUTTON | ui::EF_COMMAND_DOWN, ui::EF_LEFT_MOUSE_BUTTON);
  const ui::GestureEvent tap_event(
      0, 0, ui::EF_NONE, base::TimeTicks(),
      ui::GestureEventDetails(ui::EventType::kGestureTap));

  // Root "Bookmarks and lists" and static items do not trigger on middle click.
  EXPECT_FALSE(menu.IsTriggerableEvent(bookmarks_item, middle_click));
  EXPECT_FALSE(menu.IsTriggerableEvent(bookmark_this_tab, middle_click));
  EXPECT_FALSE(menu.ShouldExecuteCommandWithoutClosingMenu(
      bookmark_this_tab->GetCommand(), middle_click));

  // Bookmark URLs trigger on middle click and stay open only for
  // kNewBackgroundTab mouse clicks.
  EXPECT_TRUE(menu.IsTriggerableEvent(item_a, middle_click));
  EXPECT_TRUE(menu.ShouldExecuteCommandWithoutClosingMenu(item_a->GetCommand(),
                                                          middle_click));
  EXPECT_TRUE(menu.IsTriggerableEvent(item_a, shift_middle_click));
  EXPECT_FALSE(menu.ShouldExecuteCommandWithoutClosingMenu(item_a->GetCommand(),
                                                           shift_middle_click));
  EXPECT_TRUE(menu.IsTriggerableEvent(item_a, left_click));
  EXPECT_FALSE(menu.ShouldExecuteCommandWithoutClosingMenu(item_a->GetCommand(),
                                                           left_click));
  EXPECT_FALSE(menu.IsTriggerableEvent(item_a, right_click));
  EXPECT_TRUE(menu.IsTriggerableEvent(item_a, tap_event));
  EXPECT_FALSE(menu.ShouldExecuteCommandWithoutClosingMenu(item_a->GetCommand(),
                                                           tap_event));

  // Bookmark folders trigger on middle click and Cmd/Win+click and close
  // before executing.
  EXPECT_TRUE(menu.IsTriggerableEvent(folder_b_item, middle_click));
  EXPECT_FALSE(menu.ShouldExecuteCommandWithoutClosingMenu(
      folder_b_item->GetCommand(), middle_click));
  EXPECT_TRUE(menu.IsTriggerableEvent(folder_b_item, command_left_click));
  EXPECT_FALSE(menu.IsTriggerableEvent(folder_b_item, left_click));

  class RecordingNavigationWrapper
      : public bookmarks::BookmarkNavigationWrapper {
   public:
    base::WeakPtr<content::NavigationHandle> NavigateTo(
        NavigateParams* params) override {
      navigations.emplace_back(params->url, params->disposition);
      return nullptr;
    }
    std::vector<std::pair<GURL, ui::mojom::WindowOpenDisposition>> navigations;
  } nav_wrapper;
  bookmarks::BookmarkNavigationWrapper::SetInstanceForTesting(&nav_wrapper);

  menu.ExecuteCommand(folder_b_item->GetCommand(), ui::EF_MIDDLE_MOUSE_BUTTON);
  menu.ExecuteCommand(other_folder_item->GetCommand(),
                      ui::EF_MIDDLE_MOUSE_BUTTON);
  EXPECT_THAT(
      nav_wrapper.navigations,
      testing::ElementsAre(
          std::make_pair(GURL("https://b1.example.com"),
                         ui::mojom::WindowOpenDisposition::kNewBackgroundTab),
          std::make_pair(GURL("https://other.example.com"),
                         ui::mojom::WindowOpenDisposition::kNewBackgroundTab)));
  bookmarks::BookmarkNavigationWrapper::SetInstanceForTesting(nullptr);

  // Bookmark search results inherit middle-click behavior; action results do
  // not.
  menu.search_bar_for_testing()->SetText(u"Bookmark A");
  views::MenuItemView* bookmark_result = find_item(root, u"Bookmark A");
  ASSERT_TRUE(bookmark_result);
  EXPECT_TRUE(menu.IsTriggerableEvent(bookmark_result, middle_click));
  EXPECT_TRUE(menu.ShouldExecuteCommandWithoutClosingMenu(
      bookmark_result->GetCommand(), middle_click));

  menu.search_bar_for_testing()->SetText(u"Print");
  views::MenuItemView* print_result = root->GetMenuItemByID(kActionPrint);
  ASSERT_TRUE(print_result);
  EXPECT_FALSE(menu.IsTriggerableEvent(print_result, middle_click));

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, CreateOtherDeviceTabsActionsWithDevices) {
  RecentTabsDynamicMenu dynamic_menu(&mock_window_interface_,
                                     &mock_drag_and_drop_host_);
  auto other_device_tabs_submenu =
      actions::ActionItem::Builder()
          .SetActionId(kActionOtherDeviceTabsSubmenu)
          .Build();

  // Without synced devices, nothing is built.
  dynamic_menu.BuildOtherDeviceTabsActions(other_device_tabs_submenu.get());
  EXPECT_TRUE(other_device_tabs_submenu->GetChildren().children().empty());

  RecentTabItem header_item(RecentTabItem::Type::kHeader, u"Pixel 9");
  RecentTabItem tab_item(RecentTabItem::Type::kTab, u"Remote Tab");
  tab_item.set_session_tag("session_tag_1");
  tab_item.set_session_id(SessionID::FromSerializedValue(10));
  tab_item.set_url(GURL("https://example.com"));
  tab_item.set_is_local(false);

  dynamic_menu.CreateRecentTabsActionForTesting(
      other_device_tabs_submenu.get(),
      {std::move(header_item), std::move(tab_item)});
  const auto& children = other_device_tabs_submenu->GetChildren().children();
  ASSERT_EQ(children.size(), 2u);
  EXPECT_EQ(children[0]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
            AppMenuActionItem::DisplayType::kHeader);
  EXPECT_EQ(children[0]->GetActionItem()->GetText(), u"Pixel 9");
  EXPECT_EQ(children[1]->GetActionItem()->GetText(), u"Remote Tab");

  // Verify invoking tab action does not crash when session sync is not
  // available.
  children[1]->GetActionItem()->InvokeAction();

  // Verify metric logging via ActionAppMenuMetrics.
  base::HistogramTester histogram_tester;
  ActionAppMenuMetrics metrics;
  metrics.OnMenuOpened();
  metrics.LogMenuAction(children[1].get());
  histogram_tester.ExpectBucketCount("WrenchMenu.MenuAction",
                                     MENU_ACTION_OTHER_DEVICE_TAB, 1);
  histogram_tester.ExpectTotalCount(
      "WrenchMenu.TimeToAction.OpenOtherDeviceTab", 1);
}

TEST_F(ActionAppMenuTest, OtherDeviceTabsRemoteTabSupportsMiddleClick) {
  RecentTabsDynamicMenu dynamic_menu(&mock_window_interface_,
                                     &mock_drag_and_drop_host_);
  auto make_items = []() {
    RecentTabItem header_item(RecentTabItem::Type::kHeader, u"Pixel 9");

    RecentTabItem remote_tab(RecentTabItem::Type::kTab, u"Remote Tab");
    remote_tab.set_session_tag("session_tag_1");
    remote_tab.set_session_id(SessionID::FromSerializedValue(10));
    remote_tab.set_url(GURL("https://example.com"));
    remote_tab.set_is_local(false);

    RecentTabItem overflow_tab(RecentTabItem::Type::kTab, u"Overflow Tab");
    overflow_tab.set_session_tag("session_tag_1");
    overflow_tab.set_session_id(SessionID::FromSerializedValue(11));
    overflow_tab.set_url(GURL("https://example.org"));
    overflow_tab.set_is_local(false);

    RecentTabItem more_tabs(RecentTabItem::Type::kMoreTabs, u"More tabs");
    more_tabs.add_child(std::move(overflow_tab));

    RecentTabItem local_tab(RecentTabItem::Type::kTab, u"Local Tab");
    local_tab.set_session_id(SessionID::FromSerializedValue(12));
    local_tab.set_url(GURL("https://local.example.com"));
    local_tab.set_is_local(true);

    std::vector<RecentTabItem> items;
    items.push_back(std::move(header_item));
    items.push_back(std::move(remote_tab));
    items.push_back(std::move(more_tabs));
    items.push_back(std::move(local_tab));
    return items;
  };

  auto other_device_tabs_submenu =
      actions::ActionItem::Builder()
          .SetActionId(kActionOtherDeviceTabsSubmenu)
          .Build();
  dynamic_menu.CreateRecentTabsActionForTesting(other_device_tabs_submenu.get(),
                                                make_items(),
                                                /*supports_middle_click=*/true);

  const auto& children = other_device_tabs_submenu->GetChildren().children();
  ASSERT_EQ(children.size(), 4u);
  EXPECT_FALSE(
      children[0]->GetProperty(AppMenuActionItem::kSupportsMiddleClickKey));
  EXPECT_TRUE(
      children[1]->GetProperty(AppMenuActionItem::kSupportsMiddleClickKey));
  EXPECT_FALSE(
      children[2]->GetProperty(AppMenuActionItem::kSupportsMiddleClickKey));
  ASSERT_EQ(children[2]->GetChildren().children().size(), 1u);
  EXPECT_TRUE(children[2]->GetChildren().children()[0]->GetProperty(
      AppMenuActionItem::kSupportsMiddleClickKey));
  EXPECT_FALSE(
      children[3]->GetProperty(AppMenuActionItem::kSupportsMiddleClickKey));

  // Default (Recent tabs / flag-off) behavior does not set middle-click key.
  auto recent_tabs_submenu = actions::ActionItem::Builder()
                                 .SetActionId(kActionRecentTabsSubmenu)
                                 .Build();
  dynamic_menu.CreateRecentTabsActionForTesting(recent_tabs_submenu.get(),
                                                make_items());
  const auto& recent_children = recent_tabs_submenu->GetChildren().children();
  ASSERT_EQ(recent_children.size(), 4u);
  EXPECT_FALSE(recent_children[1]->GetProperty(
      AppMenuActionItem::kSupportsMiddleClickKey));
  ASSERT_EQ(recent_children[2]->GetChildren().children().size(), 1u);
  EXPECT_FALSE(recent_children[2]->GetChildren().children()[0]->GetProperty(
      AppMenuActionItem::kSupportsMiddleClickKey));
}

#if BUILDFLAG(GOOGLE_CHROME_BRANDING) && !BUILDFLAG(IS_CHROMEOS)
TEST_F(ActionAppMenuTest, PopulatesHelpSubmenuWithEnterpriseReleaseNotes) {
  actions::ActionItem* release_notes_action =
      actions::ActionManager::Get().FindAction(
          kActionChromeEnterpriseReleaseNotes, nullptr);
  ASSERT_NE(release_notes_action, nullptr);
  release_notes_action->SetVisible(true);

  base::HistogramTester histogram_tester;
  base::MockCallback<base::RepeatingClosure> on_menu_closed;

  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  EXPECT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_NE(root, nullptr);
  views::MenuItemView* help_item = root->GetMenuItemByID(kActionHelpSubmenu);
  ASSERT_NE(help_item, nullptr);
  views::SubmenuView* help_submenu = help_item->GetSubmenu();
  ASSERT_NE(help_submenu, nullptr);

  ASSERT_GE(help_submenu->GetMenuItems().size(), 4u);
  EXPECT_EQ(help_submenu->GetMenuItemAt(0)->GetCommand(), kActionAbout);
  EXPECT_EQ(help_submenu->GetMenuItemAt(1)->GetCommand(),
            kActionChromeWhatsNew);
  EXPECT_EQ(help_submenu->GetMenuItemAt(2)->GetCommand(),
            kActionChromeEnterpriseReleaseNotes);
  EXPECT_EQ(help_submenu->GetMenuItemAt(3)->GetCommand(),
            kActionHelpPageViaMenu);

  EXPECT_CALL(mock_action_invoked_,
              Call(kActionChromeEnterpriseReleaseNotes, testing::_, testing::_))
      .Times(1);
  menu.ExecuteCommand(kActionChromeEnterpriseReleaseNotes,
                      /*mouse_event_flags=*/0);
  histogram_tester.ExpectBucketCount(
      "WrenchMenu.MenuAction", MENU_ACTION_CHROME_ENTERPRISE_RELEASE_NOTES, 1);
  histogram_tester.ExpectTotalCount(
      "WrenchMenu.TimeToAction.ChromeEnterpriseReleaseNotes", 1);
  histogram_tester.ExpectTotalCount("WrenchMenu.TimeToAction", 1);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

// Block and footer buttons set the mnemonic that the menu uses to press them,
// and expose it to screen readers. Block buttons with a short title take their
// mnemonic from it.
TEST_F(ActionAppMenuTest, ButtonsSetMnemonic) {
  if (!views::MenuConfig::instance().use_mnemonics) {
    GTEST_SKIP() << "Mnemonics are not enabled on this platform";
  }

  // A different mnemonic in the action's text, which must not be used.
  actions::ActionItem* incognito_action =
      actions::ActionManager::Get().FindAction(
          kActionNewIncognitoWindow, browser_actions_->root_action_item());
  ASSERT_TRUE(incognito_action);
  incognito_action->SetText(u"&Zebra window");
  const char16_t incognito_mnemonic =
      ui::GetMnemonic(l10n_util::GetStringUTF16(IDS_APP_MENU_BLOCK_INCOGNITO));
  const char16_t settings_mnemonic =
      SetTextWithMnemonic(kActionOptions, IDS_SETTINGS);
  ASSERT_NE(incognito_mnemonic, 0);
  ASSERT_NE(settings_mnemonic, 0);

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  AppMenuBlockButton* incognito_button = GetBlockButton(menu, 2);
  ASSERT_TRUE(incognito_button);
  EXPECT_EQ(incognito_button->GetProperty(views::kMenuMnemonicKey),
            incognito_mnemonic);
  EXPECT_EQ(GetKeyShortcuts(*incognito_button),
            base::UTF16ToUTF8(std::u16string(1, incognito_mnemonic)));

  AppMenuFooterButton* settings_button = GetSettingsFooterButton(menu);
  ASSERT_TRUE(settings_button);
  EXPECT_EQ(settings_button->GetProperty(views::kMenuMnemonicKey),
            settings_mnemonic);
  EXPECT_EQ(GetKeyShortcuts(*settings_button),
            base::UTF16ToUTF8(std::u16string(1, settings_mnemonic)));

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

// Block and footer buttons underline their mnemonic only when the menu shows
// mnemonics, e.g. when it was opened from the keyboard.
TEST_F(ActionAppMenuTest, ButtonsUnderlineMnemonicOnlyWhenMenuShowsMnemonics) {
  if (!views::MenuConfig::instance().use_mnemonics) {
    GTEST_SKIP() << "Mnemonics are not enabled on this platform";
  }

  auto expect_mnemonic_mode = [&](int run_types,
                                  views::Label::MnemonicMode expected_mode) {
    base::MockCallback<base::RepeatingClosure> on_menu_closed;
    ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
    menu.RunMenu(button_->button_controller(), run_types);
    ASSERT_TRUE(menu.IsShowing());

    AppMenuBlockButton* new_tab_button = GetBlockButton(menu, 0);
    ASSERT_TRUE(new_tab_button);
    EXPECT_EQ(GetLabelMnemonicMode(*new_tab_button), expected_mode);

    AppMenuFooterButton* settings_button = GetSettingsFooterButton(menu);
    ASSERT_TRUE(settings_button);
    EXPECT_EQ(GetLabelMnemonicMode(*settings_button), expected_mode);

    EXPECT_CALL(on_menu_closed, Run()).Times(1);
    menu.CloseMenu();
  };

  expect_mnemonic_mode(views::MenuRunner::SHOULD_SHOW_MNEMONICS,
                       views::Label::MnemonicMode::kUnderline);
  // Some systems, e.g. Windows with a setting on, always show mnemonics.
  if (!views::MenuConfig::instance().show_mnemonics) {
    expect_mnemonic_mode(views::MenuRunner::NO_FLAGS,
                         views::Label::MnemonicMode::kHide);
  }
}

// A block button keeps its text override, and its mnemonic, when its action
// changes.
TEST_F(ActionAppMenuTest, BlockButtonKeepsTextOverrideWhenActionChanges) {
  Profile* otr_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ON_CALL(mock_window_interface_, GetProfile())
      .WillByDefault(testing::Return(otr_profile));
  // In Incognito, the New tab button shows "New Incognito tab".
  const std::u16string text_override =
      chrome::GetCleanText(l10n_util::GetStringUTF16(IDS_NEW_INCOGNITO_TAB),
                           chrome::CleanTextOptions::kEllipses);

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  AppMenuBlockButton* new_tab_button = GetBlockButton(menu, 0);
  ASSERT_TRUE(new_tab_button);
  EXPECT_EQ(GetLabelText(*new_tab_button),
            gfx::RemoveAccelerator(text_override));

  actions::ActionItem* new_tab_action =
      actions::ActionManager::Get().FindAction(
          kActionNewTab, browser_actions_->root_action_item());
  ASSERT_TRUE(new_tab_action);
  new_tab_action->SetEnabled(false);
  new_tab_action->SetEnabled(true);

  EXPECT_EQ(GetLabelText(*new_tab_button),
            gfx::RemoveAccelerator(text_override));
  if (views::MenuConfig::instance().use_mnemonics) {
    EXPECT_EQ(new_tab_button->GetProperty(views::kMenuMnemonicKey),
              ui::GetMnemonic(text_override));
  }

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, UserGeneratedBookmarkTitlesEscapeAmpersands) {
  BookmarkModelFactory::GetInstance()->SetTestingFactory(
      profile_.get(), BookmarkModelFactory::GetDefaultFactory());
  BookmarkMergedSurfaceServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), BookmarkMergedSurfaceServiceFactory::GetDefaultFactory());

  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile_.get());
  ASSERT_TRUE(bookmark_model);
  bookmark_model->LoadEmptyForTest();

  BookmarkMergedSurfaceService* bookmark_service =
      BookmarkMergedSurfaceServiceFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(bookmark_service);
  bookmark_service->LoadForTesting({});

  const bookmarks::BookmarkNode* bar_node = bookmark_model->bookmark_bar_node();
  const bookmarks::BookmarkNode* bookmark_node = bookmark_model->AddURL(
      bar_node, 0, u"A&B Bookmark", GURL("https://www.google.com"));

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* bookmarks_item =
      root->GetMenuItemByID(kActionBookmarksSubmenu);
  ASSERT_TRUE(bookmarks_item);
  menu.WillShowMenu(bookmarks_item);

  views::MenuItemView* bookmark_entry = nullptr;
  for (views::MenuItemView* item :
       bookmarks_item->GetSubmenu()->GetMenuItems()) {
    if (item->title() == u"A&&B Bookmark") {
      bookmark_entry = item;
      break;
    }
  }
  ASSERT_NE(bookmark_entry, nullptr);
  EXPECT_EQ(bookmark_entry->GetMnemonic(), 0);

  // Verify BookmarkNodeChanged also escapes ampersands.
  bookmark_model->SetTitle(bookmark_node, u"C&D Bookmark",
                           bookmarks::metrics::BookmarkEditSource::kOther);
  EXPECT_EQ(bookmark_entry->title(), u"C&&D Bookmark");
  EXPECT_EQ(bookmark_entry->GetMnemonic(), 0);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest,
       RecentTabsDynamicMenu_UserGeneratedItemsEscapeAmpersands) {
  RecentTabsDynamicMenu dynamic_menu(&mock_window_interface_,
                                     &mock_drag_and_drop_host_);
  auto parent = actions::ActionItem::Builder().Build();

  RecentTabItem tab_item(RecentTabItem::Type::kTab, u"A&B Tab");
  RecentTabItem command_item(RecentTabItem::Type::kCommand, u"&Restore");
  RecentTabItem split_item(RecentTabItem::Type::kSplit, u"X&Y Split");
  split_item.add_child(
      RecentTabItem(RecentTabItem::Type::kSplit, u"R&estore split view"));

  dynamic_menu.CreateRecentTabsActionForTesting(
      parent.get(), {tab_item, command_item, split_item});

  const auto& children = parent->GetChildren().children();
  ASSERT_EQ(children.size(), 3u);
  EXPECT_EQ(children[0]->GetActionItem()->GetTextWithMnemonic(), u"A&&B Tab");
  EXPECT_EQ(children[0]->GetActionItem()->GetText(), u"A&B Tab");
  EXPECT_EQ(children[1]->GetActionItem()->GetTextWithMnemonic(), u"&Restore");
  EXPECT_EQ(children[1]->GetActionItem()->GetText(), u"Restore");

  actions::ActionItem* split_action = children[2]->GetActionItem();
  EXPECT_EQ(split_action->GetTextWithMnemonic(), u"X&&Y Split");
  EXPECT_EQ(split_action->GetText(), u"X&Y Split");
  ASSERT_EQ(split_action->GetChildren().children().size(), 1u);
  EXPECT_EQ(split_action->GetChildren()
                .children()[0]
                ->GetActionItem()
                ->GetTextWithMnemonic(),
            u"R&estore split view");
  EXPECT_EQ(
      split_action->GetChildren().children()[0]->GetActionItem()->GetText(),
      u"Restore split view");
}

TEST_F(ActionAppMenuTest, AllMenuItemsHandledInMetrics) {
  FaviconServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), base::BindRepeating([](content::BrowserContext* context)
                                              -> std::unique_ptr<KeyedService> {
        return std::make_unique<
            testing::NiceMock<favicon::MockFaviconService>>();
      }));

  base::HistogramTester histogram_tester;
  base::MockCallback<base::RepeatingClosure> on_menu_closed;

  EXPECT_CALL(mock_action_invoked_, Call(testing::_, testing::_, testing::_))
      .Times(testing::AnyNumber());

  // Populate dynamic menus with sample items so their child actions are
  // created.
  auto* sync_service = static_cast<tab_groups::FakeTabGroupSyncService*>(
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile_.get()));
  ASSERT_TRUE(sync_service);

  base::Uuid local_guid = base::Uuid::GenerateRandomV4();
  tab_groups::SavedTabGroupTab tab1(GURL("https://example.com/1"), u"Local Tab",
                                    local_guid,
                                    /*position=*/0);
  tab_groups::SavedTabGroup local_group(
      u"Local Group", tab_groups::TabGroupColorId::kBlue, {tab1},
      /*position=*/std::nullopt, local_guid,
      tab_groups::TabGroupId::GenerateNew());
  sync_service->AddGroup(std::move(local_group));

  base::Uuid remote_guid = base::Uuid::GenerateRandomV4();
  tab_groups::SavedTabGroupTab tab2(GURL("https://example.com/2"),
                                    u"Remote Tab", remote_guid,
                                    /*position=*/0);
  tab_groups::SavedTabGroup remote_group(
      u"Remote Group", tab_groups::TabGroupColorId::kRed, {tab2},
      /*position=*/std::nullopt, remote_guid);
  sync_service->AddGroup(std::move(remote_group));

  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_NE(root, nullptr);

  // Recursively expand all submenus so dynamic items are generated.
  auto expand_submenus = [&](this auto& self,
                             views::MenuItemView* parent) -> void {
    if (!parent || !parent->HasSubmenu()) {
      return;
    }
    for (views::MenuItemView* child : parent->GetSubmenu()->GetMenuItems()) {
      if (child->GetType() == views::MenuItemView::Type::kSubMenu) {
        menu.WillShowMenu(child);
        self(child);
      }
    }
  };
  expand_submenus(root);

  // Collect all actionable menu items.
  std::vector<views::MenuItemView*> actionable_items;
  auto collect_items = [&](this auto& self,
                           views::MenuItemView* parent) -> void {
    if (!parent || !parent->HasSubmenu()) {
      return;
    }
    for (views::MenuItemView* child : parent->GetSubmenu()->GetMenuItems()) {
      if (child->GetType() == views::MenuItemView::Type::kNormal ||
          child->GetType() == views::MenuItemView::Type::kCheckbox) {
        actionable_items.push_back(child);
      } else if (child->GetType() == views::MenuItemView::Type::kSubMenu) {
        self(child);
      }
    }
  };
  collect_items(root);

  EXPECT_FALSE(actionable_items.empty());

  // Verify that each actionable menu item is handled in ActionAppMenuMetrics
  // without hitting NOTREACHED().
  for (views::MenuItemView* item : actionable_items) {
    actions::BaseAction* action = menu.GetActionForMenuItemForTesting(item);
    ASSERT_NE(action, nullptr);
    const auto display_type =
        action->GetProperty(AppMenuActionItem::kDisplayTypeKey);
    if (display_type == AppMenuActionItem::DisplayType::kCustom) {
      for (const auto& child_action : action->GetChildren().children()) {
        actions::ActionItem* child_ptr = child_action->GetActionItem();
        // Skip non-actionable labels like zoom percentage.
        if (child_ptr->GetActionId() == kActionZoomNormal) {
          continue;
        }
        ActionAppMenuMetrics metrics;
        metrics.LogMenuAction(child_action.get());
      }
      continue;
    }
    ActionAppMenuMetrics metrics;
    metrics.LogMenuAction(action);
  }
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, MenuHeightPercentageMetric) {
  base::HistogramTester histogram_tester;

  ActionAppMenu menu(&mock_window_interface_, base::DoNothing());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);
  ASSERT_TRUE(root->GetSubmenu());
  ASSERT_TRUE(root->GetSubmenu()->GetScrollViewContainer());

  const int menu_height = root->GetSubmenu()
                              ->GetScrollViewContainer()
                              ->GetPreferredSize({})
                              .height();
  const int screen_height =
      display::Screen::Get()
          ->GetDisplayNearestPoint(button_->button_controller()
                                       ->button()
                                       ->GetAnchorBoundsInScreen()
                                       .origin())
          .bounds()
          .height();
  ASSERT_GT(screen_height, 0);
  const int expected_percentage = menu_height * 100 / screen_height;

  histogram_tester.ExpectUniqueSample("WrenchMenu.MenuHeightPercentage",
                                      expected_percentage, 1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuTest, ActionAppMenuMetricsRecordMenuHeightPercentage) {
  base::HistogramTester histogram_tester;
  ActionAppMenuMetrics metrics;

  metrics.RecordMenuHeightPercentage(500, 1000);
  histogram_tester.ExpectUniqueSample("WrenchMenu.MenuHeightPercentage", 50, 1);

  metrics.RecordMenuHeightPercentage(800, 1000);
  histogram_tester.ExpectBucketCount("WrenchMenu.MenuHeightPercentage", 80, 1);
  histogram_tester.ExpectTotalCount("WrenchMenu.MenuHeightPercentage", 2);

  // Values <= 0 for either height should not be logged.
  metrics.RecordMenuHeightPercentage(0, 1000);
  metrics.RecordMenuHeightPercentage(-50, 1000);
  metrics.RecordMenuHeightPercentage(500, 0);
  metrics.RecordMenuHeightPercentage(500, -100);
  histogram_tester.ExpectTotalCount("WrenchMenu.MenuHeightPercentage", 2);
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(ActionAppMenuTest, ActionAppMenuMetricsShowPasskeyUnlock) {
  auto profile_submenu =
      actions::ActionItem::Builder().SetActionId(kActionProfileSubmenu).Build();
  std::unique_ptr<actions::IndirectActionItem> passkey_item =
      AppMenuActionItem::CreateIndirect(
          kActionShowPasskeyUnlock, browser_actions_->root_action_item(), {});
  ASSERT_NE(passkey_item, nullptr);
  actions::BaseAction* passkey_action = passkey_item.get();
  profile_submenu->AddChild(std::move(passkey_item));

  base::HistogramTester histogram_tester;
  ActionAppMenuMetrics metrics;
  metrics.OnMenuOpened();
  metrics.LogMenuAction(passkey_action);

  histogram_tester.ExpectBucketCount("WrenchMenu.MenuAction",
                                     MENU_ACTION_SHOW_PASSKEY_UNLOCK, 1);
  histogram_tester.ExpectBucketCount("WrenchMenu.MenuAction",
                                     MENU_ACTION_SWITCH_TO_ANOTHER_PROFILE, 0);
  histogram_tester.ExpectTotalCount("WrenchMenu.TimeToAction.ShowPasskeyUnlock",
                                    1);
  histogram_tester.ExpectTotalCount(
      "WrenchMenu.TimeToAction.SwitchToAnotherProfile", 0);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(ActionAppMenuTest, TabGroupSubmenuAccessedMetrics) {
  FaviconServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), base::BindRepeating([](content::BrowserContext* context)
                                              -> std::unique_ptr<KeyedService> {
        return std::make_unique<
            testing::NiceMock<favicon::MockFaviconService>>();
      }));

  base::HistogramTester histogram_tester;
  auto* sync_service = static_cast<tab_groups::FakeTabGroupSyncService*>(
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile_.get()));
  ASSERT_TRUE(sync_service);

  base::Uuid group1_guid = base::Uuid::GenerateRandomV4();
  tab_groups::SavedTabGroupTab tab1(GURL("https://example.com/1"), u"Tab 1",
                                    group1_guid, /*position=*/0);
  sync_service->AddGroup(tab_groups::SavedTabGroup(
      u"Group 1", tab_groups::TabGroupColorId::kBlue, {tab1},
      /*position=*/std::nullopt, group1_guid));

  base::Uuid group2_guid = base::Uuid::GenerateRandomV4();
  tab_groups::SavedTabGroupTab tab2(GURL("https://example.com/2"), u"Tab 2",
                                    group2_guid, /*position=*/0);
  sync_service->AddGroup(tab_groups::SavedTabGroup(
      u"Group 2", tab_groups::TabGroupColorId::kRed, {tab2},
      /*position=*/std::nullopt, group2_guid));

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  views::MenuItemView* root = menu.root_menu_item_for_testing();
  ASSERT_TRUE(root);

  views::MenuItemView* tab_groups_item =
      root->GetMenuItemByID(kActionSavedTabGroupsSubmenu);
  ASSERT_TRUE(tab_groups_item);

  // Opening the top-level "Tab groups" submenu should not record a per-group
  // context menu access.
  menu.WillShowMenu(tab_groups_item);
  histogram_tester.ExpectTotalCount("TabGroups.ContextMenu.Accessed", 0);

  views::SubmenuView* tab_groups_submenu = tab_groups_item->GetSubmenu();
  ASSERT_TRUE(tab_groups_submenu);

  views::MenuItemView* group1_item = nullptr;
  views::MenuItemView* group2_item = nullptr;
  for (views::MenuItemView* item : tab_groups_submenu->GetMenuItems()) {
    if (item->title() == u"Group 1") {
      group1_item = item;
    } else if (item->title() == u"Group 2") {
      group2_item = item;
    }
  }
  ASSERT_NE(group1_item, nullptr);
  ASSERT_NE(group2_item, nullptr);

  // Opening Group 1's submenu records an access.
  menu.WillShowMenu(group1_item);
  histogram_tester.ExpectUniqueSample(
      "TabGroups.ContextMenu.Accessed",
      tab_groups::saved_tab_groups::metrics::SavedTabGroupOpenedSubmenuDesktop::
          kAppMenu,
      1);

  // Opening Group 2's submenu records a second access.
  menu.WillShowMenu(group2_item);
  histogram_tester.ExpectUniqueSample(
      "TabGroups.ContextMenu.Accessed",
      tab_groups::saved_tab_groups::metrics::SavedTabGroupOpenedSubmenuDesktop::
          kAppMenu,
      2);

  // Re-opening Group 1's submenu in the same menu session records a third
  // access.
  menu.WillShowMenu(group1_item);
  histogram_tester.ExpectUniqueSample(
      "TabGroups.ContextMenu.Accessed",
      tab_groups::saved_tab_groups::metrics::SavedTabGroupOpenedSubmenuDesktop::
          kAppMenu,
      3);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuWithSearchTest,
       SearchResultSelectionRecordsSettledQueryMetrics) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  base::HistogramTester histogram_tester;
  AppMenuSearchBarView* search_bar = menu.search_bar_for_testing();
  ASSERT_NE(search_bar, nullptr);
  search_bar->SetText(u"Pr");
  search_bar->SetText(u"Print");

  views::MenuItemView* print_item =
      menu.root_menu_item_for_testing()->GetMenuItemByID(kActionPrint);
  ASSERT_NE(print_item, nullptr);
  EXPECT_CALL(mock_action_invoked_, Call(kActionPrint, _, _));
  menu.ExecuteCommand(print_item->GetCommand(), ui::EF_NONE);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();

  histogram_tester.ExpectUniqueSample("WrenchMenu.Search.HasResults", true, 1);
  histogram_tester.ExpectTotalCount("WrenchMenu.Search.ResultCount", 1);
  histogram_tester.ExpectTotalCount("WrenchMenu.Search.SectionCapHit.Actions",
                                    1);
  histogram_tester.ExpectUniqueSample(
      "WrenchMenu.Search.QueryLength.Chars.Selected", 5, 1);
  histogram_tester.ExpectUniqueSample(
      "WrenchMenu.Search.QueryLength.Words.Selected", 1, 1);
  histogram_tester.ExpectTotalCount(
      "WrenchMenu.Search.QueryLength.Chars.NoResults", 0);
}

TEST_F(ActionAppMenuWithSearchTest,
       SearchCloseWithNoResultsRecordsSettledQueryMetrics) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  base::HistogramTester histogram_tester;
  ASSERT_NE(menu.search_bar_for_testing(), nullptr);
  menu.search_bar_for_testing()->SetText(u"qzxj qzxj");

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();

  histogram_tester.ExpectUniqueSample("WrenchMenu.Search.HasResults", false, 1);
  histogram_tester.ExpectUniqueSample("WrenchMenu.Search.ResultCount", 0, 1);
  histogram_tester.ExpectTotalCount("WrenchMenu.Search.SectionCapHit.Actions",
                                    0);
  histogram_tester.ExpectUniqueSample(
      "WrenchMenu.Search.QueryLength.Chars.NoResults", 9, 1);
  histogram_tester.ExpectUniqueSample(
      "WrenchMenu.Search.QueryLength.Words.NoResults", 2, 1);
  histogram_tester.ExpectTotalCount(
      "WrenchMenu.Search.QueryLength.Chars.Selected", 0);
}

TEST_F(ActionAppMenuWithSearchTest,
       SearchResultSelectionRecordsCategoryAndPositionAcrossSections) {
  actions::ActionItem* translate_action =
      actions::ActionManager::Get().FindAction(
          kActionShowTranslate, browser_actions_->root_action_item());
  ASSERT_NE(translate_action, nullptr);
  translate_action->SetText(u"Target Action");

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());

  actions::BaseAction* bookmarks =
      FindBaseAction(root_action_, kActionBookmarksSubmenu);
  ASSERT_NE(bookmarks, nullptr);
  bookmarks->AddChild(
      actions::ActionItem::Builder().SetText(u"Target Bookmark").Build());

  actions::BaseAction* tab_groups =
      FindBaseAction(root_action_, kActionSavedTabGroupsSubmenu);
  ASSERT_NE(tab_groups, nullptr);
  tab_groups->AddChild(
      actions::ActionItem::Builder().SetText(u"Target Tab Group").Build());

  RecentTabsDynamicMenu recent_tabs_menu(&mock_window_interface_,
                                         &mock_drag_and_drop_host_);
  actions::BaseAction* recent_tabs =
      FindBaseAction(root_action_, kActionRecentTabsSubmenu);
  ASSERT_NE(recent_tabs, nullptr);
  RecentTabItem tab(RecentTabItem::Type::kTab, u"Target Recent Tab");
  tab.set_url(GURL("https://example.com/1"));
  tab.set_is_local(true);
  recent_tabs_menu.CreateRecentTabsActionForTesting(recent_tabs, {tab});

  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  AppMenuSearchBarView* search_bar = menu.search_bar_for_testing();
  ASSERT_NE(search_bar, nullptr);
  search_bar->SetText(u"Target");

  const views::View* const search_bar_row = search_bar->parent();
  const std::u16string settings_search_title =
      l10n_util::GetStringFUTF16(IDS_APP_MENU_SEARCH_IN_SETTINGS, u"Target");
  std::vector<views::MenuItemView*> clickable_results;
  for (views::MenuItemView* item :
       menu.root_menu_item_for_testing()->GetSubmenu()->GetMenuItems()) {
    if (item != search_bar_row &&
        item->GetType() != views::MenuItemView::Type::kTitle &&
        item->title() != settings_search_title) {
      clickable_results.push_back(item);
    }
  }
  ASSERT_EQ(clickable_results.size(), 4u);

  base::HistogramTester histogram_tester;
  EXPECT_CALL(mock_action_invoked_, Call(kActionShowTranslate, _, _));
  for (views::MenuItemView* item : clickable_results) {
    menu.ExecuteCommand(item->GetCommand(), ui::EF_NONE);
  }

  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "WrenchMenu.Search.SelectedResultCategory"),
      testing::ElementsAre(
          base::Bucket(
              static_cast<int>(WrenchMenuSearchResultCategory::kAction), 1),
          base::Bucket(
              static_cast<int>(WrenchMenuSearchResultCategory::kBookmark), 1),
          base::Bucket(
              static_cast<int>(WrenchMenuSearchResultCategory::kTabGroup), 1),
          base::Bucket(
              static_cast<int>(WrenchMenuSearchResultCategory::kRecentTab),
              1)));
  EXPECT_THAT(histogram_tester.GetAllSamples(
                  "WrenchMenu.Search.SelectedResultPosition"),
              testing::ElementsAre(base::Bucket(0, 1), base::Bucket(1, 1),
                                   base::Bucket(2, 1), base::Bucket(3, 1)));
  histogram_tester.ExpectUniqueSample(
      "WrenchMenu.Search.SelectedResultMatchSource",
      WrenchMenuSearchResultMatchSource::kExactTitle, 4);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuWithSearchTest, SearchResultSelectionRecordsMatchSource) {
  class NoOpSearchDelegate : public AppMenuSearchController::Delegate {
   public:
    void ShowSearchResults(actions::ActionItem* results) override {}
    void RestoreMenu() override {}
    void OpenSettingsSearch(std::u16string_view query) override {}
  };

  auto custom_menu_root = actions::ActionItem::Builder().Build();
  auto privacy_submenu =
      actions::ActionItem::Builder().SetText(u"Privacy and security").Build();
  privacy_submenu->AddChild(actions::ActionItem::Builder()
                                .SetActionId(kActionClearBrowsingData)
                                .SetText(u"Clear browsing data")
                                .AddSynonyms({u"incognito"})
                                .Build());
  custom_menu_root->AddChild(std::move(privacy_submenu));

  AppMenuSearchBarView local_search_bar;
  NoOpSearchDelegate local_delegate;
  AppMenuSearchController local_controller(custom_menu_root.get(),
                                           &local_search_bar, &local_delegate);
  local_controller.InitializeSearchIndex();

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  const struct {
    const char* label;
    std::u16string_view query;
    WrenchMenuSearchResultMatchSource expected_source;
  } kCases[] = {
      {"ExactTitle", u"browsing",
       WrenchMenuSearchResultMatchSource::kExactTitle},
      {"FuzzyTitle", u"brwsng", WrenchMenuSearchResultMatchSource::kFuzzyTitle},
      {"SecondaryText", u"Privacy",
       WrenchMenuSearchResultMatchSource::kSecondaryText},
      {"Synonym", u"incognito", WrenchMenuSearchResultMatchSource::kSynonym},
      {"MultiToken", u"data clear",
       WrenchMenuSearchResultMatchSource::kMultiToken},
  };

  const views::View* const search_bar_row =
      menu.search_bar_for_testing()->parent();
  // Keep the displayed results tree alive until replaced or the menu closes.
  std::unique_ptr<actions::ActionItem> active_results;
  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.label);
    std::unique_ptr<actions::ActionItem> results =
        local_controller.Search(test_case.query);
    ASSERT_NE(results, nullptr);
    menu.ShowSearchResults(results.get());
    active_results = std::move(results);

    views::MenuItemView* matched_row = nullptr;
    for (views::MenuItemView* item :
         menu.root_menu_item_for_testing()->GetSubmenu()->GetMenuItems()) {
      if (item != search_bar_row &&
          item->GetType() != views::MenuItemView::Type::kTitle) {
        matched_row = item;
        break;
      }
    }
    ASSERT_NE(matched_row, nullptr);

    base::HistogramTester histogram_tester;
    menu.ExecuteCommand(matched_row->GetCommand(), ui::EF_NONE);
    histogram_tester.ExpectUniqueSample(
        "WrenchMenu.Search.SelectedResultMatchSource",
        test_case.expected_source, 1);
  }

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuWithSearchTest,
       PinnedNotificationAndNormalMenuDoNotRecordSearchSelectionMetrics) {
  actions::ActionItem* global_error_action =
      actions::ActionManager::Get().FindAction(
          kActionGlobalError, browser_actions_->root_action_item());
  ASSERT_NE(global_error_action, nullptr);
  global_error_action->SetVisible(true);
  global_error_action->SetText(u"Extension error");

  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  base::HistogramTester histogram_tester;

  // Normal menu row click before searching does not record selection metrics.
  EXPECT_CALL(mock_action_invoked_, Call(kActionPrint, _, _));
  menu.ExecuteCommand(kActionPrint, ui::EF_NONE);
  histogram_tester.ExpectTotalCount("WrenchMenu.Search.SelectedResultCategory",
                                    0);
  histogram_tester.ExpectTotalCount("WrenchMenu.Search.SelectedResultPosition",
                                    0);
  histogram_tester.ExpectTotalCount(
      "WrenchMenu.Search.SelectedResultMatchSource", 0);

  // Pinned notification click while search results are visible does not record
  // selection metrics or settle the query as selected.
  ASSERT_NE(menu.search_bar_for_testing(), nullptr);
  menu.search_bar_for_testing()->SetText(u"Print");

  views::MenuItemView* notification_item =
      menu.root_menu_item_for_testing()->GetMenuItemByID(kActionGlobalError);
  ASSERT_NE(notification_item, nullptr);
  EXPECT_CALL(mock_action_invoked_, Call(kActionGlobalError, _, _));
  menu.ExecuteCommand(notification_item->GetCommand(), ui::EF_NONE);

  histogram_tester.ExpectTotalCount("WrenchMenu.Search.SelectedResultCategory",
                                    0);
  histogram_tester.ExpectTotalCount("WrenchMenu.Search.SelectedResultPosition",
                                    0);
  histogram_tester.ExpectTotalCount(
      "WrenchMenu.Search.SelectedResultMatchSource", 0);
  histogram_tester.ExpectTotalCount(
      "WrenchMenu.Search.QueryLength.Chars.Selected", 0);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();
}

TEST_F(ActionAppMenuWithSearchTest, SessionOutcomeClickedResultCategories) {
  RecentTabsDynamicMenu recent_tabs_menu(&mock_window_interface_,
                                         &mock_drag_and_drop_host_);
  auto run_click_outcome = [&](auto&& populate, std::u16string_view query,
                               WrenchMenuSearchSessionOutcome expected,
                               std::u16string_view expected_title = {}) {
    base::MockCallback<base::RepeatingClosure> on_menu_closed;
    ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
    populate();

    menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
    ASSERT_TRUE(menu.IsShowing());

    base::HistogramTester histogram_tester;
    ASSERT_NE(menu.search_bar_for_testing(), nullptr);
    menu.search_bar_for_testing()->SetText(query);

    const std::u16string_view target_title =
        expected_title.empty() ? query : expected_title;
    views::MenuItemView* match = nullptr;
    for (views::MenuItemView* item :
         menu.root_menu_item_for_testing()->GetSubmenu()->GetMenuItems()) {
      if (item->title() == target_title) {
        match = item;
        break;
      }
    }
    ASSERT_NE(match, nullptr);

    menu.ExecuteCommand(match->GetCommand(), ui::EF_NONE);
    EXPECT_CALL(on_menu_closed, Run()).Times(1);
    menu.CloseMenu();

    histogram_tester.ExpectUniqueSample("WrenchMenu.Search.SessionOutcome",
                                        expected, 1);
  };

  {
    SCOPED_TRACE("Action");
    EXPECT_CALL(mock_action_invoked_, Call(kActionPrint, _, _));
    run_click_outcome(
        [] {}, u"Print", WrenchMenuSearchSessionOutcome::kClickedAction,
        gfx::RemoveAccelerator(l10n_util::GetStringUTF16(IDS_PRINT)));
  }
  {
    SCOPED_TRACE("Bookmark");
    run_click_outcome(
        [&] {
          actions::BaseAction* submenu =
              FindBaseAction(root_action_, kActionBookmarksSubmenu);
          ASSERT_NE(submenu, nullptr);
          submenu->AddChild(actions::ActionItem::Builder()
                                .SetText(u"UniqueBookmarkTarget")
                                .Build());
        },
        u"UniqueBookmarkTarget",
        WrenchMenuSearchSessionOutcome::kClickedBookmark);
  }
  {
    SCOPED_TRACE("TabGroup");
    run_click_outcome(
        [&] {
          actions::BaseAction* submenu =
              FindBaseAction(root_action_, kActionSavedTabGroupsSubmenu);
          ASSERT_NE(submenu, nullptr);
          submenu->AddChild(actions::ActionItem::Builder()
                                .SetText(u"UniqueTabGroupTarget")
                                .Build());
        },
        u"UniqueTabGroupTarget",
        WrenchMenuSearchSessionOutcome::kClickedTabGroup);
  }
  {
    SCOPED_TRACE("RecentTab");
    run_click_outcome(
        [&] {
          actions::BaseAction* submenu =
              FindBaseAction(root_action_, kActionRecentTabsSubmenu);
          ASSERT_NE(submenu, nullptr);
          RecentTabItem tab(RecentTabItem::Type::kTab,
                            u"UniqueRecentTabTarget");
          tab.set_url(GURL("https://example.com/recent"));
          tab.set_is_local(true);
          recent_tabs_menu.CreateRecentTabsActionForTesting(submenu, {tab});
        },
        u"UniqueRecentTabTarget",
        WrenchMenuSearchSessionOutcome::kClickedRecentTab);
  }
}

TEST_F(ActionAppMenuWithSearchTest, SessionOutcomeClearedAndSelectedMenuItem) {
  auto run_after_clear = [&](auto&& select_item) {
    base::MockCallback<base::RepeatingClosure> on_menu_closed;
    ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
    menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
    ASSERT_TRUE(menu.IsShowing());

    base::HistogramTester histogram_tester;
    ASSERT_NE(menu.search_bar_for_testing(), nullptr);
    menu.search_bar_for_testing()->SetText(u"Print");
    menu.search_bar_for_testing()->SetText(std::u16string());

    EXPECT_CALL(on_menu_closed, Run()).Times(1);
    select_item(menu);
    if (menu.IsShowing()) {
      menu.CloseMenu();
    }

    histogram_tester.ExpectUniqueSample(
        "WrenchMenu.Search.SessionOutcome",
        WrenchMenuSearchSessionOutcome::kClearedAndSelectedMenuItem, 1);
  };

  // Regular menu row via ExecuteCommand.
  run_after_clear([&](ActionAppMenu& menu) {
    EXPECT_CALL(mock_action_invoked_, Call(kActionPrint, _, _));
    menu.ExecuteCommand(kActionPrint, ui::EF_NONE);
  });

  // Footer button via CancelAndEvaluate.
  run_after_clear([&](ActionAppMenu& menu) {
    AppMenuFooterButton* settings_button = GetSettingsFooterButton(menu);
    ASSERT_NE(settings_button, nullptr);
    EXPECT_CALL(mock_action_invoked_, Call(kActionOptions, _, _));
    views::test::ButtonTestApi(settings_button).NotifyDefaultMouseClick();
    EXPECT_FALSE(menu.IsShowing());
  });
}

TEST_F(ActionAppMenuWithSearchTest, SessionOutcomeDismissedAndBelowMinLength) {
  const struct {
    const char* label;
    std::u16string_view query;
    bool clear_query;
    WrenchMenuSearchSessionOutcome expected;
  } kCases[] = {
      {"DismissedWithResults", u"Print", false,
       WrenchMenuSearchSessionOutcome::kDismissedWithResults},
      {"ClearedAfterResultsThenDismissed", u"Print", true,
       WrenchMenuSearchSessionOutcome::kDismissedWithResults},
      {"DismissedWithNoResults", u"qzxj qzxj", false,
       WrenchMenuSearchSessionOutcome::kDismissedWithNoResults},
      {"ClearedAfterNoResultsThenDismissed", u"qzxj qzxj", true,
       WrenchMenuSearchSessionOutcome::kDismissedWithNoResults},
      {"QueryBelowMinLength", u"P", false,
       WrenchMenuSearchSessionOutcome::kQueryBelowMinLength},
  };

  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.label);
    base::MockCallback<base::RepeatingClosure> on_menu_closed;
    ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
    menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
    ASSERT_TRUE(menu.IsShowing());

    base::HistogramTester histogram_tester;
    ASSERT_NE(menu.search_bar_for_testing(), nullptr);
    menu.search_bar_for_testing()->SetText(test_case.query);
    if (test_case.clear_query) {
      menu.search_bar_for_testing()->SetText(std::u16string());
    }

    EXPECT_CALL(on_menu_closed, Run()).Times(1);
    menu.CloseMenu();

    histogram_tester.ExpectUniqueSample("WrenchMenu.Search.SessionOutcome",
                                        test_case.expected, 1);
  }
}

TEST_F(ActionAppMenuWithSearchTest, SessionOutcomeFocusedNoQuery) {
  auto send_down = [](ActionAppMenu& menu) {
    views::MenuController* controller =
        menu.root_menu_item_for_testing()->GetMenuController();
    ASSERT_NE(controller, nullptr);
    ui::KeyEvent down(ui::EventType::kKeyPressed, ui::VKEY_DOWN, ui::EF_NONE);
    controller->OnWillDispatchKeyEvent(&down);
  };

  // Pointer-focusing then moving selection off still logs kFocusedNoQuery on
  // dismiss.
  {
    ShowWidgetForPointerEvents();
    base::MockCallback<base::RepeatingClosure> on_menu_closed;
    ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
    menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
    ASSERT_TRUE(menu.IsShowing());

    base::HistogramTester histogram_tester;
    views::Textfield* search_field =
        GetSearchField(menu.search_bar_for_testing());
    ASSERT_NE(search_field, nullptr);
    ClickAt(search_field, search_field->GetLocalBounds().CenterPoint());
    ASSERT_TRUE(search_field->HasFocus());
    send_down(menu);
    ASSERT_FALSE(search_field->HasFocus());

    EXPECT_CALL(on_menu_closed, Run()).Times(1);
    menu.CloseMenu();
    histogram_tester.ExpectUniqueSample(
        "WrenchMenu.Search.SessionOutcome",
        WrenchMenuSearchSessionOutcome::kFocusedNoQuery, 1);
  }

  // Dismissing while keyboard-focused in the search bar logs kFocusedNoQuery.
  {
    base::MockCallback<base::RepeatingClosure> on_menu_closed;
    ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
    menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
    ASSERT_TRUE(menu.IsShowing());

    base::HistogramTester histogram_tester;
    views::Textfield* search_field =
        GetSearchField(menu.search_bar_for_testing());
    ASSERT_NE(search_field, nullptr);
    send_down(menu);
    ASSERT_TRUE(search_field->HasFocus());

    EXPECT_CALL(on_menu_closed, Run()).Times(1);
    menu.CloseMenu();
    histogram_tester.ExpectUniqueSample(
        "WrenchMenu.Search.SessionOutcome",
        WrenchMenuSearchSessionOutcome::kFocusedNoQuery, 1);
  }
}

TEST_F(ActionAppMenuWithSearchTest,
       SessionOutcomeDownArrowPassThroughDoesNotLog) {
  auto pass_through_down = [&](ActionAppMenu& menu) {
    views::Textfield* search_field =
        GetSearchField(menu.search_bar_for_testing());
    ASSERT_NE(search_field, nullptr);
    views::MenuController* controller =
        menu.root_menu_item_for_testing()->GetMenuController();
    ASSERT_NE(controller, nullptr);
    ui::KeyEvent down1(ui::EventType::kKeyPressed, ui::VKEY_DOWN, ui::EF_NONE);
    controller->OnWillDispatchKeyEvent(&down1);
    ASSERT_TRUE(search_field->HasFocus());
    ui::KeyEvent down2(ui::EventType::kKeyPressed, ui::VKEY_DOWN, ui::EF_NONE);
    controller->OnWillDispatchKeyEvent(&down2);
    ASSERT_FALSE(search_field->HasFocus());
  };

  auto run_no_outcome_case = [&](auto&& act) {
    base::MockCallback<base::RepeatingClosure> on_menu_closed;
    ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
    menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
    ASSERT_TRUE(menu.IsShowing());

    base::HistogramTester histogram_tester;
    EXPECT_CALL(on_menu_closed, Run()).Times(1);
    act(menu);
    if (menu.IsShowing()) {
      menu.CloseMenu();
    }
    histogram_tester.ExpectTotalCount("WrenchMenu.Search.SessionOutcome", 0);
  };

  // Down through SearchField, then select a normal menu item.
  run_no_outcome_case([&](ActionAppMenu& menu) {
    pass_through_down(menu);
    EXPECT_CALL(mock_action_invoked_, Call(kActionPrint, _, _));
    menu.ExecuteCommand(kActionPrint, ui::EF_NONE);
  });

  // Down through SearchField, then click a footer button (CancelAndEvaluate).
  run_no_outcome_case([&](ActionAppMenu& menu) {
    pass_through_down(menu);
    AppMenuFooterButton* settings_button = GetSettingsFooterButton(menu);
    ASSERT_NE(settings_button, nullptr);
    EXPECT_CALL(mock_action_invoked_, Call(kActionOptions, _, _));
    views::test::ButtonTestApi(settings_button).NotifyDefaultMouseClick();
    EXPECT_FALSE(menu.IsShowing());
  });

  // Down through SearchField onto normal menu items, then dismiss.
  run_no_outcome_case([&](ActionAppMenu& menu) { pass_through_down(menu); });

  // Pointer-focus without typing, then click a normal menu item.
  ShowWidgetForPointerEvents();
  run_no_outcome_case([&](ActionAppMenu& menu) {
    views::Textfield* search_field =
        GetSearchField(menu.search_bar_for_testing());
    ASSERT_NE(search_field, nullptr);
    ClickAt(search_field, search_field->GetLocalBounds().CenterPoint());
    ASSERT_TRUE(search_field->HasFocus());
    EXPECT_CALL(mock_action_invoked_, Call(kActionPrint, _, _));
    menu.ExecuteCommand(kActionPrint, ui::EF_NONE);
  });
}

TEST_F(ActionAppMenuWithSearchTest,
       SessionOutcomeZoomRepeatableClicksDoNotDoubleLog) {
  base::MockCallback<base::RepeatingClosure> on_menu_closed;
  ActionAppMenu menu(&mock_window_interface_, on_menu_closed.Get());
  menu.RunMenu(button_->button_controller(), views::MenuRunner::NO_FLAGS);
  ASSERT_TRUE(menu.IsShowing());

  base::HistogramTester histogram_tester;
  ASSERT_NE(menu.search_bar_for_testing(), nullptr);
  menu.search_bar_for_testing()->SetText(u"Zoom In");

  views::MenuItemView* zoom_in_item =
      menu.root_menu_item_for_testing()->GetMenuItemByID(kActionZoomPlus);
  ASSERT_NE(zoom_in_item, nullptr);

  EXPECT_CALL(on_menu_closed, Run()).Times(0);
  EXPECT_CALL(mock_action_invoked_, Call(kActionZoomPlus, _, _)).Times(2);
  ActivateMenuItemWithEnter(zoom_in_item);
  EXPECT_TRUE(menu.IsShowing());
  ActivateMenuItemWithEnter(zoom_in_item);
  EXPECT_TRUE(menu.IsShowing());
  testing::Mock::VerifyAndClearExpectations(&on_menu_closed);

  EXPECT_CALL(on_menu_closed, Run()).Times(1);
  menu.CloseMenu();

  histogram_tester.ExpectUniqueSample(
      "WrenchMenu.Search.SessionOutcome",
      WrenchMenuSearchSessionOutcome::kClickedAction, 1);
}

}  // namespace
