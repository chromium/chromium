// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/app_menu/action_app_menu_manager.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/debug/profiler.h"
#include "base/functional/bind.h"
#include "base/functional/function_ref.h"
#include "base/i18n/rtl.h"
#include "base/memory/raw_ptr.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/defaults.h"
#include "chrome/browser/enterprise/isolated_mode/isolated_mode_settings_service_factory.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/media/router/media_router_feature.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profiles_state.h"
#include "chrome/browser/search/background/ntp_custom_background_service_factory.h"
#include "chrome/browser/sharing_hub/sharing_hub_features.h"
#include "chrome/browser/ttc/core/ttc_keyed_service.h"
#include "chrome/browser/ui/actions/actions_util.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/actions/command_action_updater.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/managed_ui.h"
#include "chrome/browser/ui/safety_hub/menu_notification_service.h"
#include "chrome/browser/ui/safety_hub/menu_notification_service_factory.h"
#include "chrome/browser/ui/safety_hub/safety_hub_util.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "ui/base/accelerators/menu_label_accelerator_util.h"
#include "ui/base/class_property.h"
#include "ui/base/l10n/localized_strings.h"
#include "ui/base/models/menu_separator_types.h"
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "chrome/browser/global_features.h"
#include "chrome/browser/lifetime/scheduled_restart_manager.h"
#endif
#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/resources/grit/chromeos_strings.h"
#include "chromeos/ui/frame/desks/move_to_desks_menu_delegate.h"
#include "chromeos/ui/frame/desks/move_to_desks_menu_model.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "ui/base/base_window.h"
#include "ui/display/screen.h"
#include "ui/views/widget/widget.h"
#endif
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
#include "chrome/browser/feedback/report_unsafe_site_dialog.h"
#include "chrome/browser/feedback/show_feedback_page.h"
#include "chrome/browser/ui/webui/whats_new/whats_new_util.h"
#endif
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/lens/lens_overlay_entry_point_controller.h"
#include "chrome/browser/ui/profiles/profile_view_utils.h"
#include "chrome/browser/ui/tabs/remote_tabs_menu_util.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/toolbar/app_menu_icon_controller.h"
#include "chrome/browser/ui/toolbar/app_menu_model.h"
#include "chrome/browser/ui/toolbar/bookmark_sub_menu_model.h"
#include "chrome/browser/ui/toolbar/chrome_labs/chrome_labs_prefs.h"
#include "chrome/browser/ui/toolbar/chrome_labs/chrome_labs_utils.h"
#include "chrome/browser/ui/toolbar/reading_list_sub_menu_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/views/app_menu/app_menu_zoom_view.h"
#include "chrome/browser/ui/views/app_menu/bookmarks_dynamic_menu.h"
#include "chrome/browser/ui/views/app_menu/profile_dynamic_menu.h"
#include "chrome/browser/ui/views/app_menu/recent_tabs_dynamic_menu.h"
#include "chrome/browser/ui/views/app_menu/send_tab_to_self_dynamic_menu.h"
#include "chrome/browser/ui/views/app_menu/tab_group_dynamic_menu.h"
#include "chrome/browser/ui/views/bookmarks/saved_tab_groups/saved_tab_group_everything_menu.h"
#include "chrome/browser/ui/views/toolbar/toolbar_button_menu_highlighter.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/browser/ui/web_applications/web_app_browser_controller.h"
#include "chrome/browser/ui/web_applications/web_app_menu_model.h"
#include "chrome/browser/ui/web_applications/web_app_ui_utils.h"
#include "chrome/browser/ui/webui/side_panel/customize_chrome/customize_chrome_page_handler.h"
#include "chrome/browser/user_education/user_education_service.h"
#include "chrome/browser/user_education/user_education_service_factory.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/generated_resources.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/common/bookmark_bar_visibility_state.h"
#include "components/bookmarks/common/bookmark_pref_names.h"
#include "components/contextual_tasks/public/features.h"
#include "components/lens/lens_features.h"
#include "components/prefs/pref_service.h"
#include "components/search/ntp_features.h"
#include "components/send_tab_to_self/features.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/skills/features.h"
#include "components/sync/base/features.h"
#include "components/user_education/common/tutorial/tutorial_description.h"
#include "components/user_education/common/tutorial/tutorial_registry.h"
#include "components/user_education/common/tutorial/tutorial_service.h"
#include "components/vector_icons/vector_icons.h"
#include "content/public/browser/web_contents.h"
#include "extensions/buildflags/buildflags.h"
#if BUILDFLAG(ENABLE_EXTENSIONS)
#include "chrome/browser/extensions/extension_ui_util.h"
#include "chrome/browser/ui/extensions/extensions_container.h"
#endif
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "ui/actions/action_id.h"
#include "ui/actions/actions.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/models/menu_model.h"
#include "ui/base/ui_base_features.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/view_class_properties.h"

namespace {

#if BUILDFLAG(IS_CHROMEOS)
bool IsRequestingTabletSite(BrowserWindowInterface* browser) {
  if (!browser || !browser->GetTabStripModel()) {
    return false;
  }
  content::WebContents* current_tab =
      browser->GetTabStripModel()->GetActiveWebContents();
  if (!current_tab) {
    return false;
  }
  content::NavigationEntry* entry =
      current_tab->GetController().GetLastCommittedEntry();
  if (!entry) {
    return false;
  }
  return entry->GetIsOverridingUserAgent();
}
#endif

bool ArePromotionsEnabled() {
  PrefService* local_state = g_browser_process->local_state();
  return local_state && local_state->GetBoolean(prefs::kPromotionsEnabled);
}

#if !BUILDFLAG(IS_CHROMEOS)
std::u16string GetProfileName(Profile* profile) {
  if (profile->IsEnterpriseIsolatedModeProfile()) {
    return l10n_util::GetStringUTF16(IDS_ISOLATED_MODE_PROFILE_MENU_TITLE);
  } else if (profile->IsIncognitoProfile()) {
    return l10n_util::GetStringUTF16(IDS_INCOGNITO_PROFILE_MENU_TITLE);
  } else if (profile->IsGuestSession()) {
    return l10n_util::GetStringUTF16(IDS_GUEST_PROFILE_NAME);
  } else if (g_browser_process && g_browser_process->profile_manager()) {
    ProfileAttributesEntry* profile_attributes =
        GetProfileAttributesFromProfile(profile);
    if (profile_attributes) {
      return GetProfileMenuDisplayName(profile_attributes);
    }
  }
  return std::u16string();
}
#endif

bool ShouldAllowOpenInChrome(BrowserWindowInterface* browser) {
  // Isolated Web Apps shouldn't be opened in Chrome.
  const bool is_isolated_web_app =
      web_app::AppBrowserController::IsIsolatedWebApp(browser);
  // Web Apps with enabled prevent close shouldn't be opened in Chrome.
  auto* const app_controller = web_app::AppBrowserController::From(browser);
  const bool prevent_close_enabled =
      app_controller && app_controller->IsPreventCloseEnabled();
  return !is_isolated_web_app && !prevent_close_enabled;
}

// Builder helper to simplify declaring the action item structure for the app
// menu.
class AppMenuBuilder {
 public:
  using DisplayType = AppMenuActionItem::DisplayType;

  AppMenuBuilder(actions::ActionItem* parent,
                 BrowserWindowInterface* browser_window_interface,
                 ui::ElementIdentifier highlighted_menu_identifier,
                 std::optional<ui::ColorId> bg_color = std::nullopt,
                 std::optional<ui::ColorId> fg_color = std::nullopt,
                 DisplayType default_display_type = DisplayType::kRow)
      : AppMenuBuilder(static_cast<actions::BaseAction*>(parent),
                       browser_window_interface,
                       highlighted_menu_identifier,
                       bg_color,
                       fg_color,
                       default_display_type) {}
  AppMenuBuilder(actions::BaseAction* parent,
                 BrowserWindowInterface* browser_window_interface,
                 ui::ElementIdentifier highlighted_menu_identifier,
                 std::optional<ui::ColorId> bg_color = std::nullopt,
                 std::optional<ui::ColorId> fg_color = std::nullopt,
                 DisplayType default_display_type = DisplayType::kRow)
      : parent_(parent),
        browser_window_interface_(browser_window_interface),
        scope_(BrowserActions::From(browser_window_interface_)
                   ->root_action_item()),
        highlighted_menu_identifier_(highlighted_menu_identifier),
        bg_color_(bg_color),
        fg_color_(fg_color),
        default_display_type_(default_display_type) {}
  AppMenuBuilder(const AppMenuBuilder&) = delete;
  AppMenuBuilder& operator=(const AppMenuBuilder&) = delete;
  ~AppMenuBuilder() = default;

