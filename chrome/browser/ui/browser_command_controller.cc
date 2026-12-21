// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/browser_command_controller.h"

#include <algorithm>
#include <string>
#include <string_view>

#include "base/check_deref.h"
#include "base/debug/profiler.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/i18n/number_formatting.h"
#include "base/time/time.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/actor/ui/actor_overlay_web_view.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/defaults.h"
#include "chrome/browser/enterprise/isolated_mode/isolated_mode_settings_service_factory.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/service/glic_instance_coordinator.h"
#include "chrome/browser/prefs/incognito_mode_prefs.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/sharing_hub/sharing_hub_features.h"
#include "chrome/browser/skills/skills_service_factory.h"
#include "chrome/browser/translate/chrome_translate_client.h"
#include "chrome/browser/ttc/core/states.h"
#include "chrome/browser/ttc/core/ttc_keyed_service.h"
#include "chrome/browser/ui/accelerator_table.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/actions/chrome_action_properties.h"
#include "chrome/browser/ui/actions/command_action_updater.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/customize_chrome/side_panel_controller.h"
#include "chrome/browser/ui/fullscreen/browser_window_fullscreen_controller.h"
#include "chrome/browser/ui/profiles/profile_view_utils.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/organizer/organizer_panel_controller.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toolbar/chrome_labs/chrome_labs_utils.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/side_panel/tabs_from_other_devices/tabs_from_other_devices_side_panel_coordinator.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/browser/ui/web_applications/web_app_dialog_utils.h"
#include "chrome/browser/ui/web_applications/web_app_tabbed_utils.h"
#include "chrome/browser/ui/webui/side_panel/customize_chrome/customize_chrome_section.h"
#include "chrome/browser/ui/window_feature_controller/window_feature_controller.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/content_restriction.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/generated_resources.h"
#include "components/bookmarks/browser/bookmark_model_load_waiter.h"
#include "components/bookmarks/common/bookmark_bar_visibility_state.h"
#include "components/bookmarks/common/bookmark_pref_names.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/skills/features.h"
#include "components/subscription_eligibility/ai_subscription_tier_names.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_interface.h"
#include "components/translate/core/browser/translate_manager.h"
#include "components/zoom/zoom_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/profiling.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_registry_observer.h"
#include "extensions/buildflags/buildflags.h"
#include "printing/buildflags/buildflags.h"
#include "ui/actions/actions.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/ui_base_features.h"
#include "ui/events/keycodes/keyboard_codes.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/boca/on_task/on_task_locked_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"
#include "chrome/browser/glic/selection/selection_overlay_controller.h"
#include "chrome/browser/glic/selection/selection_toolbar_controller.h"
#include "chrome/browser/lens/region_search/lens_region_search_controller.h"
#include "chrome/browser/platform_util.h"
#include "chrome/browser/ui/chromeos/locked_state/locked_state_controller.h"
#include "chrome/browser/ui/lens/lens_overlay_entry_point_controller.h"
#include "chrome/browser/ui/lens/lens_search_controller.h"
#include "components/lens/lens_overlay_dismissal_source.h"
#include "components/session_manager/core/session_manager.h"
#include "ui/views/widget/widget.h"
#endif

#if BUILDFLAG(IS_LINUX)
#include "ui/base/ime/text_edit_commands.h"
#include "ui/base/ime/text_input_flags.h"
#include "ui/linux/linux_ui.h"
#endif

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
#include "chrome/browser/ui/shortcuts/desktop_shortcuts_utils.h"
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)

static_assert(BUILDFLAG(ENABLE_EXTENSIONS));

using Extension = extensions::Extension;
using ExtensionRegistry = extensions::ExtensionRegistry;
using ExtensionRegistryObserver = extensions::ExtensionRegistryObserver;
using UnloadedExtensionReason = extensions::UnloadedExtensionReason;

DEFINE_USER_DATA(chrome::BrowserCommandController);

namespace chrome {

namespace {

bool CanOpenFile(BrowserWindowInterface* browser) {
  if (browser->GetType() == BrowserWindowInterface::Type::TYPE_DEVTOOLS ||
      browser->GetType() == BrowserWindowInterface::Type::TYPE_APP ||
      browser->GetType() == BrowserWindowInterface::Type::TYPE_APP_POPUP) {
    return false;
  }

  PrefService* local_state = g_browser_process->local_state();
  // May be null in unit tests.
  if (local_state) {
    return local_state->GetBoolean(prefs::kAllowFileSelectionDialogs);
  }

  return true;
}

actions::ActionItem* FindAction(actions::ActionId action_id,
                                BrowserWindowInterface* browser) {
  actions::ActionItem* const root_action_item =
      BrowserActions::From(browser)->root_action_item();
  if (!root_action_item) {
    return nullptr;
  }
  return actions::ActionManager::Get().FindAction(action_id, root_action_item);
}

#if BUILDFLAG(IS_CHROMEOS)
bool IsLockedForOnTask(BrowserWindowInterface* browser) {
  if (features::IsUseUnifiedLockedStateControllerEnabled()) {
    auto* controller = chromeos::LockedStateController::From(browser);
    return controller && controller->IsLockedForOnTask();
  }
  return ash::boca::OnTaskLockedController::From(browser)
      ->is_locked_for_on_task();
}
#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace

///////////////////////////////////////////////////////////////////////////////
// BrowserCommandController::ExtensionStateObserver

// Observes for extension state changes and notifies the controller.
class BrowserCommandController::ExtensionStateObserver
    : public ExtensionRegistryObserver {
 public:
  ExtensionStateObserver(BrowserCommandController* controller, Profile* profile)
      : controller_(CHECK_DEREF(controller)) {
    registry_observation_.Observe(ExtensionRegistry::Get(profile));
  }
  ExtensionStateObserver(const ExtensionStateObserver&) = delete;
  ExtensionStateObserver& operator=(const ExtensionStateObserver&) = delete;
  ~ExtensionStateObserver() override = default;

  // ExtensionRegistryObserver:
  void OnExtensionLoaded(content::BrowserContext* browser_context,
                         const Extension* extension) override {
    controller_->ExtensionStateChanged();
  }
  void OnExtensionUnloaded(content::BrowserContext* browser_context,
                           const Extension* extension,
                           UnloadedExtensionReason reason) override {
    controller_->ExtensionStateChanged();
  }

 private:
  raw_ref<BrowserCommandController> controller_;
  base::ScopedObservation<ExtensionRegistry, ExtensionRegistryObserver>
      registry_observation_{this};
};

///////////////////////////////////////////////////////////////////////////////
// BrowserCommandController, public:

// static
BrowserCommandController* BrowserCommandController::From(
    BrowserWindowInterface* browser) {
  return Get(browser->GetUnownedUserDataHost());
}

// static
const BrowserCommandController* BrowserCommandController::From(
    const BrowserWindowInterface* browser) {
  return Get(browser->GetUnownedUserDataHost());
}

// TODO(crbug.com/434734349): Implement dependency injection for this class to
// allow removing the Browser dependency.
BrowserCommandController::BrowserCommandController(BrowserWindowInterface* bwi)
    : browser_(bwi),
      command_updater_(std::make_unique<CommandActionUpdater>(
          BrowserActions::From(bwi)->root_action_item())),
      scoped_unowned_user_data_(bwi->GetUnownedUserDataHost(), *this) {
  browser_->tab_strip_model()->AddObserver(this);
  PrefService* local_state = g_browser_process->local_state();
  if (local_state) {
    local_pref_registrar_.Init(local_state);
    local_pref_registrar_.Add(
        prefs::kAllowFileSelectionDialogs,
        base::BindRepeating(
            &BrowserCommandController::UpdateCommandsForFileSelectionDialogs,
            base::Unretained(this)));
    local_pref_registrar_.Add(
        prefs::kQRCodeGeneratorEnabled,
        base::BindRepeating(
            &BrowserCommandController::UpdateQRCodeGeneratorActionEnabledState,
            base::Unretained(this)));
  }

  profile_pref_registrar_.Init(profile()->GetPrefs());
#if BUILDFLAG(IS_LINUX)
  profile_pref_registrar_.Add(
      prefs::kUseCustomChromeFrame,
      base::BindRepeating(
          &BrowserCommandController::UpdateCommandsForSystemTitleBar,
          base::Unretained(this)));
#endif
#if !BUILDFLAG(IS_CHROMEOS)
  profile_pref_registrar_.Add(
      prefs::kDesktopSharingHubEnabled,
      base::BindRepeating(
          &BrowserCommandController::UpdateActionsForSharingHubPolicy,
          base::Unretained(this)));
#endif  // !BUILDFLAG(IS_CHROMEOS)
  profile_pref_registrar_.Add(
      bookmarks::prefs::kEditBookmarksEnabled,
      base::BindRepeating(
          &BrowserCommandController::UpdateCommandsForBookmarkEditing,
          base::Unretained(this)));
  profile_pref_registrar_.Add(
      bookmarks::prefs::kShowBookmarkBar,
      base::BindRepeating(
          &BrowserCommandController::UpdateCommandsForBookmarkBar,
          base::Unretained(this)));
  profile_pref_registrar_.Add(
      bookmarks::prefs::kBookmarkBarVisibilityState,
      base::BindRepeating(
          &BrowserCommandController::UpdateCommandsForBookmarkBar,
          base::Unretained(this)));
  profile_pref_registrar_.Add(
      policy::policy_prefs::kIncognitoModeAvailability,
      base::BindRepeating(
          &BrowserCommandController::UpdateCommandsForIncognitoAvailability,
          base::Unretained(this)));
#if BUILDFLAG(ENABLE_PRINTING)
  profile_pref_registrar_.Add(
      prefs::kPrintingEnabled,
      base::BindRepeating(&BrowserCommandController::UpdatePrintingState,
                          base::Unretained(this)));
#endif  // BUILDFLAG(ENABLE_PRINTING)
  profile_pref_registrar_.Add(
      policy::policy_prefs::kDownloadRestrictions,
      base::BindRepeating(&BrowserCommandController::UpdateSaveAsState,
                          base::Unretained(this)));
#if !BUILDFLAG(IS_MAC)
  profile_pref_registrar_.Add(
      prefs::kFullscreenAllowed,
      base::BindRepeating(
          &BrowserCommandController::UpdateCommandsForFullscreenMode,
          base::Unretained(this)));
#endif  //! BUILDFLAG(IS_MAC)

  if (glic::GlicEnabling::IsEnabledByGlobalCriteria()) {
    auto* glic_service =
        glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile());
    if (glic_service) {
      glic_enabling_subscription_ = std::make_unique<
          base::CallbackListSubscription>(

          glic_service->enabling().RegisterAllowedChanged(base::BindRepeating(
              &BrowserCommandController::UpdateCommandsForEnableGlicChanged,
              base::Unretained(this))));
    }
  }

  if (glic::GlicEnabling::IsEnabledByGlobalCriteria()) {
    auto* service =
        glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile());
    if (service) {
      glic_active_instance_changed_subscription_ =
          service->instance_coordinator()
              .AddActiveInstanceChangedCallbackAndNotifyImmediately(
                  base::BindRepeating(
                      &BrowserCommandController::GlicActiveInstanceChanged,
                      base::Unretained(this)));
    }
  }