  // Adds an action item.
  AppMenuBuilder& AddAction(actions::ActionId id,
                            AppMenuActionItem::ActionParams params = {}) {
    if (!params.container_color.has_value()) {
      params.container_color = bg_color_;
    }
    if (!params.foreground_color.has_value()) {
      params.foreground_color = fg_color_;
    }
    if (!params.display_type.has_value()) {
      params.display_type = default_display_type_;
    }
    if (!params.is_alerted.has_value()) {
      params.is_alerted = IsElementIdAlerted(params.element_id);
    }
    if (params.is_alerted.value()) {
      has_alerted_child_ = true;
    }
    auto item =
        AppMenuActionItem::CreateIndirect(id, scope_, std::move(params));
    if (item && parent_) {
      parent_->AddChild(std::move(item));
    }
    return *this;
  }

  // Adds a directly constructed action item.
  AppMenuBuilder& AddActionItem(std::unique_ptr<actions::ActionItem> item) {
    if (item && parent_) {
      parent_->AddChild(std::move(item));
    }
    return *this;
  }

  // Adds a header item to the current parent without modifying the parent.
  AppMenuBuilder& AddHeader(
      int string_id,
      ui::ElementIdentifier element_id = ui::ElementIdentifier()) {
    auto header_item = AppMenuActionItem::CreateHeader(
        l10n_util::GetStringUTF16(string_id), bg_color_, element_id);
    if (parent_) {
      parent_->AddChild(std::move(header_item));
    }
    return *this;
  }

  AppMenuBuilder& AddDivider(
      ui::MenuSeparatorType type = ui::NORMAL_SEPARATOR) {
    auto item = AppMenuActionItem::CreateDivider(type);
    if (parent_) {
      parent_->AddChild(std::move(item));
    }
    return *this;
  }

  // Adds a static submenu via lambda.
  AppMenuBuilder& AddSubmenu(
      actions::ActionId id,
      base::FunctionRef<void(AppMenuBuilder&)> build_submenu,
      AppMenuActionItem::ActionParams params = {}) {
    if (!params.container_color.has_value()) {
      params.container_color = bg_color_;
    }
    if (!params.foreground_color.has_value()) {
      params.foreground_color = fg_color_;
    }
    if (!params.display_type.has_value()) {
      params.display_type = default_display_type_;
    }
    if (!params.is_alerted.has_value()) {
      params.is_alerted = IsElementIdAlerted(params.element_id);
    }
    const bool self_alerted = params.is_alerted.value();
    auto item =
        AppMenuActionItem::CreateIndirect(id, scope_, std::move(params));
    if (!item || !parent_) {
      return *this;
    }
    auto* item_ptr = parent_->AddChild(std::move(item));
    AppMenuBuilder sub_builder(item_ptr, browser_window_interface_,
                               highlighted_menu_identifier_);
    build_submenu(sub_builder);
    // If any item inside the submenu is alerted as part of a running tutorial
    // or IPH promo, also alert this parent submenu row so the user knows which
    // submenu to open, and propagate the alerted state up to any outer submenu.
    if (sub_builder.has_alerted_child_) {
      item_ptr->SetProperty(AppMenuActionItem::kIsAlertedKey, true);
    }
    if (self_alerted || sub_builder.has_alerted_child_) {
      has_alerted_child_ = true;
    }
    return *this;
  }

  // Adds a structural section container, optionally populated via lambda.
  AppMenuBuilder& AddSection(
      DisplayType display_type,
      std::optional<base::FunctionRef<void(AppMenuBuilder&)>> build_section =
          std::nullopt,
      std::optional<ui::ColorId> bg_color = std::nullopt,
      std::optional<ui::ColorId> fg_color = std::nullopt) {
    if (!parent_) {
      return *this;
    }
    const std::optional<ui::ColorId> section_bg_color =
        bg_color.has_value() ? bg_color : bg_color_;
    const std::optional<ui::ColorId> section_fg_color =
        fg_color.has_value() ? fg_color : fg_color_;
    auto item = actions::ActionItem::Builder().Build();
    item->SetProperty(AppMenuActionItem::kDisplayTypeKey, display_type);
    if (section_bg_color.has_value()) {
      item->SetProperty(AppMenuActionItem::kContainerColorKey,
                        section_bg_color.value());
    }
    if (section_fg_color.has_value()) {
      item->SetProperty(AppMenuActionItem::kForegroundColorKey,
                        section_fg_color.value());
    }
    auto* item_ptr = parent_->AddChild(std::move(item));
    if (build_section.has_value()) {
      AppMenuBuilder section_builder(item_ptr, browser_window_interface_,
                                     highlighted_menu_identifier_,
                                     section_bg_color, section_fg_color);
      (*build_section)(section_builder);
    }
    return *this;
  }

  // Adds a dynamic submenu populated at runtime.
  AppMenuBuilder& AddDynamicSubmenu(
      actions::ActionId id,
      actions::BaseAction::PopulateChildActions populate_callback,
      std::optional<base::FunctionRef<void(AppMenuBuilder&)>> build_submenu =
          std::nullopt,
      AppMenuActionItem::ActionParams params = {}) {
    if (!params.container_color.has_value()) {
      params.container_color = bg_color_;
    }
    if (!params.foreground_color.has_value()) {
      params.foreground_color = fg_color_;
    }
    if (!params.is_alerted.has_value()) {
      params.is_alerted = IsElementIdAlerted(params.element_id);
    }
    const bool self_alerted = params.is_alerted.value();
    auto item =
        AppMenuActionItem::CreateIndirect(id, scope_, std::move(params));
    if (!item || !parent_) {
      return *this;
    }
    bool sub_alerted = false;
    if (build_submenu.has_value()) {
      AppMenuBuilder sub_builder(item.get(), browser_window_interface_,
                                 highlighted_menu_identifier_);
      (*build_submenu)(sub_builder);
      sub_alerted = sub_builder.has_alerted_child_;
    }
    // Propagate any alerted child item in `build_submenu` to this parent
    // submenu row and to any enclosing submenu.
    if (sub_alerted) {
      item->SetProperty(AppMenuActionItem::kIsAlertedKey, true);
    }
    if (self_alerted || sub_alerted) {
      has_alerted_child_ = true;
    }

    // Skip populating children for hidden submenu actions (e.g. actions
    // hidden behind a disabled feature flag).
    if (item->GetActionItem()->GetVisible()) {
      item->SetPopulateChildrenCallback(std::move(populate_callback));
      item->PopulateChildItems();
    }
    parent_->AddChild(std::move(item));
    return *this;
  }

  // Adds a dynamic section directly into the current parent item via callback.
  AppMenuBuilder& AddDynamicSection(
      base::FunctionRef<void(actions::BaseAction*)> build_section) {
    if (parent_) {
      build_section(parent_);
    }
    return *this;
  }

 private:
  // Returns true if `element_id` is targeted by an active IPH promo anchored to
  // the app menu button or by any step (or conditional branch step) of a
  // currently running tutorial for this profile, so the menu item can be
  // highlighted with a pulsing alert indicator.
  bool IsElementIdAlerted(ui::ElementIdentifier element_id) const {
    if (!element_id) {
      return false;
    }
    if (element_id == highlighted_menu_identifier_) {
      return true;
    }
    auto* const user_ed_service =
        UserEducationServiceFactory::GetForBrowserContext(
            browser_window_interface_->GetProfile());
    if (!user_ed_service || !user_ed_service->tutorial_service() ||
        !user_ed_service->tutorial_service()->IsRunningTutorial()) {
      return false;
    }
    const auto& registry = user_ed_service->tutorial_registry();
    for (const auto& id : registry.GetTutorialIdentifiers()) {
      if (!user_ed_service->tutorial_service()->IsRunningTutorial(id)) {
        continue;
      }
      const auto* const desc = registry.GetTutorialDescription(id);
      if (!desc) {
        continue;
      }
      for (const auto& step : desc->steps) {
        if (step.element_id() == element_id) {
          return true;
        }
        for (const auto& branch : step.branches()) {
          for (const auto& branch_step : branch.second) {
            if (branch_step.element_id() == element_id) {
              return true;
            }
          }
        }
      }
    }
    return false;
  }

  raw_ptr<actions::BaseAction> parent_;
  raw_ptr<BrowserWindowInterface> browser_window_interface_;
  raw_ptr<actions::ActionItem> scope_;
  ui::ElementIdentifier highlighted_menu_identifier_;
  std::optional<ui::ColorId> bg_color_;
  std::optional<ui::ColorId> fg_color_;
  DisplayType default_display_type_ = DisplayType::kRow;
  // Tracks whether any action or nested submenu added by this builder is
  // alerted, so parent submenu rows can also be highlighted when a child item
  // inside the submenu is targeted by a tutorial or IPH promo.
  bool has_alerted_child_ = false;
};

}  // namespace

ActionAppMenuManager::ActionAppMenuManager(
    BrowserWindowInterface* browser_window_interface,
    AppMenuDragAndDropDelegate::Host* drag_and_drop_host)
    : browser_window_interface_(browser_window_interface),
      recent_tabs_menu_(
          std::make_unique<RecentTabsDynamicMenu>(browser_window_interface,
                                                  drag_and_drop_host)),
      bookmarks_menu_(
          std::make_unique<BookmarksDynamicMenu>(browser_window_interface,
                                                 drag_and_drop_host)),
      tab_groups_menu_(
          std::make_unique<TabGroupDynamicMenu>(browser_window_interface)),
      send_tab_to_self_menu_(
          std::make_unique<SendTabToSelfDynamicMenu>(browser_window_interface)),
      profile_menu_(
          std::make_unique<ProfileDynamicMenu>(browser_window_interface)) {}

ActionAppMenuManager::~ActionAppMenuManager() {
  bookmarks_menu_->OnMenuClosed();
  if (actions::ActionItem* root = GetAppMenuRoot()) {
    root->ResetActionList();
  }
}

actions::ActionItem* ActionAppMenuManager::GetAppMenuRoot() const {
  return actions::ActionManager::Get().FindAction(
      kActionAppMenuRoot,
      BrowserActions::From(browser_window_interface_)->root_action_item());
}

void ActionAppMenuManager::CreateMenuHierarchy() {
  actions::ActionItem* root = GetAppMenuRoot();
  if (!root) {
    return;
  }

  app_menu_timer_ = base::ElapsedTimer();
  is_showing_safety_hub_notification_ = false;

  if (auto highlight_info = ToolbarButtonMenuHighlighter::MaybeHighlight(
          browser_window_interface_, kToolbarAppMenuButtonElementId)) {
    highlighted_menu_identifier_ = highlight_info->highlighted_menu_identifier;
    promo_handle_ = std::move(highlight_info->promo_handle);
  }

  if (web_app::AppBrowserController::IsWebApp(browser_window_interface_)) {
    AddWebAppActions(root);
  } else {
    AddBrowserActions(root);
  }
}

void ActionAppMenuManager::OnWillShowSubMenu(actions::BaseAction* base_action) {
  if (!base_action) {
    return;
  }
  if (base_action->GetActionItem()->GetActionId() == kActionSendTabToSelf) {
    send_tab_to_self_menu_->OnSubmenuWillShow();
  }
}

void ActionAppMenuManager::OnMenuClosed() {
  promo_handle_.Release();
  highlighted_menu_identifier_ = ui::ElementIdentifier();
  if (is_showing_safety_hub_notification_) {
    safety_hub_util::MaybeNotifyMenuNotificationSeen(
        browser_window_interface_->GetProfile(), app_menu_timer_.Elapsed());
    is_showing_safety_hub_notification_ = false;
  }
  bookmarks_menu_->OnMenuClosed();
  send_tab_to_self_menu_->OnMenuClosed();
  GetAppMenuRoot()->ResetActionList();
}

void ActionAppMenuManager::SetTimerForTesting(base::ElapsedTimer timer) {
  app_menu_timer_ = std::move(timer);
}

void ActionAppMenuManager::AddBrowserActions(actions::ActionItem* root) {
  AddNotificationActions(root);
  AddSearchBarAction(root);
  AddBlockHeaderActions(root);
  AddYourChromeActions(root);
  AddToolsAndActionsActions(root);
  AddFooterActions(root);
}

void ActionAppMenuManager::AddNotificationActions(actions::ActionItem* root) {
  actions::ActionItem* scope =
      BrowserActions::From(browser_window_interface_)->root_action_item();
  AppMenuBuilder(root, browser_window_interface_, highlighted_menu_identifier_,
                 ui::kColorAppMenuUpgradeRowBackground)
      .AddSection(DisplayType::kSection, [this,
                                          scope](AppMenuBuilder& section) {
        bool has_notification = false;

        // Helper for adding a notification if its action is visible, with an
        // optional leading spacer if there is another notification already
        // added.
        auto maybe_add_notification =
            [&section, scope, &has_notification](
                actions::ActionId id,
                AppMenuActionItem::ActionParams params = {}) {
              actions::ActionItem* action =
                  actions::ActionManager::Get().FindAction(id, scope);
              CHECK(action);
              if (!action->GetVisible()) {
                return false;
              }
              if (has_notification) {
                section.AddDivider(ui::MenuSeparatorType::SPACING_SEPARATOR);
              }
              params.display_type = DisplayType::kNotification;
              params.item_height = AppMenuActionItem::ItemHeight::kMedium;
              section.AddAction(id, std::move(params));
              has_notification = true;
              return true;
            };

        actions::ActionItem* upgrade_action =
            actions::ActionManager::Get().FindAction(kActionUpgradeDialog,
                                                     scope);
        CHECK(upgrade_action);
        if (upgrade_action->GetVisible()) {
          bool show_scheduled_restart = false;
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
          actions::ActionItem* scheduled_restart_action =
              actions::ActionManager::Get().FindAction(
                  kActionScheduledRestartDialog, scope);
          CHECK(scheduled_restart_action);
          // Only update visibility when `ScheduledRestartManager` exists. In
          // production the action starts hidden when the manager is absent; in
          // unit tests without `GlobalFeatures`, tests set `ActionItem`
          // visibility directly.
          if (g_browser_process && g_browser_process->GetFeatures()) {
            if (auto* srm = g_browser_process->GetFeatures()
                                ->scheduled_restart_manager()) {
              scheduled_restart_action->SetVisible(
                  scheduled_restart::ScheduledRestartManager::
                      IsAppMenuItemEnabled() &&
                  srm->IsUpgradeAvailableForScheduling());
            }
          }
          show_scheduled_restart = scheduled_restart_action->GetVisible();
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

          if (show_scheduled_restart) {
            section.AddSubmenu(
                kActionUpgradeSubmenu,
                [](AppMenuBuilder& sub) {
                  sub.AddAction(
                      kActionUpgradeDialog,
                      {.text_override = l10n_util::GetStringUTF16(
                           IDS_RELAUNCH_RECOMMENDED_RESTART_NOW),
                       .icon_override = ui::ImageModel::FromVectorIcon(
                           features::IsRoundedIconsEnabled()
                               ? kRocketLaunchIcon
                               : kBrowserToolsUpdateChromeRefreshOldIcon,
                           ui::kColorMenuIcon)});
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
                  sub.AddAction(
                      kActionScheduledRestartDialog,
                      {.text_override = l10n_util::GetStringUTF16(
                           IDS_SCHEDULED_RESTART_SUBMENU_ITEM),
                       .element_id = AppMenuModel::kScheduledRestartMenuItem});
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
                },
                {.display_type = DisplayType::kNotification,
                 .text_override = std::u16string(upgrade_action->GetText()),
                 .icon_override = upgrade_action->GetImage(),
                 .item_height = AppMenuActionItem::ItemHeight::kMedium});
            has_notification = true;
          } else {
            maybe_add_notification(
                kActionUpgradeDialog,
                {.minor_text = AppMenuModel::GetUpgradeDialogSubstringText()});
          }
        }

        // At most one non-upgrade notification item (Safety Hub, Global
        // Error, or Default Browser, which are ordered by priority) should
        // be shown at a time. Return early as soon as the first one is added.

        // Query for the correct safety hub notification (if any) rather than
        // adding all potential actions here and allowing their visibility to
        // be determined by the action itself because
        // safety_hub_service->GetNotificationToShow() carries side effects and
        // is intended to be called once per menu show.
        if (auto* safety_hub_service =
                SafetyHubMenuNotificationServiceFactory::GetForProfile(
                    browser_window_interface_->GetProfile())) {
          if (std::optional<MenuNotificationEntry> notification =
                  safety_hub_service->GetNotificationToShow()) {
            if (std::optional<actions::ActionId> action_id =
                    chrome::CommandActionUpdater::GetActionId(
                        notification->command)) {
              if (maybe_add_notification(action_id.value(),
                                         {.text_override = notification->label,
                                          .action_param = static_cast<int>(
                                              notification->module)})) {
                safety_hub_util::LogMenuNotificationImpression(
                    notification->module);
                is_showing_safety_hub_notification_ = true;
                return;
              }
            }
          }
        }

        if (maybe_add_notification(kActionGlobalError)) {
          return;
        }

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
        maybe_add_notification(
            kActionSetBrowserAsDefault,
            {.element_id = AppMenuModel::kSetBrowserAsDefaultMenuItem});
#endif
      });
}