  if (ttc::TtcKeyedService* ttc_service =
          ttc::TtcKeyedService::Get(profile())) {
    ttc_state_subscription_ = ttc_service->RegisterStateChangedCallback(
        base::BindRepeating(&BrowserCommandController::TtcStateChanged,
                            base::Unretained(this)));
  }

  InitCommandState();

  // Bookmark editing commands depend on the bookmark model to be loaded.
  // Schedule a callback to update them once the model is loaded instead of just
  // relying on other updates like TabStateChanged.
  //
  // In some cases, such as when the user sets their homepage to about:blank
  // and bookmarks encryption is enabled, the other updates are triggered
  // before the bookmark model is loaded.
  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile());
  if (bookmark_model) {
    bookmarks::ScheduleCallbackOnBookmarkModelLoad(
        *bookmark_model,
        base::BindOnce(
            &BrowserCommandController::UpdateCommandsForBookmarkEditing,
            weak_ptr_factory_.GetWeakPtr()));
  }

  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(profile());
  if (tab_restore_service) {
    tab_restore_service->AddObserver(this);
    if (!tab_restore_service->IsLoaded()) {
      tab_restore_service->LoadTabsFromLastSession();
    }
  }

  if (g_browser_process && g_browser_process->profile_manager()) {
    profile_attributes_observation_.Observe(
        &g_browser_process->profile_manager()->GetProfileAttributesStorage());
  }

  extension_state_observer_ =
      std::make_unique<ExtensionStateObserver>(this, profile());
}

BrowserCommandController::~BrowserCommandController() {
  profile_attributes_observation_.Reset();
  extension_state_observer_.reset();
  // TabRestoreService may have been shutdown by the time we get here. Don't
  // trigger creating it.
  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfileIfExisting(profile());
  if (tab_restore_service) {
    tab_restore_service->RemoveObserver(this);
  }
  profile_pref_registrar_.RemoveAll();
  local_pref_registrar_.RemoveAll();
  glic_enabling_subscription_.reset();
}

bool BrowserCommandController::IsReservedCommandOrKey(
    int command_id,
    const input::NativeWebKeyboardEvent& event) {
  // In Apps mode, no keys are reserved.
  if (browser_->GetType() == BrowserWindowInterface::Type::TYPE_APP ||
      browser_->GetType() == BrowserWindowInterface::Type::TYPE_APP_POPUP) {
    return false;
  }

#if BUILDFLAG(IS_CHROMEOS)
  // On Chrome OS, the top row of keys are mapped to browser actions like
  // back/forward or refresh. We don't want web pages to be able to change the
  // behavior of these keys.  Ash handles F4 and up; this leaves us needing to
  // reserve browser back/forward and refresh here.
  ui::KeyboardCode key_code =
      static_cast<ui::KeyboardCode>(event.windows_key_code);
  if ((key_code == ui::VKEY_BROWSER_BACK && command_id == IDC_BACK) ||
      (key_code == ui::VKEY_BROWSER_FORWARD && command_id == IDC_FORWARD) ||
      (key_code == ui::VKEY_BROWSER_REFRESH && command_id == IDC_RELOAD)) {
    return true;
  }
#endif

  if (window()->IsFullscreen()) {
    // In fullscreen, all commands except for IDC_FULLSCREEN and IDC_EXIT should
    // be delivered to the web page. The intent to implement and ship can be
    // found in http://crbug.com/40501396.
    const bool is_exit_fullscreen =
        (command_id == IDC_EXIT || command_id == IDC_FULLSCREEN);
#if BUILDFLAG(IS_MAC)
    // This behavior is different on Mac OS, which has a unique user-initiated
    // full-screen mode. According to the discussion in
    // http://crbug.com/40511102, the commands should be reserved for
    // browser-side handling if the browser window's toolbar is visible.
    if (window()->IsToolbarShowing()) {
      if (command_id == IDC_FULLSCREEN) {
        return true;
      }
    } else {
      return is_exit_fullscreen;
    }
#else
    return is_exit_fullscreen;
#endif
  }

#if BUILDFLAG(IS_LINUX)
  // If this key was registered by the user as a content editing hotkey, then
  // it is not reserved.
  auto* linux_ui = ui::LinuxUi::instance();
  if (linux_ui && event.os_event &&
      linux_ui->GetTextEditCommandForEvent(*event.os_event,
                                           ui::TEXT_INPUT_FLAG_NONE) !=
          ui::TextEditCommand::INVALID_COMMAND) {
    return false;
  }
#endif

  return IsReservedCommand(command_id);
}

void BrowserCommandController::TabStateChanged() {
  UpdateCommandsForTabState();
  UpdateCommandsForWebContentsFocus();
}

void BrowserCommandController::ZoomStateChanged() {
  UpdateCommandsForZoomState();
}

void BrowserCommandController::ContentRestrictionsChanged() {
  UpdateCommandsForContentRestrictionState();
}

void BrowserCommandController::FullscreenStateChanged() {
  UpdateCommandsForFullscreenMode();
}

#if BUILDFLAG(IS_CHROMEOS)
void BrowserCommandController::LockedFullscreenStateChanged() {
  UpdateCommandsForLockedFullscreenMode();
}
#endif

void BrowserCommandController::PrintingStateChanged() {
  UpdatePrintingState();
}

void BrowserCommandController::LoadingStateChanged(bool is_loading,
                                                   bool force) {
  UpdateReloadStopState(is_loading, force);
}

void BrowserCommandController::GlicActiveInstanceChanged(
    glic::GlicInstance* instance) {
  UpdateGlicState();
}

void BrowserCommandController::TtcStateChanged(ttc::ServiceState state) {
  UpdateTtcState(state);
}

void BrowserCommandController::FindBarVisibilityChanged() {
  // Block find command updates in locked fullscreen mode unless the instance is
  // locked for OnTask (only relevant for non-web browser scenarios).
  // TODO(crbug.com/365146870): Remove once we consolidate locked fullscreen
  // with OnTask.
  if (IsInLockedFullscreenMode(/*allow_ontask=*/true)) {
    return;
  }
  UpdateCloseFindOrStop();
}

void BrowserCommandController::ExtensionStateChanged() {
  // Extensions may disable the bookmark editing commands.
  UpdateCommandsForBookmarkEditing();
}

void BrowserCommandController::TabKeyboardFocusChangedTo(
    std::optional<int> index) {
  UpdateCommandsForTabKeyboardFocus(index);
}

void BrowserCommandController::WebContentsFocusChanged() {
  UpdateCommandsForWebContentsFocus();
}

void BrowserCommandController::ShowCustomizeChromeSidePanel(
    SidePanelOpenTrigger trigger,
    std::optional<CustomizeChromeSection> section) {
  tabs::TabInterface* tab = browser_->tab_strip_model()->GetActiveTab();
  if (!tab) {
    return;
  }

  customize_chrome::SidePanelController* side_panel_controller =
      customize_chrome::SidePanelController::Get(tab->GetUnownedUserDataHost());

  if (!side_panel_controller ||
      !side_panel_controller->IsCustomizeChromeEntryAvailable()) {
    return;
  }

  side_panel_controller->OpenSidePanel(trigger, section);
}

////////////////////////////////////////////////////////////////////////////////
// BrowserCommandController, CommandUpdater implementation:

bool BrowserCommandController::SupportsCommand(int id) const {
  return command_updater_->SupportsCommand(id);
}

bool BrowserCommandController::IsCommandEnabled(int id) const {
  return command_updater_->IsCommandEnabled(id);
}

bool BrowserCommandController::ExecuteCommandWithDispositionAndContext(
    int id,
    ui::mojom::WindowOpenDisposition disposition,
    std::optional<actions::ActionInvocationContext> context,
    base::TimeTicks time_stamp) {
  if (!SupportsCommand(id) || !IsCommandEnabled(id)) {
    return false;
  }

  // No commands are enabled if there is not yet any selected tab.
  // TODO(pkasting): It seems like we should not need this, because either
  // most/all commands should not have been enabled yet anyway or the ones that
  // are enabled should be global, or safe themselves against having no selected
  // tab.  However, Ben says he tried removing this before and got lots of
  // crashes, e.g. from Windows sending WM_COMMANDs at random times during
  // window construction.  This probably could use closer examination someday.
  if (browser_->tab_strip_model()->active_index() == TabStripModel::kNoTab) {
    return true;
  }

  DCHECK(IsCommandEnabled(id)) << "Invalid/disabled command " << id;

  return command_updater_->ExecuteCommandWithDisposition(
      id, disposition, std::move(context), time_stamp);
}

void BrowserCommandController::AddCommandObserver(int id,
                                                  CommandObserver* observer) {
  command_updater_->AddCommandObserver(id, observer);
}

void BrowserCommandController::RemoveCommandObserver(
    int id,
    CommandObserver* observer) {
  command_updater_->RemoveCommandObserver(id, observer);
}

void BrowserCommandController::RemoveCommandObserver(
    CommandObserver* observer) {
  command_updater_->RemoveCommandObserver(observer);
}

bool BrowserCommandController::UpdateCommandEnabled(int id, bool state) {
  // Block individual command updates in locked fullscreen mode unless the
  // instance is locked for OnTask (only relevant for non-web browser
  // scenarios).
  // TODO(crbug.com/365146870): Remove once we consolidate locked fullscreen
  // with OnTask.
  if (IsInLockedFullscreenMode(/*allow_ontask=*/true)) {
    return false;
  }

  return command_updater_->UpdateCommandEnabled(id, state);
}

void BrowserCommandController::DisableAllCommands() {
  command_updater_->DisableAllCommands();
}

std::vector<int> BrowserCommandController::GetAllIds() const {
  return command_updater_->GetAllIds();
}

// BrowserCommandController, TabStripModelObserver implementation:

void BrowserCommandController::OnTabStripModelChanged(
    TabStripModel* tab_strip_model,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  UpdateCommandsForTabStripStateChanged();
}

void BrowserCommandController::TabGroupedStateChanged(
    TabStripModel* tab_strip_model,
    std::optional<tab_groups::TabGroupId> old_group,
    std::optional<tab_groups::TabGroupId> new_group,
    tabs::TabHandle tab) {
  UpdateCommandsForTabStripStateChanged();
}

void BrowserCommandController::OnTabBlockedStateChanged(tabs::TabHandle tab) {
  PrintingStateChanged();
  FullscreenStateChanged();
  UpdateCommandsForFind();
  UpdateCommandsForMediaRouter();
}

void BrowserCommandController::OnTabPinnedStateChanged(tabs::TabHandle tab) {
  UpdateCommandsForTabStripStateChanged();
}

////////////////////////////////////////////////////////////////////////////////
// BrowserCommandController, TabRestoreServiceObserver implementation:

void BrowserCommandController::TabRestoreServiceChanged(
    sessions::TabRestoreService* service) {
  UpdateTabRestoreCommandState();
}

void BrowserCommandController::TabRestoreServiceDestroyed(
    sessions::TabRestoreService* service) {
  service->RemoveObserver(this);
}

void BrowserCommandController::TabRestoreServiceLoaded(
    sessions::TabRestoreService* service) {
  UpdateTabRestoreCommandState();
}

////////////////////////////////////////////////////////////////////////////////
// BrowserCommandController, ProfileAttributesStorageObserver implementation:

void BrowserCommandController::OnProfileAdded(
    const base::FilePath& profile_path) {
  if (profile()->GetPath() == profile_path) {
    UpdateCommandsForProfile();
  }
}

void BrowserCommandController::OnProfileNameChanged(
    const base::FilePath& profile_path,
    const std::u16string& old_profile_name) {
  if (profile()->GetPath() == profile_path) {
    UpdateCommandsForProfile();
  }
}

void BrowserCommandController::OnProfileAiSubscriptionTierUpdated(
    const base::FilePath& profile_path,
    int tier) {
  if (profile()->GetPath() == profile_path) {
    UpdateCommandsForProfile();
  }
}

////////////////////////////////////////////////////////////////////////////////
// BrowserCommandController, private:

bool BrowserCommandController::IsShowingMainUI() {
  return WindowFeatureController::From(browser_)->SupportsWindowFeature(
      WindowFeatureController::WindowFeature::kFeatureTabStrip);
}

bool BrowserCommandController::IsShowingLocationBar() {
  return WindowFeatureController::From(browser_)->SupportsWindowFeature(
      WindowFeatureController::WindowFeature::kFeatureLocationBar);
}

void BrowserCommandController::InitCommandState() {
  // All browser commands whose state isn't set automagically some other way
  // (like Back & Forward with initial page load) must have their state
  // initialized here, otherwise they will be forever disabled.

  if (IsInLockedFullscreenMode(/*allow_ontask=*/false)) {
    return;
  }

  // Navigation commands
  const bool can_reload = CanReload(browser_);
  command_updater_->UpdateCommandEnabled(IDC_RELOAD, can_reload);
  command_updater_->UpdateCommandEnabled(IDC_RELOAD_BYPASSING_CACHE,
                                         can_reload);
  command_updater_->UpdateCommandEnabled(IDC_RELOAD_CLEARING_CACHE, can_reload);

  // Tab group commands
  command_updater_->UpdateCommandEnabled(IDC_ADD_NEW_TAB_TO_GROUP, true);
  command_updater_->UpdateCommandEnabled(IDC_CREATE_NEW_TAB_GROUP, true);
  command_updater_->UpdateCommandEnabled(IDC_FOCUS_NEXT_TAB_GROUP, true);
  command_updater_->UpdateCommandEnabled(IDC_FOCUS_PREV_TAB_GROUP, true);
  command_updater_->UpdateCommandEnabled(IDC_CLOSE_TAB_GROUP, true);
  command_updater_->UpdateCommandEnabled(IDC_GROUP_UNGROUPED_TABS, true);
  command_updater_->UpdateCommandEnabled(IDC_ADD_NEW_TAB_RECENT_GROUP, true);

  // Omnibox commands
  command_updater_->UpdateCommandEnabled(IDC_SHOW_FULL_URLS, true);
  command_updater_->UpdateCommandEnabled(IDC_SHOW_GOOGLE_LENS_SHORTCUT, true);
  command_updater_->UpdateCommandEnabled(IDC_SHOW_SEARCH_TOOLS, true);
  command_updater_->UpdateCommandEnabled(IDC_SHOW_AI_MODE_OMNIBOX_BUTTON, true);

  // Skills menu commands
  command_updater_->UpdateCommandEnabled(IDC_SKILLS_AND_EXTENSIONS_MENU, true);
  command_updater_->UpdateCommandEnabled(IDC_MANAGE_SKILLS, true);
  command_updater_->UpdateCommandEnabled(IDC_BROWSE_SKILLS, true);
  command_updater_->UpdateCommandEnabled(IDC_CONTEXTUAL_TASKS_MENU, true);

  // Window management commands
  command_updater_->UpdateCommandEnabled(IDC_CLOSE_WINDOW, true);
  command_updater_->UpdateCommandEnabled(IDC_NEW_TAB, true);
  command_updater_->UpdateCommandEnabled(IDC_CLOSE_TAB, true);
  command_updater_->UpdateCommandEnabled(
      IDC_DUPLICATE_TAB,
      browser_->GetType() != BrowserWindowInterface::Type::TYPE_FLOATING);
  UpdateTabRestoreCommandState();
  command_updater_->UpdateCommandEnabled(IDC_EXIT, true);
  command_updater_->UpdateCommandEnabled(IDC_NAME_WINDOW, true);
  command_updater_->UpdateCommandEnabled(IDC_TOGGLE_VERTICAL_TABS, true);
  command_updater_->UpdateCommandEnabled(IDC_VERTICAL_TABS_SEND_FEEDBACK, true);
  command_updater_->UpdateCommandEnabled(
      IDC_TOGGLE_VERTICAL_TABS_EXPAND_ON_HOVER, true);
  command_updater_->UpdateCommandEnabled(IDC_TOGGLE_VERTICAL_TABS_COLLAPSE,
                                         true);
#if BUILDFLAG(IS_CHROMEOS)
  command_updater_->UpdateCommandEnabled(IDC_TOGGLE_MULTITASK_MENU, true);
  command_updater_->UpdateCommandEnabled(IDC_MINIMIZE_WINDOW, true);
  // The VisitDesktop command is only supported for up to 5 logged in users
  // because that's the max number of user sessions. If that number is increased
  // the IDC_VISIT_DESKTOP_OF_LRU_USER_ command ids should be updated as well.
  // crbug.com/41446075
  static_assert(
      session_manager::kMaximumNumberOfUserSessions <=
          IDC_VISIT_DESKTOP_OF_LRU_USER_LAST -
              IDC_VISIT_DESKTOP_OF_LRU_USER_NEXT + 2,
      "The max number of user sessions exceeds the number of users supported.");
  command_updater_->UpdateCommandEnabled(IDC_VISIT_DESKTOP_OF_LRU_USER_2, true);
  command_updater_->UpdateCommandEnabled(IDC_VISIT_DESKTOP_OF_LRU_USER_3, true);
  command_updater_->UpdateCommandEnabled(IDC_VISIT_DESKTOP_OF_LRU_USER_4, true);
  command_updater_->UpdateCommandEnabled(IDC_VISIT_DESKTOP_OF_LRU_USER_5, true);
#endif
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
  command_updater_->UpdateCommandEnabled(IDC_MINIMIZE_WINDOW, true);
  command_updater_->UpdateCommandEnabled(IDC_MAXIMIZE_WINDOW, true);
  command_updater_->UpdateCommandEnabled(IDC_RESTORE_WINDOW, true);
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_LINUX)
  UpdateCommandsForSystemTitleBar();
#endif  // BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN)
  command_updater_->UpdateCommandEnabled(IDC_MOVE_WINDOW, true);
  command_updater_->UpdateCommandEnabled(IDC_SIZE_WINDOW, true);
#endif  // BUILDFLAG(IS_WIN)

  command_updater_->UpdateCommandEnabled(IDC_OPEN_IN_PWA_WINDOW,
                                         web_app::CanPopOutWebApp(profile()));

  // Page-related commands
  command_updater_->UpdateCommandEnabled(IDC_MANAGE_PASSWORDS_FOR_PAGE, true);

  // Zoom
  command_updater_->UpdateCommandEnabled(IDC_ZOOM_MENU, true);
  command_updater_->UpdateCommandEnabled(IDC_ZOOM_PLUS, true);
  command_updater_->UpdateCommandEnabled(IDC_ZOOM_NORMAL, false);
  command_updater_->UpdateCommandEnabled(IDC_ZOOM_MINUS, true);

  // Show various bits of UI
  DCHECK(!profile()->IsSystemProfile())
      << "Ought to never have browser for the system profile.";
  const bool normal_window =
      browser_->GetType() == BrowserWindowInterface::Type::TYPE_NORMAL;
  const bool guest_session = profile()->IsGuestSession();

  command_updater_->UpdateCommandEnabled(IDC_OPEN_FILE, CanOpenFile(browser_));

  command_updater_->UpdateCommandEnabled(IDC_DEV_TOOLS, true);
  command_updater_->UpdateCommandEnabled(IDC_DEV_TOOLS_CONSOLE, true);
  command_updater_->UpdateCommandEnabled(IDC_DEV_TOOLS_DEVICES, true);
  command_updater_->UpdateCommandEnabled(IDC_DEV_TOOLS_INSPECT, true);
  command_updater_->UpdateCommandEnabled(IDC_DEV_TOOLS_TOGGLE, true);
  command_updater_->UpdateCommandEnabled(IDC_VIEW_SOURCE, true);
#if BUILDFLAG(IS_MAC)
  command_updater_->UpdateCommandEnabled(IDC_TOGGLE_JAVASCRIPT_APPLE_EVENTS,
                                         true);