void ActionAppMenuManager::AddSearchBarAction(actions::ActionItem* root) {
  if (base::FeatureList::IsEnabled(features::kChroMenuSearch)) {
    AppMenuBuilder(root, browser_window_interface_,
                   highlighted_menu_identifier_)
        .AddSection(DisplayType::kSearch);
  }
}

void ActionAppMenuManager::AddBlockHeaderActions(actions::ActionItem* root) {
  AppMenuBuilder(root, browser_window_interface_, highlighted_menu_identifier_)
      .AddSection(DisplayType::kBlock, [this](AppMenuBuilder& section) {
        Profile* profile = browser_window_interface_->GetProfile();
        std::optional<std::u16string> new_tab_text_override;
        if (profile->IsEnterpriseIsolatedModeProfile()) {
          new_tab_text_override = chrome::GetCleanText(
              l10n_util::GetStringUTF16(IDS_NEW_ISOLATED_TAB),
              chrome::CleanTextOptions::kEllipses);
        } else if (profile->IsIncognitoProfile()) {
          new_tab_text_override = chrome::GetCleanText(
              l10n_util::GetStringUTF16(IDS_NEW_INCOGNITO_TAB),
              chrome::CleanTextOptions::kEllipses);
        }
        section
            .AddAction(
                kActionNewTab,
                {.display_type = DisplayType::kBlock,
                 .text_override = new_tab_text_override,
                 .icon_override = ui::ImageModel::FromVectorIcon(
                     features::IsRoundedIconsEnabled() ? kTabIcon
                                                       : kNewTabRefreshOldIcon,
                     ui::kColorIcon, ui::SimpleMenuModel::kDefaultIconSize)})
            .AddAction(kActionNewWindow, {.display_type = DisplayType::kBlock});

        if (!profile->IsGuestSession()) {
          if (enterprise_isolated_mode::IsolatedModeReplacesIncognito(
                  profile)) {
            section.AddAction(
                kActionNewIsolatedWindow,
                {.display_type = DisplayType::kBlock,
                 .text_override =
                     profile->IsEnterpriseIsolatedModeProfile()
                         ? std::make_optional(chrome::GetCleanText(
                               l10n_util::GetStringUTF16(
                                   IDS_NEW_ISOLATED_WINDOW),
                               chrome::CleanTextOptions::kEllipses))
                         : std::nullopt});
          } else {
            section.AddAction(
                kActionNewIncognitoWindow,
                {.display_type = DisplayType::kBlock,
                 .text_override =
                     profile->IsIncognitoProfile()
                         ? std::make_optional(chrome::GetCleanText(
                               l10n_util::GetStringUTF16(
                                   IDS_NEW_INCOGNITO_WINDOW),
                               chrome::CleanTextOptions::kEllipses))
                         : std::nullopt,
                 .element_id = AppMenuModel::kIncognitoMenuItem});
          }
        }
      });
}