#endif
  command_updater_->UpdateCommandEnabled(IDC_TASK_MANAGER,
                                         CanOpenTaskManager());
  command_updater_->UpdateCommandEnabled(IDC_TASK_MANAGER_APP_MENU,
                                         CanOpenTaskManager());
  command_updater_->UpdateCommandEnabled(IDC_TASK_MANAGER_SHORTCUT,
                                         CanOpenTaskManager());
  command_updater_->UpdateCommandEnabled(IDC_TASK_MANAGER_CONTEXT_MENU,
                                         CanOpenTaskManager());
  command_updater_->UpdateCommandEnabled(IDC_TASK_MANAGER_MAIN_MENU,
                                         CanOpenTaskManager());
  command_updater_->UpdateCommandEnabled(IDC_PROFILE_MENU_IN_APP_MENU, true);
  command_updater_->UpdateCommandEnabled(
      IDC_SHOW_HISTORY, (!guest_session && !profile()->IsSystemProfile()));
  command_updater_->UpdateCommandEnabled(
      IDC_SHOW_HISTORY_CLUSTERS_SIDE_PANEL,
      (!guest_session && !profile()->IsSystemProfile()));
  command_updater_->UpdateCommandEnabled(
      IDC_SHOW_TABS_FROM_OTHER_DEVICES_SIDE_PANEL,
      TabsFromOtherDevicesSidePanelCoordinator::IsSupported(profile()));
  command_updater_->UpdateCommandEnabled(IDC_SHOW_DOWNLOADS, true);
  command_updater_->UpdateCommandEnabled(IDC_FIND_AND_EDIT_MENU, true);
  command_updater_->UpdateCommandEnabled(IDC_SAVE_AND_SHARE_MENU, true);
  command_updater_->UpdateCommandEnabled(IDC_SHOW_READING_MODE, true);
  command_updater_->UpdateCommandEnabled(IDC_SHOW_READING_MODE_KEYBOARD, true);
  command_updater_->UpdateCommandEnabled(IDC_SHOW_CUSTOMIZE_CHROME_SIDE_PANEL,
                                         true);
  command_updater_->UpdateCommandEnabled(IDC_SHOW_CUSTOMIZE_CHROME_TOOLBAR,
                                         true);
  command_updater_->UpdateCommandEnabled(IDC_SEND_TAB_TO_SELF, false);
  command_updater_->UpdateCommandEnabled(IDC_QRCODE_GENERATOR, false);
  command_updater_->UpdateCommandEnabled(IDC_PASSWORDS_AND_AUTOFILL_MENU,
                                         !guest_session);
  command_updater_->UpdateCommandEnabled(IDC_SHOW_PASSWORD_MANAGER,
                                         !guest_session);
  command_updater_->UpdateCommandEnabled(IDC_SAFETY_HUB_SHOW_PASSWORD_CHECKUP,
                                         !guest_session);
  command_updater_->UpdateCommandEnabled(IDC_SHOW_PAYMENT_METHODS,
                                         !guest_session);
  command_updater_->UpdateCommandEnabled(IDC_SHOW_SYNC_SETTINGS, true);
  command_updater_->UpdateCommandEnabled(IDC_SHOW_SYNC_PASSPHRASE_DIALOG, true);
  command_updater_->UpdateCommandEnabled(IDC_SHOW_PASSKEY_UNLOCK, true);
  command_updater_->UpdateCommandEnabled(IDC_TURN_ON_SYNC, true);
  command_updater_->UpdateCommandEnabled(IDC_SHOW_SIGNIN_WHEN_PAUSED, true);
  command_updater_->UpdateCommandEnabled(IDC_SHOW_SIGNIN, true);
  command_updater_->UpdateCommandEnabled(IDC_SHOW_CONTACT_INFO, !guest_session);
  command_updater_->UpdateCommandEnabled(IDC_SHOW_IDENTITY_DOCS,
                                         !guest_session);
  command_updater_->UpdateCommandEnabled(IDC_SHOW_TRAVEL, !guest_session);
  command_updater_->UpdateCommandEnabled(IDC_SHOW_OFFERS_AND_LOYALTY_CARDS,
                                         !guest_session);
  command_updater_->UpdateCommandEnabled(IDC_HELP_MENU, true);
  command_updater_->UpdateCommandEnabled(IDC_HELP_PAGE_VIA_KEYBOARD, true);
  command_updater_->UpdateCommandEnabled(IDC_HELP_PAGE_VIA_MENU, true);
  command_updater_->UpdateCommandEnabled(IDC_SHOW_BETA_FORUM, true);
  command_updater_->UpdateCommandEnabled(IDC_CHROME_ENTERPRISE_RELEASE_NOTES,
                                         true);
  command_updater_->UpdateCommandEnabled(
      IDC_BOOKMARKS_MENU, (!guest_session && !profile()->IsSystemProfile()));
  command_updater_->UpdateCommandEnabled(IDC_SAVED_TAB_GROUPS_MENU, true);
  command_updater_->UpdateCommandEnabled(
      IDC_RECENT_TABS_MENU,
      (!guest_session && !profile()->IsSystemProfile() &&
       !profile()->IsPrimaryOTRProfileWithRegularParent()));
  command_updater_->UpdateCommandEnabled(
      IDC_RECENT_TABS_SEE_DEVICE_TABS,
      (!guest_session && !profile()->IsSystemProfile() &&
       !profile()->IsPrimaryOTRProfileWithRegularParent()));
#if !BUILDFLAG(IS_CHROMEOS)
  command_updater_->UpdateCommandEnabled(IDC_CUSTOMIZE_CHROME, true);
  command_updater_->UpdateCommandEnabled(IDC_CLOSE_PROFILE, true);
  command_updater_->UpdateCommandEnabled(IDC_MANAGE_GOOGLE_ACCOUNT, true);
  command_updater_->UpdateCommandEnabled(IDC_OPEN_GUEST_PROFILE, true);
  command_updater_->UpdateCommandEnabled(IDC_ADD_NEW_PROFILE, true);
  command_updater_->UpdateCommandEnabled(IDC_MANAGE_CHROME_PROFILES, true);
#endif  // BUILDFLAG(IS_CHROMEOS)

  if (profile()->IsIncognitoProfile()) {
    command_updater_->UpdateCommandEnabled(IDC_CLEAR_BROWSING_DATA, true);
  } else {
    command_updater_->UpdateCommandEnabled(
        IDC_CLEAR_BROWSING_DATA,
        (!guest_session && !profile()->IsSystemProfile()));
  }

#if BUILDFLAG(IS_CHROMEOS)
  command_updater_->UpdateCommandEnabled(IDC_TAKE_SCREENSHOT, true);
  // Chrome OS uses the system tray menu to handle multi-profiles. Avatar menu
  // is only required in incognito mode.
  command_updater_->UpdateCommandEnabled(
      IDC_SHOW_AVATAR_MENU, /*state=*/profile()->IsIncognitoProfile());
#else
  command_updater_->UpdateCommandEnabled(IDC_SHOW_AVATAR_MENU,
                                         /*state=*/normal_window);
#endif
  command_updater_->UpdateCommandEnabled(IDC_CARET_BROWSING_TOGGLE, true);
  // Navigation commands
  command_updater_->UpdateCommandEnabled(
      IDC_HOME,
      normal_window ||
          browser_->GetType() == BrowserWindowInterface::Type::TYPE_APP ||
          browser_->GetType() == BrowserWindowInterface::Type::TYPE_APP_POPUP);

  // Hosted app browser commands.
  const bool is_web_app_or_custom_tab = IsWebAppOrCustomTab(browser_);
  const bool enable_copy_url =
      is_web_app_or_custom_tab ||
      !sharing_hub::SharingIsDisabledByPolicy(browser_->GetProfile());
  command_updater_->UpdateCommandEnabled(IDC_COPY_URL, enable_copy_url);
  command_updater_->UpdateCommandEnabled(IDC_WEB_APP_SETTINGS,
                                         is_web_app_or_custom_tab);
  command_updater_->UpdateCommandEnabled(IDC_WEB_APP_MENU_APP_INFO,
                                         is_web_app_or_custom_tab);
  command_updater_->UpdateCommandEnabled(
      IDC_UNINSTALL_WEB_APP,
      is_web_app_or_custom_tab &&
          web_app::AppBrowserController::From(browser_)->CanUserUninstall());

  // Tab management commands
  const bool supports_tabs =
      WindowFeatureController::From(browser_)->SupportsWindowFeature(
          WindowFeatureController::WindowFeature::kFeatureTabStrip);
  command_updater_->UpdateCommandEnabled(IDC_SELECT_NEXT_TAB, supports_tabs);
  command_updater_->UpdateCommandEnabled(IDC_SELECT_PREVIOUS_TAB,
                                         supports_tabs);
  command_updater_->UpdateCommandEnabled(IDC_CYCLE_TO_NEXT_TAB, supports_tabs);
  command_updater_->UpdateCommandEnabled(IDC_CYCLE_TO_PREV_TAB, supports_tabs);
  command_updater_->UpdateCommandEnabled(IDC_MOVE_TAB_NEXT, supports_tabs);
  command_updater_->UpdateCommandEnabled(IDC_MOVE_TAB_PREVIOUS, supports_tabs);
  command_updater_->UpdateCommandEnabled(IDC_SELECT_TAB_0, supports_tabs);
  command_updater_->UpdateCommandEnabled(IDC_SELECT_TAB_1, supports_tabs);
  command_updater_->UpdateCommandEnabled(IDC_SELECT_TAB_2, supports_tabs);
  command_updater_->UpdateCommandEnabled(IDC_SELECT_TAB_3, supports_tabs);
  command_updater_->UpdateCommandEnabled(IDC_SELECT_TAB_4, supports_tabs);
  command_updater_->UpdateCommandEnabled(IDC_SELECT_TAB_5, supports_tabs);
  command_updater_->UpdateCommandEnabled(IDC_SELECT_TAB_6, supports_tabs);
  command_updater_->UpdateCommandEnabled(IDC_SELECT_TAB_7, supports_tabs);
  command_updater_->UpdateCommandEnabled(IDC_SELECT_LAST_TAB, supports_tabs);
  command_updater_->UpdateCommandEnabled(IDC_NEW_TAB_TO_RIGHT, supports_tabs);
  command_updater_->UpdateCommandEnabled(IDC_TAB_SCROLL_BUTTONS_TOGGLE_PIN,
                                         supports_tabs);

  // These are always enabled; the menu determines their menu item visibility.
  command_updater_->UpdateCommandEnabled(IDC_UPGRADE_DIALOG, true);
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  command_updater_->UpdateCommandEnabled(IDC_SCHEDULED_RESTART_DIALOG, true);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  command_updater_->UpdateCommandEnabled(IDC_SET_BROWSER_AS_DEFAULT, true);

  // Safety Hub commands.
  command_updater_->UpdateCommandEnabled(IDC_OPEN_SAFETY_HUB, true);

  command_updater_->UpdateCommandEnabled(IDC_WINDOW_MUTE_SITE, normal_window);
  command_updater_->UpdateCommandEnabled(IDC_WINDOW_PIN_TAB, normal_window);
  command_updater_->UpdateCommandEnabled(IDC_WINDOW_GROUP_TAB, normal_window);
  command_updater_->UpdateCommandEnabled(IDC_WINDOW_CLOSE_TABS_TO_RIGHT,
                                         normal_window);
  command_updater_->UpdateCommandEnabled(IDC_WINDOW_CLOSE_OTHER_TABS,
                                         normal_window);

  const bool enable_tab_search_commands =
      browser_->GetType() == BrowserWindowInterface::Type::TYPE_NORMAL;
  command_updater_->UpdateCommandEnabled(IDC_TAB_SEARCH,
                                         enable_tab_search_commands);
  command_updater_->UpdateCommandEnabled(IDC_TAB_SEARCH_CLOSE,
                                         enable_tab_search_commands);
  command_updater_->UpdateCommandEnabled(IDC_TAB_SEARCH_TOGGLE_PIN,
                                         enable_tab_search_commands);

  if (base::FeatureList::IsEnabled(features::kUIDebugTools)) {
    command_updater_->UpdateCommandEnabled(IDC_DEBUG_TOGGLE_TABLET_MODE, true);
    command_updater_->UpdateCommandEnabled(IDC_DEBUG_PRINT_VIEW_TREE, true);
    command_updater_->UpdateCommandEnabled(IDC_DEBUG_PRINT_VIEW_TREE_DETAILS,
                                           true);
    command_updater_->UpdateCommandEnabled(IDC_DEBUG_PRINT_WINDOW_HIERARCHY,
                                           true);
    command_updater_->UpdateCommandEnabled(IDC_DEBUG_PRINT_LAYER_HIERARCHY,
                                           true);
  }

  command_updater_->UpdateCommandEnabled(IDC_SHOW_BOOKMARK_SIDE_PANEL, true);

  if (browser_->GetType() == BrowserWindowInterface::Type::TYPE_NORMAL) {
    // Reading list commands.
    command_updater_->UpdateCommandEnabled(IDC_READING_LIST_MENU, true);
    command_updater_->UpdateCommandEnabled(IDC_READING_LIST_MENU_ADD_TAB, true);
    command_updater_->UpdateCommandEnabled(IDC_READING_LIST_MENU_SHOW_UI, true);
  }
  if (IsChromeLabsEnabled()) {
    command_updater_->UpdateCommandEnabled(IDC_SHOW_CHROME_LABS, true);
  }

  // Glic commands.
  command_updater_->UpdateCommandEnabled(
      IDC_GLIC_TOGGLE_PIN, glic::GlicEnabling::IsProfileEligible(profile()));
  UpdateGlicState();

  // TTC commands.
  if (ttc::TtcKeyedService* ttc_service =
          ttc::TtcKeyedService::Get(profile())) {
    UpdateTtcState(ttc_service->GetState());
  }

  // Initialize other commands whose state changes based on various conditions.
  UpdateCommandsForFullscreenMode();
  UpdateCommandsForContentRestrictionState();
  UpdateCommandsForBookmarkEditing();
  UpdateCommandsForIncognitoAvailability();
  UpdateCommandsForExtensionsMenu();
  UpdateCommandsForTabKeyboardFocus(GetKeyboardFocusedTabIndex(browser_));
  UpdateCommandsForWebContentsFocus();
  UpdateCommandsForProfile();
}

// static
void BrowserCommandController::UpdateSharedCommandsForIncognitoAvailability(
    CommandUpdater* command_updater,
    Profile* profile) {
  policy::IncognitoModeAvailability incognito_availability =
      IncognitoModePrefs::GetAvailability(profile);
  command_updater->UpdateCommandEnabled(
      IDC_NEW_WINDOW,
      incognito_availability != policy::IncognitoModeAvailability::kForced);

  command_updater->UpdateCommandEnabled(
      IDC_NEW_INCOGNITO_WINDOW,
      IncognitoModePrefs::IsIncognitoTypeAllowed(
          profile, IncognitoModePrefs::IncognitoModeType::kStandard));

  command_updater->UpdateCommandEnabled(
      IDC_NEW_ISOLATED_WINDOW,
      IncognitoModePrefs::IsIncognitoTypeAllowed(
          profile, IncognitoModePrefs::IncognitoModeType::kEnterprise));

  const bool forced_incognito =
      incognito_availability == policy::IncognitoModeAvailability::kForced;
  const bool is_guest = profile->IsGuestSession();

  command_updater->UpdateCommandEnabled(
      IDC_SHOW_BOOKMARK_MANAGER,
      browser_defaults::bookmarks_enabled && !forced_incognito && !is_guest);
  extensions::ExtensionRegistrar* extension_registrar =
      extensions::ExtensionRegistrar::Get(profile);
  const bool enable_extensions =
      extension_registrar && extension_registrar->extensions_enabled();

  // Bookmark manager and settings page/subpages are forced to open in normal
  // mode. For this reason we disable these commands when incognito is forced.
  command_updater->UpdateCommandEnabled(
      IDC_MANAGE_EXTENSIONS,
      enable_extensions && !forced_incognito && !is_guest);
  command_updater->UpdateCommandEnabled(
      IDC_SAFETY_HUB_MANAGE_EXTENSIONS,
      enable_extensions && !forced_incognito && !is_guest);

  command_updater->UpdateCommandEnabled(IDC_IMPORT_SETTINGS,
                                        !forced_incognito && !is_guest);
  command_updater->UpdateCommandEnabled(IDC_OPTIONS,
                                        !forced_incognito || is_guest);
  command_updater->UpdateCommandEnabled(IDC_PERFORMANCE,
                                        !forced_incognito && !is_guest);
}

void BrowserCommandController::UpdateCommandsForIncognitoAvailability() {
  if (IsInLockedFullscreenMode(/*allow_ontask=*/false)) {
    return;
  }

  UpdateSharedCommandsForIncognitoAvailability(command_updater_.get(),
                                               profile());
  // Update the new incognito window ActionItem enabled state. Note, this cannot
  // be done in UpdateSharedCommandsForIncognitoAvailability as the method is
  // static to also handle states for NSApplication where no browser window are
  // open.
  if (auto* const incognito_action =
          FindAction(kActionNewIncognitoWindow, browser_)) {
    // Only standard Incognito enables this action. When Enterprise Isolated
    // Mode replaces Incognito, kActionNewIsolatedWindow is used instead.
    incognito_action->SetEnabled(IncognitoModePrefs::IsIncognitoTypeAllowed(
        profile(), IncognitoModePrefs::IncognitoModeType::kStandard));
  }
  if (auto* const isolated_action =
          FindAction(kActionNewIsolatedWindow, browser_)) {
    isolated_action->SetEnabled(
        enterprise_isolated_mode::IsolatedModeReplacesIncognito(profile()));
  }

  if (!IsShowingMainUI()) {
    command_updater_->UpdateCommandEnabled(IDC_IMPORT_SETTINGS, false);
    command_updater_->UpdateCommandEnabled(IDC_OPTIONS, false);
  }
}

void BrowserCommandController::UpdateCommandsForExtensionsMenu() {
  // TODO(crbug.com/41124423): Talk with isandrk@chromium.org about whether this
  // is necessary for the experiment or not.
  if (IsInLockedFullscreenMode(/*allow_ontask=*/false)) {
    return;
  }

  command_updater_->UpdateCommandEnabled(
      IDC_EXTENSIONS_SUBMENU_MANAGE_EXTENSIONS,
      /*state=*/true);
  command_updater_->UpdateCommandEnabled(
      IDC_EXTENSIONS_SUBMENU_VISIT_CHROME_WEB_STORE, /*state=*/true);
  command_updater_->UpdateCommandEnabled(IDC_FIND_EXTENSIONS,
                                         /*state=*/true);
}

void BrowserCommandController::UpdateCommandsForTabState() {
  // Keep commands disabled when in locked fullscreen so users cannot exit this
  // mode. Only update navigation ones when the webapp is locked for OnTask
  // (only relevant for non-web browser scenarios).
  // TODO(b/365146870): Remove once we consolidate locked fullscreen with
  // OnTask.
  if (IsInLockedFullscreenMode(/*allow_ontask=*/true)) {
    return;
  }

  content::WebContents* current_web_contents =
      browser_->tab_strip_model()->GetActiveWebContents();
  if (!current_web_contents) {  // May be NULL during tab restore.
    return;
  }

  // Navigation commands
  command_updater_->UpdateCommandEnabled(IDC_BACK,
                                         ShouldEnableBackButton(browser_));
  command_updater_->UpdateCommandEnabled(IDC_FORWARD,
                                         ShouldEnableForwardButton(browser_));
  const bool can_reload = CanReload(browser_);
  command_updater_->UpdateCommandEnabled(IDC_RELOAD, can_reload);
  command_updater_->UpdateCommandEnabled(IDC_RELOAD_BYPASSING_CACHE,
                                         can_reload);
  command_updater_->UpdateCommandEnabled(IDC_RELOAD_CLEARING_CACHE, can_reload);
  if (IsInLockedFullscreenMode(/*allow_ontask=*/false)) {
    // Skip other command updates.
    // NOTE: If new commands are being added, please add them after this
    // conditional and notify the ChromeOS team by filing a bug under this
    // component -- b/?q=componentid:1389107.
    return;
  }

  // Window management commands
  bool is_app =
      browser_->GetType() == BrowserWindowInterface::Type::TYPE_APP ||
      browser_->GetType() == BrowserWindowInterface::Type::TYPE_APP_POPUP;
  bool is_normal =
      browser_->GetType() == BrowserWindowInterface::Type::TYPE_NORMAL;

  command_updater_->UpdateCommandEnabled(IDC_DUPLICATE_TAB,
                                         !is_app && CanDuplicateTab(browser_));
  command_updater_->UpdateCommandEnabled(IDC_WINDOW_MUTE_SITE, !is_app);
  command_updater_->UpdateCommandEnabled(IDC_WINDOW_PIN_TAB, is_normal);
  command_updater_->UpdateCommandEnabled(IDC_WINDOW_GROUP_TAB, is_normal);

  // Page-related commands
  command_updater_->UpdateCommandEnabled(IDC_VIEW_SOURCE,
                                         CanViewSource(browser_));

  command_updater_->UpdateCommandEnabled(IDC_OPEN_FILE, CanOpenFile(browser_));

  bool can_create_web_app = web_app::CanCreateWebApp(browser_);
  command_updater_->UpdateCommandEnabled(IDC_INSTALL_PWA, can_create_web_app);

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
  command_updater_->UpdateCommandEnabled(
      IDC_CREATE_SHORTCUT,
      shortcuts::CanCreateDesktopShortcut(current_web_contents));
#else
  command_updater_->UpdateCommandEnabled(IDC_CREATE_SHORTCUT,
                                         can_create_web_app);
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)

  command_updater_->UpdateCommandEnabled(IDC_SEND_TAB_TO_SELF,
                                         CanSendTabToSelf(browser_));

  command_updater_->UpdateCommandEnabled(IDC_QRCODE_GENERATOR,
                                         CanGenerateQrCode(browser_));

  ChromeTranslateClient* chrome_translate_client =
      ChromeTranslateClient::FromWebContents(current_web_contents);
  const bool can_translate =
      chrome_translate_client &&
      chrome_translate_client->GetTranslateManager()->CanManuallyTranslate();
  command_updater_->UpdateCommandEnabled(IDC_SHOW_TRANSLATE, can_translate);

  bool is_isolated_app =
      web_app::AppBrowserController::From(browser_) &&
      web_app::AppBrowserController::From(browser_)->IsIsolatedWebApp();
  bool is_pinned_home_tab = web_app::IsPinnedHomeTab(
      browser_->tab_strip_model(), browser_->tab_strip_model()->active_index());
  command_updater_->UpdateCommandEnabled(
      IDC_OPEN_IN_CHROME,
      IsWebAppOrCustomTab(browser_) && !is_isolated_app && !is_pinned_home_tab);

  tabs::TabInterface* active_tab = browser_->tab_strip_model()->GetActiveTab();
  command_updater_->UpdateCommandEnabled(
      IDC_READING_LIST_MENU_ADD_TAB,
      active_tab && browser_->tab_strip_model()->IsReadLaterSupportedForAny(
                        {active_tab->GetHandle()}));

  command_updater_->UpdateCommandEnabled(
      IDC_TOGGLE_REQUEST_TABLET_SITE,
      CanRequestTabletSite(current_web_contents));

  UpdateCommandsForContentRestrictionState();
  UpdateCommandsForBookmarkEditing();
  UpdateCommandsForFind();
  UpdateCommandsForMediaRouter();
  // Update the zoom commands when an active tab is selected.
  UpdateCommandsForZoomState();
  UpdateCommandsForTabKeyboardFocus(GetKeyboardFocusedTabIndex(browser_));
}