void ActionAppMenuManager::AddYourChromeActions(actions::ActionItem* root) {
  AppMenuBuilder(root, browser_window_interface_, highlighted_menu_identifier_,
                 kColorAppMenuYourChromeBackground,
                 kColorAppMenuYourChromeForeground)
      .AddSection(DisplayType::kSection, [this](AppMenuBuilder& section) {
        Profile* profile = browser_window_interface_->GetProfile();

#if !BUILDFLAG(IS_CHROMEOS)
        std::u16string profile_name = GetProfileName(profile);
        std::optional<std::u16string> chip_text;
        if (!profile->IsOffTheRecord() && !profile->IsGuestSession() &&
            !profile->IsEnterpriseIsolatedModeProfile() &&
            profile->GetPrefs()->GetBoolean(prefs::kSigninAllowed)) {
          chip_text = GetSigninStatusChipString(profile);
        }
        section.AddSubmenu(
            kActionProfileSubmenu,
            [this, profile](AppMenuBuilder& sub) {
              sub.AddDynamicSection([this](actions::BaseAction* parent) {
                   profile_menu_->BuildSyncSection(parent);
                 })
                  .AddAction(kActionManageGoogleAccount)
                  .AddAction(kActionCustomizeChrome)
                  .AddAction(
                      kActionCloseProfile,
                      {.text_override = l10n_util::GetPluralStringFUTF16(
                           IDS_CLOSE_PROFILE, CountBrowsersFor(profile))})
                  .AddDynamicSection([this](actions::BaseAction* parent) {
                    profile_menu_->BuildOtherProfiles(parent);
                  })
                  .AddAction(kActionAddNewProfile);
              if (!g_browser_process || !g_browser_process->profile_manager() ||
                  profiles::IsGuestModeEnabled(*profile)) {
                sub.AddAction(
                    kActionOpenGuestProfile,
                    {.element_id = AppMenuModel::kProfileOpenGuestItem});
              }
              sub.AddAction(kActionManageChromeProfiles);
            },
            {.text_override = profile_name.empty()
                                  ? std::nullopt
                                  : std::make_optional(std::move(profile_name)),
             .icon_override = profile_menu_->GetProfileAvatarIcon(),
             .chip_text = std::move(chip_text),
             .item_height = AppMenuActionItem::ItemHeight::kExtraLarge,
             .element_id = AppMenuModel::kProfileMenuItem});
        section.AddDivider(ui::MenuSeparatorType::MENU_ITEM_SEPARATOR);
#endif

        if (!profile->IsGuestSession()) {
          section.AddSubmenu(
              kActionPasswordsAndAutofillSubmenu,
              [](AppMenuBuilder& sub) {
                sub.AddAction(
                       kActionShowPasswordManager,
                       {.element_id = AppMenuModel::kPasswordManagerMenuItem})
                    .AddAction(kActionShowPaymentMethods)
                    .AddAction(
                        kActionShowContactInfo,
                        {.element_id = AppMenuModel::kContactInfoMenuItem})
                    .AddAction(
                        kActionShowIdentityDocs,
                        {.element_id = AppMenuModel::kIdentityDocsMenuItem})
                    .AddAction(kActionShowTravel,
                               {.element_id = AppMenuModel::kTravelMenuItem});
                if (base::FeatureList::IsEnabled(
                        autofill::features::
                            kAutofillEnableOffersAndLoyaltyCardsSettings)) {
                  sub.AddAction(
                      kActionShowOffersAndLoyaltyCards,
                      {.element_id =
                           AppMenuModel::kOffersAndLoyaltyCardsMenuItem});
                }
              },
              {.element_id = AppMenuModel::kPasswordAndAutofillMenuItem});
        }

        if (!profile->IsOffTheRecord()) {
          section.AddDynamicSubmenu(
              kActionRecentTabsSubmenu,
              base::BindRepeating(
                  &RecentTabsDynamicMenu::BuildRecentTabsActions,
                  recent_tabs_menu_->GetWeakPtr()),
              /*build_submenu=*/std::nullopt,
              {.element_id = AppMenuModel::kHistoryMenuItem});

          // Omit the entry when ineligible so it is hidden rather than shown
          // empty/disabled.
          if (remote_tabs_menu_util::ShouldShowOtherDeviceTabsMenuItem(
                  profile)) {
            section.AddDynamicSubmenu(
                kActionOtherDeviceTabsSubmenu,
                base::BindRepeating(
                    &RecentTabsDynamicMenu::BuildOtherDeviceTabsActions,
                    recent_tabs_menu_->GetWeakPtr()),
                /*build_submenu=*/std::nullopt,
                {.new_badge_feature = &syncer::kCrossDeviceTabsInAppMenu,
                 .element_id = AppMenuModel::kOtherDeviceTabsMenuItem,
                 .is_submenu = true});
          }
        }

        section.AddAction(kActionShowDownloadsPage,
                          {.element_id = AppMenuModel::kDownloadsMenuItem});

        if (!profile->IsGuestSession()) {
          section.AddDynamicSubmenu(
              kActionBookmarksSubmenu,
              base::BindRepeating(&BookmarksDynamicMenu::BuildBookmarksActions,
                                  bookmarks_menu_->GetWeakPtr()),
              [this](AppMenuBuilder& sub_builder) {
                sub_builder
                    .AddAction(kActionBookmarkThisTab,
                               {.text_override = l10n_util::GetStringUTF16(
                                    IDS_BOOKMARK_THIS_TAB)})
                    .AddAction(kActionBookmarkAllTabs,
                               {.text_override = l10n_util::GetStringUTF16(
                                    IDS_BOOKMARK_ALL_TABS)})
                    .AddDivider();

                Profile* profile = browser_window_interface_->GetProfile();
                if (base::FeatureList::IsEnabled(
                        ntp_features::kNtpSimplificationBookmarkBar)) {
                  sub_builder.AddSubmenu(
                      kActionBookmarkBarSubmenu,
                      [](AppMenuBuilder& bar_sub) {
                        bar_sub
                            .AddAction(kActionBookmarkBarSubmenuAlwaysHide,
                                       {.is_checkable = true})
                            .AddAction(kActionBookmarkBarSubmenuAlwaysShow,
                                       {.is_checkable = true})
                            .AddAction(kActionBookmarkBarSubmenuOnlyOnNtp,
                                       {.is_checkable = true});
                      },
                      {.element_id =
                           BookmarkSubMenuModel::kShowBookmarkBarMenuItem});
                } else {
                  const int bookmark_bar_string_id =
                      profile->GetPrefs()->GetBoolean(
                          bookmarks::prefs::kShowBookmarkBar)
                          ? IDS_HIDE_BOOKMARK_BAR
                          : IDS_SHOW_BOOKMARK_BAR;
                  sub_builder.AddAction(
                      kActionShowBookmarkBar,
                      {.text_override =
                           l10n_util::GetStringUTF16(bookmark_bar_string_id),
                       .element_id =
                           BookmarkSubMenuModel::kShowBookmarkBarMenuItem});
                }

                sub_builder.AddAction(
                    kActionSidePanelShowBookmarks,
                    {.text_override = l10n_util::GetStringUTF16(
                         IDS_SHOW_BOOKMARK_SIDE_PANEL),
                     .element_id =
                         BookmarkSubMenuModel::kShowBookmarkSidePanelItem});

                const int bookmark_manager_string_id =
                    features::IsMenuSimplificationEnabled()
                        ? IDS_BOOKMARK_MANAGER_V2
                        : IDS_BOOKMARK_MANAGER;
                sub_builder.AddAction(
                    kActionShowBookmarkManager,
                    {.text_override = l10n_util::GetStringUTF16(
                         bookmark_manager_string_id)});

#if !BUILDFLAG(IS_CHROMEOS)
                sub_builder.AddAction(kActionImportSettings);
#endif

                sub_builder.AddDivider();

                sub_builder.AddSubmenu(
                    kActionReadingListSubmenu,
                    [](AppMenuBuilder& reading_list_sub) {
                      reading_list_sub.AddAction(kActionReadingListMenuAddTab)
                          .AddAction(
                              kActionSidePanelShowReadingList,
                              {.text_override = l10n_util::GetStringUTF16(
                                   IDS_READING_LIST_MENU_SHOW_UI),
                               .element_id = ReadingListSubMenuModel::
                                   kReadingListMenuShowUI});
                    },
                    {.element_id = BookmarkSubMenuModel::kReadingListMenuItem});
              },
              {.element_id = AppMenuModel::kBookmarksMenuItem});
        }

        if (profile->IsRegularProfile()) {
          section.AddDynamicSubmenu(
              kActionSavedTabGroupsSubmenu,
              base::BindRepeating(&TabGroupDynamicMenu::BuildTabGroupsAction,
                                  tab_groups_menu_->GetWeakPtr()),
              [](AppMenuBuilder& sub) {
                sub.AddAction(
                    kActionCreateNewTabGroup,
                    {.element_id =
                         tab_groups::STGEverythingMenu::kCreateNewTabGroup});
              },
              {.element_id = AppMenuModel::kTabGroupsMenuItem});
        }

        section.AddSubmenu(
            kActionSkillsAndExtensionsSubmenu,
            [](AppMenuBuilder& sub) {
              sub.AddAction(
                     kActionExtensionsSubmenuManageExtensions,
                     {.element_id =
                          ExtensionsMenuModel::kManageExtensionsMenuItem})
                  .AddAction(
                      kActionManageSkills,
                      {.element_id =
                           SkillsAndExtensionsMenuModel::kManageSkillsMenuItem})
                  .AddDivider()
                  .AddAction(
                      kActionExtensionsSubmenuVisitChromeWebStore,
                      {.element_id =
                           ExtensionsMenuModel::kVisitChromeWebStoreMenuItem});
            },
            {.new_badge_feature = &features::kSkillsAndExtensionsAppMenu,
             .element_id = AppMenuModel::kSkillsAndExtensionsMenuItem});

#if BUILDFLAG(ENABLE_EXTENSIONS)
        if (ArePromotionsEnabled() &&
            base::FeatureList::IsEnabled(
                features::kExtensionsCollapseMainMenu) &&
            !extensions::ui_util::HasManageableExtensions(profile)) {
          section.AddAction(
              kActionFindExtensions,
              {.element_id =
                   ExtensionsMenuModel::kVisitChromeWebStoreMenuItem});
        } else {
          section.AddSubmenu(
              kActionExtensionsSubmenu,
              [](AppMenuBuilder& sub) {
                sub.AddAction(
                       kActionExtensionsSubmenuManageExtensions,
                       {.element_id =
                            ExtensionsMenuModel::kManageExtensionsMenuItem})
                    .AddAction(kActionExtensionsSubmenuVisitChromeWebStore,
                               {.element_id = ExtensionsMenuModel::
                                    kVisitChromeWebStoreMenuItem});
              },
              {.element_id = AppMenuModel::kExtensionsMenuItem});
        }
#endif

        section.AddAction(
            kActionClearBrowsingData,
            {.text_override =
                 l10n_util::GetStringUTF16(IDS_CLEAR_BROWSING_DATA),
             .element_id = AppMenuModel::kClearBrowsingDataMenuItem});
      });
}