void BrowserCommandController::UpdateCommandsForZoomState() {
  if (IsInLockedFullscreenMode(/*allow_ontask=*/false)) {
    return;
  }

  content::WebContents* contents =
      browser_->tab_strip_model()->GetActiveWebContents();
  const zoom::ZoomController* const zoom_controller =
      contents ? zoom::ZoomController::FromWebContents(contents) : nullptr;

  // Zoom in/out carry the active tab's zoom level as their secondary text
  // ("Zoom - 110%"), shown by views bound to them such as app menu search
  // results. Clear it when there is no zoomable active tab rather than keep the
  // previous tab's level.
  const std::u16string zoom_percent =
      zoom_controller ? base::FormatPercent(zoom_controller->GetZoomPercent())
                      : std::u16string();
  std::u16string zoom_secondary_text;
  if (!zoom_percent.empty()) {
    const actions::ActionItem* const zoom_submenu =
        FindAction(kActionZoomSubmenu, browser_);
    zoom_secondary_text =
        (zoom_submenu && !zoom_submenu->GetText().empty())
            ? l10n_util::GetStringFUTF16(
                  IDS_APP_MENU_SEARCH_SECONDARY_TEXT_WITH_VALUE,
                  std::u16string(zoom_submenu->GetText()), zoom_percent)
            : zoom_percent;
  }
  for (const actions::ActionId action_id :
       {kActionZoomMinus, kActionZoomPlus}) {
    auto* const zoom_action = FindAction(action_id, browser_);
    if (!zoom_action) {
      continue;
    }
    const std::u16string* const secondary_text =
        zoom_action->GetProperty(chrome::kActionSecondaryTextKey);
    const std::u16string_view current =
        secondary_text ? *secondary_text : std::u16string_view();
    if (current == zoom_secondary_text) {
      continue;
    }
    if (zoom_secondary_text.empty()) {
      zoom_action->ClearProperty(chrome::kActionSecondaryTextKey);
    } else {
      zoom_action->SetProperty(chrome::kActionSecondaryTextKey,
                               zoom_secondary_text);
    }
  }

  // The zoom commands act on the focused side panel contents rather than on
  // the active tab, so enable them according to what they would zoom. There
  // can be side panel contents to zoom even when there is no active tab.
  content::WebContents* const zoom_target = GetZoomTargetWebContents(browser_);
  if (!zoom_target) {
    return;
  }
  command_updater_->UpdateCommandEnabled(IDC_ZOOM_PLUS, CanZoomIn(zoom_target));
  command_updater_->UpdateCommandEnabled(IDC_ZOOM_NORMAL,
                                         CanResetZoom(zoom_target));
  command_updater_->UpdateCommandEnabled(IDC_ZOOM_MINUS,
                                         CanZoomOut(zoom_target));

  if (zoom_controller) {
    if (auto* const zoom_action = FindAction(kActionZoomNormal, browser_)) {
      zoom_action->SetText(zoom_percent);
    }
  }
}

void BrowserCommandController::UpdateCommandsForContentRestrictionState() {
  int restrictions = GetContentRestrictions(browser_);

  command_updater_->UpdateCommandEnabled(
      IDC_COPY, !(restrictions & CONTENT_RESTRICTION_COPY));
  command_updater_->UpdateCommandEnabled(
      IDC_CUT, !(restrictions & CONTENT_RESTRICTION_CUT));
  command_updater_->UpdateCommandEnabled(
      IDC_PASTE, !(restrictions & CONTENT_RESTRICTION_PASTE));
  UpdateSaveAsState();
  UpdatePrintingState();
}

void BrowserCommandController::UpdateCommandsForBookmarkEditing() {
  if (IsInLockedFullscreenMode(/*allow_ontask=*/false)) {
    return;
  }

  command_updater_->UpdateCommandEnabled(IDC_BOOKMARK_THIS_TAB,
                                         CanBookmarkCurrentTab(browser_));
  command_updater_->UpdateCommandEnabled(IDC_BOOKMARK_ALL_TABS,
                                         CanBookmarkAllTabs(browser_));
}

#if BUILDFLAG(IS_LINUX)
void BrowserCommandController::UpdateCommandsForSystemTitleBar() {
  bool use_system_title_bar = true;
#if BUILDFLAG(IS_OZONE)
  use_system_title_bar = ui::OzonePlatform::GetInstance()
                             ->GetPlatformRuntimeProperties()
                             .supports_server_side_window_decorations;
#endif  // BUILDFLAG(IS_OZONE)
  command_updater_->UpdateCommandEnabled(
      IDC_USE_SYSTEM_TITLE_BAR,
      use_system_title_bar && !profile()->GetPrefs()->IsManagedPreference(
                                  prefs::kUseCustomChromeFrame));
}
#endif  // BUILDFLAG(IS_LINUX)

void BrowserCommandController::UpdateCommandsForBookmarkBar() {
  if (IsInLockedFullscreenMode(/*allow_ontask=*/false)) {
    return;
  }

  const bool common_enabled =
      browser_defaults::bookmarks_enabled && !profile()->IsGuestSession() &&
      !profile()->IsSystemProfile() && IsShowingMainUI();

  const bool visibility_commands_enabled =
      common_enabled &&
      !profile()->GetPrefs()->IsManagedPreference(
          bookmarks::prefs::kBookmarkBarVisibilityState) &&
      !profile()->GetPrefs()->IsManagedPreference(
          bookmarks::prefs::kShowBookmarkBar);

  command_updater_->UpdateCommandEnabled(
      IDC_SHOW_BOOKMARK_BAR,
      common_enabled && !profile()->GetPrefs()->IsManagedPreference(
                            bookmarks::prefs::kShowBookmarkBar));
  command_updater_->UpdateCommandEnabled(IDC_BOOKMARK_BAR_SUBMENU,
                                         common_enabled);
  command_updater_->UpdateCommandEnabled(IDC_BOOKMARK_BAR_SUBMENU_ALWAYS_SHOW,
                                         visibility_commands_enabled);
  command_updater_->UpdateCommandEnabled(IDC_BOOKMARK_BAR_SUBMENU_ALWAYS_HIDE,
                                         visibility_commands_enabled);
  command_updater_->UpdateCommandEnabled(IDC_BOOKMARK_BAR_SUBMENU_ONLY_ON_NTP,
                                         visibility_commands_enabled);

  const int bookmark_bar_state = profile()->GetPrefs()->GetInteger(
      bookmarks::prefs::kBookmarkBarVisibilityState);
  UpdateCheckedState(
      kActionBookmarkBarSubmenuAlwaysShow,
      bookmark_bar_state ==
          static_cast<int>(bookmarks::BookmarkBarVisibilityState::kAlwaysShow));
  UpdateCheckedState(
      kActionBookmarkBarSubmenuAlwaysHide,
      bookmark_bar_state ==
          static_cast<int>(bookmarks::BookmarkBarVisibilityState::kAlwaysHide));
  UpdateCheckedState(
      kActionBookmarkBarSubmenuOnlyOnNtp,
      bookmark_bar_state ==
          static_cast<int>(
              bookmarks::BookmarkBarVisibilityState::kOnlyShowOnNtp));
}

void BrowserCommandController::UpdateCommandsForFileSelectionDialogs() {
  if (IsInLockedFullscreenMode(/*allow_ontask=*/false)) {
    return;
  }

  UpdateSaveAsState();
  command_updater_->UpdateCommandEnabled(IDC_OPEN_FILE, CanOpenFile(browser_));
}

void BrowserCommandController::UpdateCommandsForFullscreenMode() {
  if (IsInLockedFullscreenMode(/*allow_ontask=*/false)) {
    return;
  }

  const bool is_fullscreen = window() && window()->IsFullscreen();
  const bool show_main_ui = IsShowingMainUI();
  const bool show_location_bar = IsShowingLocationBar();

  const bool main_not_fullscreen = show_main_ui && !is_fullscreen;

  // Navigation commands
  command_updater_->UpdateCommandEnabled(IDC_OPEN_CURRENT_URL, show_main_ui);

  // Window management commands
  command_updater_->UpdateCommandEnabled(
      IDC_SHOW_AS_TAB,
      browser_->GetType() != BrowserWindowInterface::Type::TYPE_NORMAL &&
          !is_fullscreen &&
          browser_->GetType() != BrowserWindowInterface::Type::TYPE_DEVTOOLS &&
          browser_->GetType() != BrowserWindowInterface::Type::TYPE_FLOATING);

  // Focus various bits of UI
  command_updater_->UpdateCommandEnabled(IDC_FOCUS_TOOLBAR, show_main_ui);
  command_updater_->UpdateCommandEnabled(IDC_FOCUS_LOCATION, show_location_bar);
  command_updater_->UpdateCommandEnabled(IDC_FOCUS_SEARCH, show_main_ui);
  command_updater_->UpdateCommandEnabled(IDC_FOCUS_MENU_BAR,
                                         main_not_fullscreen);
  command_updater_->UpdateCommandEnabled(IDC_FOCUS_NEXT_PANE,
                                         main_not_fullscreen);
  command_updater_->UpdateCommandEnabled(IDC_FOCUS_PREVIOUS_PANE,
                                         main_not_fullscreen);
  command_updater_->UpdateCommandEnabled(IDC_FOCUS_WEB_CONTENTS_PANE,
                                         main_not_fullscreen);
  // Just use show_main_ui because the condition for bookmark bar shortcut is
  // handled in `BrowserView::FocusBookmarksToolbar()`,
  command_updater_->UpdateCommandEnabled(IDC_FOCUS_BOOKMARKS, show_main_ui);
  command_updater_->UpdateCommandEnabled(
      IDC_FOCUS_INACTIVE_POPUP_FOR_ACCESSIBILITY, main_not_fullscreen);

  // Show various bits of UI
  command_updater_->UpdateCommandEnabled(IDC_DEVELOPER_MENU, show_main_ui);
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  command_updater_->UpdateCommandEnabled(
      IDC_FEEDBACK,
      show_main_ui ||
          browser_->GetType() == BrowserWindowInterface::Type::TYPE_DEVTOOLS);
  command_updater_->UpdateCommandEnabled(IDC_REPORT_UNSAFE_SITE, show_main_ui);
#endif

  command_updater_->UpdateCommandEnabled(IDC_EDIT_SEARCH_ENGINES, show_main_ui);
  command_updater_->UpdateCommandEnabled(IDC_VIEW_PASSWORDS, show_main_ui);
  command_updater_->UpdateCommandEnabled(IDC_ABOUT, show_main_ui);
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  command_updater_->UpdateCommandEnabled(IDC_CHROME_TIPS, show_main_ui);
  command_updater_->UpdateCommandEnabled(IDC_CHROME_WHATS_NEW, show_main_ui);
#endif
  command_updater_->UpdateCommandEnabled(IDC_SHOW_APP_MENU, show_main_ui);
  command_updater_->UpdateCommandEnabled(IDC_SHOW_MANAGEMENT_PAGE, true);

  UpdateCommandsForProfiling();

#if !BUILDFLAG(IS_MAC)
  // Disable toggling into fullscreen mode if disallowed by pref.
  const bool fullscreen_enabled =
      is_fullscreen ||
      profile()->GetPrefs()->GetBoolean(prefs::kFullscreenAllowed);
#else
  const bool fullscreen_enabled = true;
#endif

  command_updater_->UpdateCommandEnabled(IDC_FULLSCREEN, fullscreen_enabled);
  command_updater_->UpdateCommandEnabled(IDC_TOGGLE_FULLSCREEN_TOOLBAR,
                                         fullscreen_enabled);

  if (auto* const fullscreen_action = FindAction(kActionFullscreen, browser_)) {
    const int string_id =
        is_fullscreen ? IDS_ACCNAME_EXIT_FULLSCREEN
                      : (fullscreen_enabled ? IDS_ACCNAME_FULLSCREEN
                                            : IDS_ACCNAME_FULLSCREEN_DISABLED);
    fullscreen_action->SetTooltipText(l10n_util::GetStringUTF16(string_id));
    fullscreen_action->SetAccessibleName(l10n_util::GetStringUTF16(string_id));
  }

  UpdateCommandsForBookmarkBar();
  UpdateCommandsForIncognitoAvailability();
  UpdateCommandsForHostedAppAvailability();
}