void ActionAppMenuManager::AddToolsAndActionsActions(
    actions::ActionItem* root) {
  AppMenuBuilder(root, browser_window_interface_, highlighted_menu_identifier_,
                 kColorAppMenuToolsAndActionsBackground,
                 kColorAppMenuToolsAndActionsForeground)
      .AddSection(DisplayType::kSection, [this](AppMenuBuilder& section) {
        section.AddHeader(IDS_APP_MENU_TOOLS_AND_ACTIONS_HEADER)
            .AddSubmenu(
                kActionZoomSubmenu,
                [](AppMenuBuilder& sub) {
                  sub.AddAction(kActionZoomMinus)
                      .AddAction(kActionZoomNormal,
                                 {.display_type = DisplayType::kLabel})
                      .AddAction(kActionZoomPlus)
                      .AddAction(kActionFullscreen);
                },
                {.display_type = DisplayType::kCustom,
                 .item_height = AppMenuActionItem::ItemHeight::kLarge})
            .AddDivider(ui::MenuSeparatorType::SPACING_SEPARATOR)
            .AddAction(kActionPrint,
                       {.text_override = l10n_util::GetStringUTF16(IDS_PRINT)});

        Profile* profile = browser_window_interface_->GetProfile();

        if (glic::GlicEnabling::IsEnabledForProfile(profile)) {
          section.AddAction(
              kActionOpenGlic,
              {.new_badge_feature = &features::kGlicAppMenuNewBadge});
        }

        if (ttc::TtcKeyedService* service = ttc::TtcKeyedService::Get(profile);
            service && service->IsEnabled()) {
          section.AddAction(kActionShowTtcMenu);
        }

        if (auto* controller = lens::LensOverlayEntryPointController::From(
                browser_window_interface_);
            controller && controller->IsEnabled()) {
          const bool show_ask_google =
              contextual_tasks::ShouldShowAskGoogleContextMenu(profile);
          const bool use_submenu =
              contextual_tasks::ShouldUseContextualTasksContextMenuSubmenu(
                  profile);
          auto add_items = [show_ask_google](AppMenuBuilder& target) {
            if (show_ask_google) {
              target.AddAction(
                  kActionAskGoogleAboutThisPageFromAppMenu,
                  {.new_badge_feature =
                       &contextual_tasks::kContextualTasksUpdatedEntryPoints,
                   .element_id = AppMenuModel::kAskGoogleAboutThisPageItem});
            }
            target.AddAction(
                kActionShowLensOverlayFromAppMenu,
                {.new_badge_feature = &lens::features::kLensOverlay,
                 .element_id = AppMenuModel::kShowLensOverlay});
          };
          if (use_submenu) {
            section.AddSubmenu(
                kActionContextualTasksSubmenu, add_items,
                {.element_id = AppMenuModel::kContextualTasksSubmenuItem});
          } else {
            add_items(section);
          }
        }

        section.AddAction(kActionShowTranslate);

        const bool chro_menu_search_enabled =
            base::FeatureList::IsEnabled(features::kChroMenuSearch);
        if (!chro_menu_search_enabled) {
          section.AddSubmenu(
              kActionFindAndEditSubmenu,
              [](AppMenuBuilder& sub) {
                sub.AddAction(kActionFind)
                    .AddDivider()
                    .AddAction(actions::kActionCut,
                               {.element_id = AppMenuModel::kCutMenuItem})
                    .AddAction(actions::kActionCopy,
                               {.element_id = AppMenuModel::kCopyMenuItem})
                    .AddAction(actions::kActionPaste,
                               {.element_id = AppMenuModel::kPasteMenuItem});
              },
              {.element_id = AppMenuModel::kFindAndEditMenuItem});
        }

        const int save_and_share_string_id =
            media_router::MediaRouterEnabled(profile)
                ? IDS_CAST_SAVE_AND_SHARE_MENU
                : IDS_SAVE_AND_SHARE_MENU;

        section.AddSubmenu(
            kActionSaveAndShareSubmenu,
            [this](AppMenuBuilder& sub) {
              Profile* profile = browser_window_interface_->GetProfile();
              if (media_router::MediaRouterEnabled(profile)) {
                sub.AddHeader(IDS_SAVE_AND_SHARE_MENU_CAST,
                              AppMenuModel::kCastTitleItem)
                    .AddAction(kActionRouteMedia,
                               {.text_override = l10n_util::GetStringUTF16(
                                    IDS_MEDIA_ROUTER_MENU_ITEM_TITLE)})
                    .AddDivider();
              }

              sub.AddHeader(IDS_SAVE_AND_SHARE_MENU_SAVE)
                  .AddAction(kActionSavePage,
                             {.text_override =
                                  l10n_util::GetStringUTF16(IDS_SAVE_PAGE)})
                  .AddDivider();

              if (std::u16string install_item = web_app::GetInstallPWALabel(
                      browser_window_interface_.get());
                  !install_item.empty()) {
                sub.AddAction(kActionInstallPwa,
                              {.text_override = install_item,
                               .icon_override = web_app::GetInstallPWAIcon(
                                   browser_window_interface_.get()),
                               .element_id = AppMenuModel::kInstallAppItem});
              } else if (std::u16string open_item = web_app::GetOpenPWALabel(
                             browser_window_interface_.get());
                         !open_item.empty()) {
                sub.AddAction(kActionOpenInPwaWindow,
                              {.text_override = open_item,
                               .icon_override = ui::ImageModel::FromVectorIcon(
                                   features::IsRoundedIconsEnabled()
                                       ? kDesktopWindowsIcon
                                       : kDesktopWindowsChromeRefreshOldIcon,
                                   ui::kColorMenuIcon,
                                   ui::SimpleMenuModel::kDefaultIconSize)});
              }

              sub.AddAction(kActionCreateShortcut,
                            {.text_override = l10n_util::GetStringUTF16(
                                 IDS_ADD_TO_OS_LAUNCH_SURFACE),
                             .element_id = AppMenuModel::kCreateShortcutItem});

              if (!sharing_hub::SharingIsDisabledByPolicy(profile)) {
                sub.AddDivider();
                sub.AddHeader(IDS_SAVE_AND_SHARE_MENU_SHARE);
                sub.AddAction(kActionCopyUrl);

                if (send_tab_to_self_menu_->ShouldShowSubmenu()) {
                  sub.AddDynamicSubmenu(
                      kActionSendTabToSelf,
                      base::BindRepeating(
                          &SendTabToSelfDynamicMenu::BuildSendTabToSelfActions,
                          send_tab_to_self_menu_->GetWeakPtr()),
                      /*build_submenu=*/std::nullopt,
                      {.new_badge_feature =
                           &send_tab_to_self::
                               kSendTabToSelfEnhancedDesktopUIv2});
                } else {
                  sub.AddAction(kActionSendTabToSelf);
                }

                sub.AddAction(kActionQrCodeGenerator);
              }
            },
            {.text_override =
                 l10n_util::GetStringUTF16(save_and_share_string_id),
             .element_id = AppMenuModel::kSaveAndShareMenuItem});

#if BUILDFLAG(IS_CHROMEOS)
        if (display::Screen::Get()->InTabletMode()) {
          section.AddAction(
              kActionToggleRequestTabletSite,
              {.text_override =
                   l10n_util::GetStringUTF16(IDS_TOGGLE_REQUEST_TABLET_SITE),
               .icon_override = ui::ImageModel::FromVectorIcon(
                   IsRequestingTabletSite(browser_window_interface_.get())
                       ? (features::IsRoundedIconsEnabled()
                              ? kMobileCheckIcon
                              : kRequestMobileSiteCheckedOldIcon)
                       : (features::IsRoundedIconsEnabled()
                              ? kMobileIcon
                              : kRequestMobileSiteUncheckedOldIcon),
                   ui::kColorMenuIcon, ui::SimpleMenuModel::kDefaultIconSize)});
        }
#endif

        section.AddSubmenu(
            kActionDeveloperSubmenu,
            [this, chro_menu_search_enabled](AppMenuBuilder& sub) {
              if (chro_menu_search_enabled) {
                sub.AddAction(kActionFind)
                    .AddDivider()
                    .AddAction(actions::kActionCut,
                               {.element_id = AppMenuModel::kCutMenuItem})
                    .AddAction(actions::kActionCopy,
                               {.element_id = AppMenuModel::kCopyMenuItem})
                    .AddAction(actions::kActionPaste,
                               {.element_id = AppMenuModel::kPasteMenuItem})
                    .AddDivider()
                    .AddHeader(IDS_APP_MENU_MORE_TOOLS_HEADER);
              }
#if BUILDFLAG(IS_CHROMEOS)
              const bool is_tablet_mode =
                  display::Screen::Get()->InTabletMode();
#else
              const bool is_tablet_mode = false;
#endif
              if (!is_tablet_mode) {
                sub.AddAction(kActionTabSearch,
                              {.icon_override = ui::ImageModel::FromVectorIcon(
                                   features::IsRoundedIconsEnabled()
                                       ? kManageSearchIcon
                                       : kTabSearchTabStripOldIcon)});
              }

              sub.AddAction(kActionNameWindow,
                            {.text_override =
                                 l10n_util::GetStringUTF16(IDS_NAME_WINDOW)});

              if (auto* controller =
                      tabs::VerticalTabStripStateController::From(
                          browser_window_interface_.get())) {
                if (controller->ShouldDisplayVerticalTabs()) {
                  sub.AddAction(
                      kActionToggleVerticalTabs,
                      {.text_override = l10n_util::GetStringUTF16(
                           IDS_SWITCH_TO_HORIZONTAL_TAB),
                       .icon_override = ui::ImageModel::FromVectorIcon(
                           features::IsRoundedIconsEnabled() ? kToolbarIcon
                                                             : kToolbarOldIcon,
                           ui::kColorMenuIcon,
                           ui::SimpleMenuModel::kDefaultIconSize)});
                } else {
                  sub.AddAction(
                      kActionToggleVerticalTabs,
                      {.text_override = l10n_util::GetStringUTF16(
                           IDS_SWITCH_TO_VERTICAL_TAB),
                       .icon_override = ui::ImageModel::FromVectorIcon(
                           base::i18n::IsRTL()
                               ? (features::IsRoundedIconsEnabled()
                                      ? kDockToLeftIcon
                                      : kDockToRightOldIcon)
                               : (features::IsRoundedIconsEnabled()
                                      ? kDockToRightIcon
                                      : kDockToLeftOldIcon),
                           ui::kColorMenuIcon,
                           ui::SimpleMenuModel::kDefaultIconSize)});
                }
              }

              Profile* profile = browser_window_interface_->GetProfile();
              if (CustomizeChromePageHandler::IsSupported(
                      NtpCustomBackgroundServiceFactory::GetForProfile(profile),
                      profile)) {
                sub.AddAction(kActionSidePanelShowCustomizeChrome);
              }

              sub.AddDivider()
                  .AddAction(
                      kActionShowReadingModeSidePanel,
                      {.element_id = ToolsMenuModel::kReadingModeMenuItem})
                  .AddDivider()
                  .AddAction(
                      kActionPerformance,
                      {.element_id = ToolsMenuModel::kPerformanceMenuItem})
                  .AddAction(kActionTaskManagerAppMenu);

#if BUILDFLAG(IS_CHROMEOS)
              sub.AddAction(kActionTakeScreenshot);
#endif

              sub.AddDivider().AddAction(kActionDevTools);

              if (base::debug::IsProfilingSupported()) {
                sub.AddDivider().AddAction(kActionProfilingEnabled,
                                           {.is_checkable = true});
              }

              if (IsChromeLabsEnabled()) {
                UpdateChromeLabsNewBadgePrefs(profile);
                if (ShouldShowChromeLabsUI(profile) &&
                    profile->GetPrefs()->GetBoolean(
                        chrome_labs_prefs::
                            kBrowserLabsEnabledEnterprisePolicy)) {
                  sub.AddDivider().AddAction(
                      kActionShowChromeLabs,
                      {.element_id = ToolsMenuModel::kChromeLabsMenuItem});
                }
              }
            },
            {.text_override =
                 chro_menu_search_enabled
                     ? std::make_optional(l10n_util::GetStringUTF16(
                           IDS_FIND_EDIT_AND_MORE_TOOLS_MENU))
                     : std::nullopt,
             .element_id = AppMenuModel::kMoreToolsMenuItem});
      });
}