void BrowserCommandController::UpdateCommandsForHostedAppAvailability() {
  bool has_toolbar =
      browser_->GetType() == BrowserWindowInterface::Type::TYPE_NORMAL ||
      web_app::AppBrowserController::IsWebApp(browser_);
  if (BrowserWindowFullscreenController::From(browser_)
          ->ShouldHideUIForFullscreen()) {
    has_toolbar = false;
  }
  command_updater_->UpdateCommandEnabled(IDC_FOCUS_TOOLBAR, has_toolbar);
  command_updater_->UpdateCommandEnabled(IDC_FOCUS_NEXT_PANE, has_toolbar);
  command_updater_->UpdateCommandEnabled(IDC_FOCUS_PREVIOUS_PANE, has_toolbar);
  command_updater_->UpdateCommandEnabled(IDC_SHOW_APP_MENU, has_toolbar);
}

#if BUILDFLAG(IS_CHROMEOS)
namespace {

#if DCHECK_IS_ON()
// Makes sure that all commands that are not allowlisted are disabled. DCHECKs
// otherwise. Compiled only in debug mode.
void NonAllowlistedCommandsAreDisabled(const CommandUpdater* command_updater) {
  constexpr int kAllowlistedIds[] = {IDC_CUT, IDC_COPY, IDC_PASTE};

  // Go through all the command ids, skip the allowlisted ones.
  for (int id : command_updater->GetAllIds()) {
    if (std::ranges::contains(kAllowlistedIds, id)) {
      continue;
    }
    CHECK(!command_updater->IsCommandEnabled(id), base::NotFatalUntil::M162);
  }
}
#endif

}  // namespace

// TODO(crbug.com/438540029): Move most of logic for
// UpdateCommandsForLockedFullscreenMode to LockedStateController when
// migration is completed.
void BrowserCommandController::UpdateCommandsForLockedFullscreenMode() {
  bool is_locked_fullscreen =
      platform_util::IsBrowserLockedFullscreen(browser_);
  // Sanity check to make sure this function is called only on state change.
  // TODO(crbug.com/587953336): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK_NE(is_locked_fullscreen, is_locked_fullscreen_);
  if (is_locked_fullscreen == is_locked_fullscreen_) {
    return;
  }
  is_locked_fullscreen_ = is_locked_fullscreen;

  if (is_locked_fullscreen_) {
    command_updater_->DisableAllCommands();
    // Update the state of allowlisted commands:
    // IDC_CUT/IDC_COPY/IDC_PASTE,
    UpdateCommandsForContentRestrictionState();
    // TODO(crbug.com/41426009): Re-enable Find and Zoom in locked fullscreen.
    // All other commands will be disabled (there is an early return in their
    // corresponding UpdateCommandsFor* functions).
#if DCHECK_IS_ON()
    NonAllowlistedCommandsAreDisabled(command_updater_.get());
#endif
    // Enable commands that allow users to switch between tabs and find content
    // within a webpage if the webapp is locked for OnTask
    // (only relevant for non-web browser scenarios).
    if (IsLockedForOnTask(browser_)) {
      UpdateTabSwitchingCommandState();
      UpdateCommandsForFind();
    }
    if (auto* browser_window = window()) {
      browser_window->CloseTabSearchBubble();
    }
    if (auto* const action = FindAction(kActionSidePanelShowGlic, browser_)) {
      action->SetVisible(false);
    }
    if (auto* const toolbar_controller =
            glic::SelectionToolbarController::From(browser_)) {
      toolbar_controller->UpdateState();
    }
    if (auto* const entry_point_controller =
            lens::LensOverlayEntryPointController::From(browser_)) {
      entry_point_controller->UpdateEntryPointsState(
          /*hide_toolbar_entrypoint=*/true);
    }
    // The selection overlay isn't a glic instance, so close it here. Close any
    // open Lens sessions across all tabs as well.
    for (tabs::TabInterface* tab : *browser_->GetTabStripModel()) {
      if (auto* overlay = glic::SelectionOverlayController::FromTabWebContents(
              tab->GetContents());
          overlay && overlay->IsOverlayShowing()) {
        overlay->Close();
      }
      if (auto* lens_search_controller = LensSearchController::From(tab)) {
        lens_search_controller->CloseLensSync(
            lens::LensOverlayDismissalSource::kFullscreened);
      }
    }
    if (auto* contextual_tasks_controller =
            contextual_tasks::ContextualTasksPanelController::From(browser_)) {
      contextual_tasks_controller->CloseAllForLockedFullscreen();
    }
    if (auto* region_search_controller =
            lens::LensRegionSearchController::From(browser_)) {
      region_search_controller->CloseWithReason(
          views::Widget::ClosedReason::kLostFocus);
    }
    if (auto* service =
            glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile())) {
      service->CloseAllForLockedFullscreen();
    }
    // Closing a Glic panel in another window can shift focus away from the
    // locked window, so ensure the locked window remains active.
    if (auto* browser_window = browser_->GetWindow()) {
      browser_window->Activate();
    }
    if (auto* const action = FindAction(kActionTtcToolbar, browser_)) {
      action->SetVisible(false);
      action->SetEnabled(false);
    }
    // TTC sessions are per profile, so this also ends TTC in the profile's
    // other windows.
    if (auto* ttc_service = ttc::TtcKeyedService::Get(profile())) {
      ttc_service->EndSession();
    }
    if (auto* organizer_panel_controller =
            OrganizerPanelController::From(browser_)) {
      organizer_panel_controller->SetOrganizerVisible(false,
                                                      /*immediate=*/true);
    }
  } else {
    // Do an init call to re-initialize command state after the
    // DisableAllCommands.
    InitCommandState();
    if (auto* const entry_point_controller =
            lens::LensOverlayEntryPointController::From(browser_)) {
      entry_point_controller->UpdateEntryPointsState(
          /*hide_toolbar_entrypoint=*/true);
    }
    if (auto* const toolbar_controller =
            glic::SelectionToolbarController::From(browser_)) {
      toolbar_controller->UpdateState();
    }
  }
}

void BrowserCommandController::UpdateTabSwitchingCommandState() {
  if (IsInLockedFullscreenMode(/*allow_ontask=*/true)) {
    return;
  }

  command_updater_->UpdateCommandEnabled(IDC_SELECT_NEXT_TAB,
                                         is_tab_switching_enabled_);
  command_updater_->UpdateCommandEnabled(IDC_SELECT_PREVIOUS_TAB,
                                         is_tab_switching_enabled_);
  command_updater_->UpdateCommandEnabled(IDC_CYCLE_TO_NEXT_TAB,
                                         is_tab_switching_enabled_);
  command_updater_->UpdateCommandEnabled(IDC_CYCLE_TO_PREV_TAB,
                                         is_tab_switching_enabled_);
  command_updater_->UpdateCommandEnabled(IDC_SELECT_TAB_0,
                                         is_tab_switching_enabled_);
  command_updater_->UpdateCommandEnabled(IDC_SELECT_TAB_1,
                                         is_tab_switching_enabled_);
  command_updater_->UpdateCommandEnabled(IDC_SELECT_TAB_2,
                                         is_tab_switching_enabled_);
  command_updater_->UpdateCommandEnabled(IDC_SELECT_TAB_3,
                                         is_tab_switching_enabled_);
  command_updater_->UpdateCommandEnabled(IDC_SELECT_TAB_4,
                                         is_tab_switching_enabled_);
  command_updater_->UpdateCommandEnabled(IDC_SELECT_TAB_5,
                                         is_tab_switching_enabled_);
  command_updater_->UpdateCommandEnabled(IDC_SELECT_TAB_6,
                                         is_tab_switching_enabled_);
  command_updater_->UpdateCommandEnabled(IDC_SELECT_TAB_7,
                                         is_tab_switching_enabled_);
  command_updater_->UpdateCommandEnabled(IDC_SELECT_LAST_TAB,
                                         is_tab_switching_enabled_);
}

void BrowserCommandController::SetTabSwitchCommandsEnabled(bool enabled) {
  is_tab_switching_enabled_ = enabled;
  UpdateTabSwitchingCommandState();
}

void BrowserCommandController::OnTaskStateChanged() {
  CHECK(features::IsUseUnifiedLockedStateControllerEnabled());
  // While pinned (including extension locked fullscreen), all commands are
  // disabled by UpdateCommandsForLockedFullscreenMode() and must stay that way.
  if (IsInLockedFullscreenMode(/*allow_ontask=*/false)) {
    return;
  }
  // DevTools are unavailable throughout the OnTask lifecycle; this re-derives
  // the state for the unpinned (prepared / unlocked) transitions.
  const bool enabled = !IsLockedForOnTask(browser_);
  command_updater_->UpdateCommandEnabled(IDC_DEV_TOOLS, enabled);
  command_updater_->UpdateCommandEnabled(IDC_DEV_TOOLS_CONSOLE, enabled);
  command_updater_->UpdateCommandEnabled(IDC_DEV_TOOLS_DEVICES, enabled);
  command_updater_->UpdateCommandEnabled(IDC_DEV_TOOLS_INSPECT, enabled);
  command_updater_->UpdateCommandEnabled(IDC_DEV_TOOLS_TOGGLE, enabled);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

void BrowserCommandController::UpdatePrintingState() {
  if (IsInLockedFullscreenMode(/*allow_ontask=*/false)) {
    return;
  }

  command_updater_->UpdateCommandEnabled(IDC_PRINT, CanPrint(browser_));
#if BUILDFLAG(ENABLE_PRINTING)
  command_updater_->UpdateCommandEnabled(IDC_BASIC_PRINT,
                                         CanBasicPrint(browser_));
#endif
}

void BrowserCommandController::UpdateGlicState() {
  if (IsInLockedFullscreenMode(/*allow_ontask=*/false)) {
    return;
  }

  if (glic::GlicEnabling::IsEnabledByGlobalCriteria()) {
    auto* service =
        glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile());
    if (service) {
      bool glic_active = false;
      auto* instance = service->GetInstanceForActiveTab(browser_);
      if (instance) {
        glic_active = instance->IsActive();
      }
      command_updater_->UpdateCommandEnabled(
          IDC_OPEN_GLIC,
          glic::GlicEnabling::IsEnabledForProfile(profile()) && !glic_active);

      if (auto* const action = FindAction(kActionSidePanelShowGlic, browser_)) {
        action->SetVisible(glic::GlicEnabling::ShouldShowGlicButton(profile()));
      }
    }
  }
}

void BrowserCommandController::UpdateTtcState(ttc::ServiceState state) {
  if (IsInLockedFullscreenMode(/*allow_ontask=*/false)) {
    return;
  }

  command_updater_->UpdateCommandEnabled(
      IDC_SHOW_TTC_MENU, state == ttc::ServiceState::kSessionInactive);
  if (auto* const action = FindAction(kActionTtcToolbar, browser_)) {
    const bool available = state != ttc::ServiceState::kProfileIneligible;
    action->SetVisible(available);
    action->SetEnabled(available);
  }
}

void BrowserCommandController::UpdateSaveAsState() {
  if (IsInLockedFullscreenMode(/*allow_ontask=*/false)) {
    return;
  }

  command_updater_->UpdateCommandEnabled(IDC_SAVE_PAGE, CanSavePage(browser_));
}

void BrowserCommandController::UpdateReloadStopState(bool is_loading,
                                                     bool force) {
  // Skip command updates when in locked fullscreen mode unless the instance is
  // locked for OnTask (only relevant for non-web browser scenarios).
  // TODO(crbug.com/365146870): Remove once we consolidate locked fullscreen
  // with OnTask.
  if (IsInLockedFullscreenMode(/*allow_ontask=*/true)) {
    return;
  }

  window()->UpdateReloadStopState(is_loading, force);
  command_updater_->UpdateCommandEnabled(IDC_STOP, is_loading);
  UpdateCloseFindOrStop();
}

void BrowserCommandController::UpdateTabRestoreCommandState() {
  if (IsInLockedFullscreenMode(/*allow_ontask=*/false)) {
    return;
  }

  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(profile());
  // The command is enabled if the service hasn't loaded yet to trigger loading.
  // The command is updated once the load completes.
  command_updater_->UpdateCommandEnabled(
      IDC_RESTORE_TAB,
      tab_restore_service && (!tab_restore_service->IsLoaded() ||
                              !tab_restore_service->entries().empty()));
}

void BrowserCommandController::UpdateCheckedState(actions::ActionId action_id,
                                                  bool checked) {
  auto* const action = FindAction(action_id, browser_);
  CHECK(action);
  action->SetChecked(checked);
}

void BrowserCommandController::UpdateCommandsForFind() {
  if (IsInLockedFullscreenMode(/*allow_ontask=*/true)) {
    return;
  }

  TabStripModel* model = browser_->tab_strip_model();
  int active_index = model->active_index();
  bool is_actor_overlay_visible = false;

  // If the actor overlay is visible, we disable find and close it if it's open.
  if (base::FeatureList::IsEnabled(features::kGlicActorUi) &&
      features::kGlicActorUiOverlay.Get()) {
    if (BrowserView* browser_view =
            BrowserView::GetBrowserViewForBrowser(browser_)) {
      if (auto* active_container =
              browser_view->GetActiveContentsContainerView()) {
        if (active_container->actor_overlay_web_view()->GetVisible()) {
          is_actor_overlay_visible = true;
          if (CanCloseFind(browser_)) {
            CloseFind(browser_);
          }
        }
      }
    }
  }

  bool enabled =
      active_index != TabStripModel::kNoTab &&
      !model->IsTabBlocked(active_index) &&
      browser_->GetType() != BrowserWindowInterface::Type::TYPE_DEVTOOLS &&
      !is_actor_overlay_visible;

  command_updater_->UpdateCommandEnabled(IDC_FIND, enabled);
  command_updater_->UpdateCommandEnabled(IDC_FIND_NEXT, enabled);
  command_updater_->UpdateCommandEnabled(IDC_FIND_PREVIOUS, enabled);
}

void BrowserCommandController::UpdateCloseFindOrStop() {
  bool enabled = CanCloseFind(browser_) || IsCommandEnabled(IDC_STOP);
  command_updater_->UpdateCommandEnabled(IDC_CLOSE_FIND_OR_STOP, enabled);
}

void BrowserCommandController::UpdateCommandsForMediaRouter() {
  if (IsInLockedFullscreenMode(/*allow_ontask=*/false)) {
    return;
  }

  command_updater_->UpdateCommandEnabled(IDC_ROUTE_MEDIA,
                                         CanRouteMedia(browser_));
}

void BrowserCommandController::UpdateCommandsForTabKeyboardFocus(
    std::optional<int> target_index) {
  if (IsInLockedFullscreenMode(/*allow_ontask=*/false)) {
    return;
  }

  command_updater_->UpdateCommandEnabled(
      IDC_DUPLICATE_TARGET_TAB,
      browser_->GetType() != BrowserWindowInterface::Type::TYPE_APP &&
          browser_->GetType() != BrowserWindowInterface::Type::TYPE_APP_POPUP &&
          target_index.has_value() &&
          CanDuplicateTabAt(browser_, *target_index));
  const bool normal_window =
      browser_->GetType() == BrowserWindowInterface::Type::TYPE_NORMAL;
  command_updater_->UpdateCommandEnabled(
      IDC_MUTE_TARGET_SITE, normal_window && target_index.has_value());
  command_updater_->UpdateCommandEnabled(
      IDC_PIN_TARGET_TAB, normal_window && target_index.has_value());
  command_updater_->UpdateCommandEnabled(
      IDC_GROUP_TARGET_TAB, normal_window && target_index.has_value());
}

void BrowserCommandController::UpdateCommandsForWebContentsFocus() {
#if BUILDFLAG(IS_MAC)
  // On Mac, toggling caret browsing changes whether it's enabled or not
  // based on web contents focus.
  command_updater_->UpdateCommandEnabled(IDC_CARET_BROWSING_TOGGLE,
                                         CanToggleCaretBrowsing(browser_));
#endif  // BUILDFLAG(IS_MAC)
}

void BrowserCommandController::UpdateCommandsForTabStripStateChanged() {
  if (IsInLockedFullscreenMode(/*allow_ontask=*/false)) {
    // Keep tab management commands disabled when in locked fullscreen so users
    // cannot exit this mode. Only relevant for non-web browser scenarios.
    return;
  }

  const tabs::TabInterface* const active_tab =
      browser_->tab_strip_model()->GetActiveTab();
  // No commands are updated if there is not yet any selected tab.
  if (!active_tab) {
    return;
  }
  command_updater_->UpdateCommandEnabled(
      IDC_CLOSE_TAB,
      web_app::IsTabClosable(browser_->tab_strip_model(), active_tab));
  command_updater_->UpdateCommandEnabled(IDC_WINDOW_CLOSE_TABS_TO_RIGHT,
                                         CanCloseTabsToRight(browser_));
  command_updater_->UpdateCommandEnabled(IDC_WINDOW_CLOSE_OTHER_TABS,
                                         CanCloseOtherTabs(browser_));
  command_updater_->UpdateCommandEnabled(IDC_MOVE_TAB_TO_NEW_WINDOW,
                                         CanMoveActiveTabToNewWindow(browser_));
  command_updater_->UpdateCommandEnabled(
      IDC_NEW_SPLIT_TAB,
      browser_->GetType() == BrowserWindowInterface::Type::TYPE_NORMAL);
  command_updater_->UpdateCommandEnabled(IDC_GROUP_UNGROUPED_TABS,
                                         CanGroupAllUngroupedTabs(browser_));

  UpdateCommandsForBookmarkEditing();
}

void BrowserCommandController::UpdateCommandsForEnableGlicChanged() {
  if (IsInLockedFullscreenMode(/*allow_ontask=*/false)) {
    return;
  }

  command_updater_->UpdateCommandEnabled(
      IDC_OPEN_GLIC, glic::GlicEnabling::IsEnabledForProfile(profile()));

  if (glic::GlicEnabling::IsEnabledByGlobalCriteria()) {
    actions::ActionItem* const root_action_item =
        BrowserActions::From(browser_)->root_action_item();
    if (root_action_item) {
      if (auto* const action = actions::ActionManager::Get().FindAction(
              kActionSidePanelShowGlic, root_action_item)) {
        action->SetVisible(glic::GlicEnabling::ShouldShowGlicButton(profile()));
      }
    }
  }

  const bool show_skills_and_extensions =
      profile()->IsRegularProfile() &&
      skills::SkillsServiceFactory::IsSkillsEnabledForProfile(profile()) &&
      base::FeatureList::IsEnabled(features::kSkillsAndExtensionsAppMenu);
  if (auto* const action =
          FindAction(kActionSkillsAndExtensionsSubmenu, browser_)) {
    action->SetVisible(show_skills_and_extensions);
  }
  if (auto* const action = FindAction(kActionExtensionsSubmenu, browser_)) {
    action->SetVisible(!show_skills_and_extensions);
  }
  if (auto* const action = FindAction(kActionFindExtensions, browser_)) {
    action->SetVisible(!show_skills_and_extensions);
  }
}

void BrowserCommandController::UpdateCommandsForProfiling() {
  if (base::debug::IsProfilingSupported()) {
    command_updater_->UpdateCommandEnabled(IDC_PROFILING_ENABLED,
                                           IsShowingMainUI());
    UpdateCheckedState(kActionProfilingEnabled,
                       content::Profiling::BeingProfiled());
  }
}

void BrowserCommandController::UpdateCommandsForProfile() {
  if (IsInLockedFullscreenMode(/*allow_ontask=*/false)) {
    return;
  }

  if (profile()->IsIncognitoProfile() || profile()->IsGuestSession()) {
    return;
  }

  ProfileAttributesEntry* profile_attributes =
      (g_browser_process && g_browser_process->profile_manager())
          ? GetProfileAttributesFromProfile(profile())
          : nullptr;
  if (!profile_attributes) {
    return;
  }

  std::u16string accessible_name =
      GetProfileMenuDisplayName(profile_attributes);
  if (GetAvatarAiDecoration(profile()).show_decoration &&
      !accessible_name.empty()) {
    accessible_name = l10n_util::GetStringFUTF16(
        IDS_PROFILE_AVATAR_NAME_WITH_AI_MEMBERSHIP, accessible_name);
  }
  if (auto* const profile_action =
          FindAction(kActionProfileSubmenu, browser_)) {
    profile_action->SetAccessibleName(accessible_name);
  }
}

void BrowserCommandController::UpdateActionsForSharingHubPolicy() {
#if !BUILDFLAG(IS_CHROMEOS)
  // Update the visibility of the QR code generator, send tab to self, and copy
  // link actions based on the sharing hub policy. This matches the fact that
  // these actions' visibility in the app menu.
  const bool sharing_enabled =
      profile()->GetPrefs()->GetBoolean(prefs::kDesktopSharingHubEnabled);

  auto update_action_visibility =
      [this, &sharing_enabled](actions::ActionId action_id) {
        if (auto* action_item = FindAction(action_id, browser_)) {
          action_item->SetVisible(sharing_enabled);
        }
      };
  update_action_visibility(kActionQrCodeGenerator);
  update_action_visibility(kActionSendTabToSelf);
  update_action_visibility(kActionCopyUrl);
#endif  // !BUILDFLAG(IS_CHROMEOS)
}

void BrowserCommandController::UpdateQRCodeGeneratorActionEnabledState() {
  bool qr_code_generator_enabled = g_browser_process->local_state()->GetBoolean(
      prefs::kQRCodeGeneratorEnabled);
  if (auto* qr_code_action_item =
          FindAction(kActionQrCodeGenerator, browser_)) {
    qr_code_action_item->SetEnabled(qr_code_generator_enabled);
  }
}

bool BrowserCommandController::IsInLockedFullscreenMode(
    bool allow_ontask) const {
#if BUILDFLAG(IS_CHROMEOS)
  if (is_locked_fullscreen_) {
    if (allow_ontask && IsLockedForOnTask(browser_)) {
      return false;
    }
    return true;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)
  return false;
}

BrowserWindow* BrowserCommandController::window() {
  return BrowserWindow::FromBrowser(browser_);
}

Profile* BrowserCommandController::profile() {
  return browser_->GetProfile();
}

}  // namespace chrome