void ActionAppMenuManager::AddFooterActions(actions::ActionItem* root) {
  AppMenuBuilder(root, browser_window_interface_, highlighted_menu_identifier_)
      .AddSection(DisplayType::kFooter, [browser_window_interface =
                                             browser_window_interface_.get()](
                                            AppMenuBuilder& section) {

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
        section.AddSubmenu(
            kActionHelpSubmenu,
            [browser_window_interface](AppMenuBuilder& sub) {
              sub.AddAction(kActionAbout);

              if (whats_new::IsEnabled()) {
                sub.AddAction(kActionChromeWhatsNew);
              }

              sub.AddAction(kActionChromeEnterpriseReleaseNotes);

#if BUILDFLAG(IS_CHROMEOS) && defined(OFFICIAL_BUILD)
              sub.AddAction(
                  kActionHelpPageViaMenu,
                  {.text_override = l10n_util::GetStringUTF16(IDS_GET_HELP)});
#else
              sub.AddAction(kActionHelpPageViaMenu);
#endif

              Profile* profile = browser_window_interface->GetProfile();
              if (chrome::CanShowFeedback(profile)) {
                sub.AddAction(
                    kActionFeedback,
                    {.text_override = l10n_util::GetStringUTF16(IDS_FEEDBACK)});

                if (feedback::ReportUnsafeSiteDialog::IsEnabled(*profile)) {
                  sub.AddAction(
                      kActionReportUnsafeSite,
                      {.text_override =
                           l10n_util::GetStringUTF16(IDS_REPORT_UNSAFE_SITE),
                       .element_id = HelpMenuModel::kReportUnsafeSiteMenuItem});
                }
              }
            },
            {.element_id = AppMenuModel::kHelpMenuItem});
#else
        section.AddAction(kActionAbout);
#endif

        if (browser_defaults::kShowExitMenuItem) {
          section.AddAction(kActionExit);
        }
        section.AddAction(kActionOptions);

#if !BUILDFLAG(IS_CHROMEOS)
        Profile* profile = browser_window_interface->GetProfile();
        if (ShouldDisplayManagedUi(profile)) {
          section.AddAction(
              kActionShowManagementPage,
              {.display_type = DisplayType::kRow,
               .text_override = GetManagedUiMenuItemLabel(profile),
               .icon_override =
                   ui::ImageModel::FromVectorIcon(GetManagedUiIcon(profile))});
        }
#endif  // !BUILDFLAG(IS_CHROMEOS)
      });
}

void ActionAppMenuManager::AddWebAppActions(actions::ActionItem* root) {
  auto* const app_browser_controller =
      web_app::AppBrowserController::From(browser_window_interface_);
  CHECK(app_browser_controller);

  web_app::WebAppBrowserController* app_controller =
      app_browser_controller->AsWebAppBrowserController();
  if (app_controller && (app_controller->HasPendingUpdate() ||
                         app_controller->HasPendingMigration())) {
    gfx::ImageSkia icon = app_controller->GetAppMenuIcon();
    ui::ImageModel update_icon;
    if (!icon.isNull()) {
      update_icon = ui::ImageModel::FromImageSkia(icon);
    }
    if (update_icon.IsEmpty()) {
      update_icon = ui::ImageModel::FromVectorIcon(
          features::IsRoundedIconsEnabled()
              ? kRocketLaunchIcon
              : kBrowserToolsUpdateChromeRefreshOldIcon,
          ui::kColorMenuIconOnEmphasizedBackground);
    }
    AppMenuBuilder(root, browser_window_interface_,
                   highlighted_menu_identifier_,
                   ui::kColorAppMenuUpgradeRowBackground)
        .AddSection(
            DisplayType::kSection, [&update_icon](AppMenuBuilder& section) {
              section.AddAction(
                  kActionWebAppUpgradeDialog,
                  {.display_type = DisplayType::kNotification,
                   .icon_override = std::move(update_icon),
                   .item_height = AppMenuActionItem::ItemHeight::kMedium});
            });
  }

  AppMenuBuilder builder(root, browser_window_interface_,
                         highlighted_menu_identifier_);

  content::WebContents* web_contents =
      browser_window_interface_->GetTabStripModel()
          ? browser_window_interface_->GetTabStripModel()
                ->GetActiveWebContents()
          : nullptr;
  const bool is_isolated_web_app =
      web_app::AppBrowserController::IsIsolatedWebApp(
          browser_window_interface_);

  std::optional<std::u16string> app_info_minor_text;
  if (web_contents) {
    app_info_minor_text = is_isolated_web_app
                              ? app_browser_controller->GetAppShortName()
                              : web_app::AppBrowserController::FormatUrlOrigin(
                                    web_contents->GetVisibleURL());
  }

  builder.AddSection(
      DisplayType::kSection, [&app_info_minor_text](AppMenuBuilder& section) {
        section
            .AddAction(kActionWebAppMenuAppInfo,
                       {.item_height = AppMenuActionItem::ItemHeight::kLarge,
                        .minor_text = std::move(app_info_minor_text),
                        .element_id = WebAppMenuModel::kAppInfoMenuItem})
            .AddDivider(ui::MenuSeparatorType::SPACING_SEPARATOR);
      });

  AppMenuBuilder(root, browser_window_interface_, highlighted_menu_identifier_,
                 kColorAppMenuToolsAndActionsBackground,
                 kColorAppMenuToolsAndActionsForeground)
      .AddSection(DisplayType::kSection, [this, app_browser_controller,
                                          is_isolated_web_app](
                                             AppMenuBuilder& section) {
        section.AddAction(kActionCopyUrl);

        if (ShouldAllowOpenInChrome(browser_window_interface_)) {
          section.AddAction(kActionOpenInChrome);
        }

        if (app_browser_controller->has_tab_strip() &&
            !app_browser_controller->ShouldHideNewTabButton()) {
          section.AddAction(
              kActionNewTab,
              {.icon_override = ui::ImageModel::FromVectorIcon(
                   features::IsRoundedIconsEnabled() ? kTabIcon
                                                     : kNewTabRefreshOldIcon)});
        }

#if BUILDFLAG(IS_CHROMEOS)
        views::Widget* widget =
            browser_window_interface_->GetWindow()
                ? views::Widget::GetWidgetForNativeWindow(
                      browser_window_interface_->GetWindow()->GetNativeWindow())
                : nullptr;
        if (widget &&
            chromeos::MoveToDesksMenuDelegate::ShouldShowMoveToDesksMenu()) {
          chromeos::MoveToDesksMenuDelegate delegate(widget);
          section.AddSubmenu(kActionMoveToDesksSubmenu, [&delegate,
                                                         widget](AppMenuBuilder&
                                                                     sub) {
            if (delegate.IsCommandIdEnabled(chromeos::MoveToDesksMenuModel::
                                                TOGGLE_ASSIGN_TO_ALL_DESKS)) {
              auto item =
                  actions::ActionItem::Builder(
                      base::BindRepeating(
                          [](views::Widget* w, actions::ActionItem*,
                             actions::ActionInvocationContext) {
                            chromeos::MoveToDesksMenuDelegate(w).ExecuteCommand(
                                chromeos::MoveToDesksMenuModel::
                                    TOGGLE_ASSIGN_TO_ALL_DESKS,
                                0);
                          },
                          widget))
                      .SetText(
                          l10n_util::GetStringUTF16(IDS_ASSIGN_TO_ALL_DESKS))
                      .SetChecked(delegate.IsCommandIdChecked(
                          chromeos::MoveToDesksMenuModel::
                              TOGGLE_ASSIGN_TO_ALL_DESKS))
                      .Build();
              item->SetProperty(AppMenuActionItem::kIsCheckableKey, true);
              sub.AddActionItem(std::move(item));
              sub.AddDivider();
            }

            constexpr int kMaxNumberOfDesks =
                chromeos::MoveToDesksMenuModel::MOVE_TO_DESK_16 -
                chromeos::MoveToDesksMenuModel::MOVE_TO_DESK_1 + 1;
            for (int i = 0; i < kMaxNumberOfDesks; ++i) {
              int command_id =
                  chromeos::MoveToDesksMenuModel::MOVE_TO_DESK_1 + i;
              if (!delegate.IsCommandIdVisible(command_id)) {
                continue;
              }
              auto item =
                  actions::ActionItem::Builder(
                      base::BindRepeating(
                          [](views::Widget* w, int cid, actions::ActionItem*,
                             actions::ActionInvocationContext) {
                            chromeos::MoveToDesksMenuDelegate(w).ExecuteCommand(
                                cid, 0);
                          },
                          widget, command_id))
                      .SetText(delegate.GetLabelForCommandId(command_id))
                      .SetChecked(delegate.IsCommandIdChecked(command_id))
                      .SetEnabled(delegate.IsCommandIdEnabled(command_id))
                      .Build();
              item->SetProperty(AppMenuActionItem::kIsCheckableKey, true);
              sub.AddActionItem(std::move(item));
            }
          });
        }
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENABLE_EXTENSIONS)
        ExtensionsContainer* extensions_container =
            ExtensionsContainer::From(*browser_window_interface_);
        if (base::FeatureList::IsEnabled(
                features::kDesktopPWAsElidedExtensionsMenu) &&
            extensions_container && extensions_container->HasAnyExtensions() &&
            !is_isolated_web_app) {
          section.AddAction(kActionWebAppShowExtensions);
        }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

        section.AddDivider(ui::MenuSeparatorType::SPACING_SEPARATOR)
            .AddSubmenu(
                kActionZoomSubmenu,
                [](AppMenuBuilder& sub) {
                  sub.AddAction(kActionZoomMinus)
                      .AddAction(kActionZoomNormal,
                                 {.display_type = DisplayType::kLabel})
                      .AddAction(kActionZoomPlus)
                      .AddAction(kActionFullscreen);
                },
                {.display_type = DisplayType::kCustom,
                 .item_height = AppMenuActionItem::ItemHeight::kLarge})
            .AddDivider(ui::MenuSeparatorType::SPACING_SEPARATOR)
            .AddAction(kActionPrint,
                       {.text_override = l10n_util::GetStringUTF16(IDS_PRINT)})
            .AddSubmenu(
                kActionFindAndEditSubmenu,
                [](AppMenuBuilder& sub) {
                  sub.AddAction(kActionFind)
                      .AddDivider()
                      .AddAction(actions::kActionCut,
                                 {.element_id = AppMenuModel::kCutMenuItem})
                      .AddAction(actions::kActionCopy)
                      .AddAction(actions::kActionPaste,
                                 {.element_id = AppMenuModel::kPasteMenuItem});
                },
                {.element_id = AppMenuModel::kFindAndEditMenuItem});

        if (media_router::MediaRouterEnabled(
                browser_window_interface_->GetProfile())) {
          section.AddAction(kActionRouteMedia);
        }
      });

#if !BUILDFLAG(IS_CHROMEOS)
  if (app_browser_controller->IsInstalled()) {
    builder.AddSection(DisplayType::kFooter, [&app_browser_controller](
                                                 AppMenuBuilder& section) {
      section.AddAction(kActionUninstallWebApp,
                        {.text_override = l10n_util::GetStringFUTF16(
                             IDS_UNINSTALL_FROM_OS_LAUNCH_SURFACE,
                             ui::EscapeMenuLabelAmpersands(
                                 app_browser_controller->GetAppShortName()))});
    });
  }
#endif  // !BUILDFLAG(IS_CHROMEOS)
}
