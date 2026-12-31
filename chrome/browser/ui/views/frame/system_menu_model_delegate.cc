// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/frame/system_menu_model_delegate.h"

#include <utility>

#include "base/containers/map_util.h"
#include "base/metrics/user_metrics.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/glic/browser_ui/glic_vector_icon_manager.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/resources/grit/glic_browser_resources.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/tab_strip_prefs.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_metrics.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/generated_resources.h"
#include "components/prefs/pref_service.h"
#include "components/sessions/core/tab_restore_service.h"
#include "skia/ext/image_operations.h"
#include "ui/base/accelerators/menu_label_accelerator_util.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/color/color_id.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_operations.h"
#include "ui/menus/simple_menu_model.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/ui/frame/desks/move_to_desks_menu_delegate.h"
#include "chromeos/ui/frame/desks/move_to_desks_menu_model.h"
#endif

#if BUILDFLAG(IS_LINUX)
#include "chrome/browser/ui/views/frame/browser_widget.h"
#include "chrome/common/pref_names.h"
#endif

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include "ui/aura/window.h"
#include "ui/aura/window_tree_host.h"
#endif  // BUILDFLAG(IS_WIN)

namespace {

bool IsAgentTogglePinCommand(int command_id) {
  return command_id >= IDC_AGENTS_TOGGLE_PIN_FIRST &&
         command_id <= IDC_AGENTS_TOGGLE_PIN_LAST;
}

ui::ImageModel GetAgentMenuIcon(const agents::Agent& agent) {
  constexpr int kIconSize = ui::SimpleMenuModel::kDefaultIconSize;
  if (agent.icon.IsVectorIcon()) {
    return ui::ImageModel::FromVectorIcon(
        *agent.icon.GetVectorIcon().vector_icon(), ui::kColorMenuIcon,
        kIconSize);
  }
  if (agent.icon.IsImage()) {
    gfx::ImageSkia image = agent.icon.GetImage().AsImageSkia();
    const gfx::Size target_size(kIconSize, kIconSize);
    if (!image.isNull() && image.size() != target_size) {
      image = gfx::ImageSkiaOperations::CreateResizedImage(
          image, skia::ImageOperations::RESIZE_BEST, target_size);
    }
    if (!image.isNull()) {
      return ui::ImageModel::FromImageSkia(image);
    }
  }
  return ui::ImageModel();
}

}  // namespace

SystemMenuModelDelegate::SystemMenuModelDelegate(
    ui::AcceleratorProvider* provider,
    BrowserWindowInterface* browser)
    : provider_(provider), browser_(browser) {}

SystemMenuModelDelegate::~SystemMenuModelDelegate() = default;

void SystemMenuModelDelegate::SetRootMenuModel(
    ui::SimpleMenuModel* root_menu_model) {
  root_menu_model_ = root_menu_model;
}

void SystemMenuModelDelegate::SetAgentsPinMenuConfig(
    base::flat_map<int, AgentPinMenuEntry> agent_pin_commands,
    bool has_agents_pin_submenu,
    bool has_glic_in_agents_menu) {
  agent_pin_commands_ = std::move(agent_pin_commands);
  has_agents_pin_submenu_ = has_agents_pin_submenu;
  has_glic_in_agents_menu_ = has_glic_in_agents_menu;
}

bool SystemMenuModelDelegate::TryExecuteCommand(int command_id) {
  PrefService* prefs = browser_->GetProfile()->GetPrefs();
  if (has_agents_pin_submenu_ && (command_id == IDC_AGENTS_PIN_ALL ||
                                  command_id == IDC_AGENTS_UNPIN_ALL)) {
    const bool pin = command_id == IDC_AGENTS_PIN_ALL;
    if (has_glic_in_agents_menu_ &&
        glic::GlicEnabling::IsEnabledForProfile(browser_->GetProfile())) {
      prefs->SetBoolean(glic::prefs::kGlicPinnedToTabstrip, pin);
    }
    if (const agents::AgentService* service =
            agents::AgentServiceFactory::GetForProfile(
                browser_->GetProfile())) {
      for (const agents::Agent& agent : service->agents()) {
        agents::prefs::SetAgentPinned(prefs, agent.extension_id, pin);
      }
    }
    return true;
  }
  if (const AgentPinMenuEntry* entry =
          base::FindOrNull(agent_pin_commands_, command_id)) {
    if (const agents::AgentService* service =
            agents::AgentServiceFactory::GetForProfile(browser_->GetProfile());
        service && service->GetAgent(entry->extension_id)) {
      agents::prefs::ToggleAgentPinned(prefs, entry->extension_id);
    }
    return true;
  }
  return false;
}

bool SystemMenuModelDelegate::IsCommandIdChecked(int command_id) const {
#if BUILDFLAG(IS_LINUX)
  if (command_id == IDC_USE_SYSTEM_TITLE_BAR) {
    PrefService* prefs = browser_->GetProfile()->GetPrefs();
    return !prefs->GetBoolean(prefs::kUseCustomChromeFrame);
  }
#endif
  return false;
}

bool SystemMenuModelDelegate::IsCommandIdEnabled(int command_id) const {
#if BUILDFLAG(IS_LINUX)
  if (command_id == IDC_USE_SYSTEM_TITLE_BAR &&
      browser_->GetProfile()->GetPrefs()->IsManagedPreference(
          prefs::kUseCustomChromeFrame)) {
    return false;
  }
#endif
#if BUILDFLAG(IS_CHROMEOS)
  if (command_id == chromeos::MoveToDesksMenuModel::kMenuCommandId) {
    return chromeos::MoveToDesksMenuDelegate::ShouldShowMoveToDesksMenu();
  }
#endif
  // Disable the glic toggle pin if it is showing and glic is not enabled.
  if (command_id == IDC_GLIC_TOGGLE_PIN) {
    return glic::GlicEnabling::IsEnabledForProfile(browser_->GetProfile());
  }
  if (command_id == IDC_AGENTS_PIN_SUBMENU) {
    return has_agents_pin_submenu_;
  }
  if (command_id == IDC_AGENTS_PIN_ALL) {
    return has_agents_pin_submenu_ &&
           HasAnyAgentWithPinnedState(/*pinned=*/false);
  }
  if (command_id == IDC_AGENTS_UNPIN_ALL) {
    return has_agents_pin_submenu_ &&
           HasAnyAgentWithPinnedState(/*pinned=*/true);
  }
  if (IsAgentTogglePinCommand(command_id)) {
    return HasAgentForCommandId(command_id);
  }

#if BUILDFLAG(IS_WIN)
  if (features::IsMenuSimplificationEnabled()) {
    BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser_);
    if (browser_view) {
      switch (command_id) {
        case IDC_RESTORE_WINDOW:
          return browser_view->IsMaximized() || browser_view->IsMinimized();
        case IDC_MOVE_WINDOW:
          return !browser_view->IsMaximized();
        case IDC_SIZE_WINDOW:
          return !browser_view->IsMaximized() && browser_view->CanResize();
        case IDC_MINIMIZE_WINDOW:
          return browser_view->CanMinimize();
        case IDC_MAXIMIZE_WINDOW:
          return !browser_view->IsMaximized() && browser_view->CanMaximize();
      }
    }
  }
#endif  // BUILDFLAG(IS_WIN)

  return chrome::IsCommandEnabled(browser_, command_id);
}

bool SystemMenuModelDelegate::IsCommandIdVisible(int command_id) const {
#if BUILDFLAG(IS_LINUX)
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser_);
  const ui::WindowManagerCapabilities wm_capabilities =
      browser_view && browser_view->browser_widget()
          ? browser_view->browser_widget()->wm_capabilities()
          : ui::WindowManagerCapabilities();
  bool is_maximized = browser_->GetWindow()->IsMaximized();
  switch (command_id) {
    case IDC_MINIMIZE_WINDOW:
      return wm_capabilities.minimize;
    case IDC_MAXIMIZE_WINDOW:
      return !is_maximized && wm_capabilities.maximize;
    case IDC_RESTORE_WINDOW:
      return is_maximized && wm_capabilities.maximize;
  }
#endif
#if BUILDFLAG(IS_CHROMEOS)
  if (command_id == chromeos::MoveToDesksMenuModel::kMenuCommandId) {
    return chromeos::MoveToDesksMenuDelegate::ShouldShowMoveToDesksMenu();
  }
#endif
  if (command_id == IDC_GLIC_TOGGLE_PIN) {
    return glic::GlicEnabling::IsEnabledForProfile(browser_->GetProfile());
  }
  if (command_id == IDC_AGENTS_PIN_SUBMENU ||
      command_id == IDC_AGENTS_PIN_ALL || command_id == IDC_AGENTS_UNPIN_ALL) {
    return has_agents_pin_submenu_;
  }
  if (IsAgentTogglePinCommand(command_id)) {
    return HasAgentForCommandId(command_id);
  }

  if (command_id == IDC_TAB_SCROLL_BUTTONS_TOGGLE_PIN) {
    if (base::FeatureList::IsEnabled(tabs::kTabStripUnification)) {
      return !BrowserView::GetBrowserViewForBrowser(browser_)
                  ->ShouldDrawVerticalTabStrip();
    }
    return false;
  }
  return true;
}

bool SystemMenuModelDelegate::GetAcceleratorForCommandId(
    int command_id,
    ui::Accelerator* accelerator) const {
  return provider_->GetAcceleratorForCommandId(command_id, accelerator);
}

bool SystemMenuModelDelegate::IsItemForCommandIdDynamic(int command_id) const {
  if (agent_pin_commands_.contains(command_id)) {
    return true;
  }
  return std::set{IDC_RESTORE_TAB,
                  IDC_TAB_SEARCH_TOGGLE_PIN,
                  IDC_GLIC_TOGGLE_PIN,
                  IDC_TOGGLE_VERTICAL_TABS,
                  IDC_TOGGLE_VERTICAL_TABS_COLLAPSE,
                  IDC_TOGGLE_VERTICAL_TABS_EXPAND_ON_HOVER,
                  IDC_TAB_SCROLL_BUTTONS_TOGGLE_PIN}
      .contains(command_id);
}

std::u16string SystemMenuModelDelegate::GetLabelForCommandId(
    int command_id) const {
  CHECK(IsItemForCommandIdDynamic(command_id), base::NotFatalUntil::M162);

  int string_id;
  switch (command_id) {
    case IDC_RESTORE_TAB:
#if BUILDFLAG(IS_MAC)
      string_id = IDS_REOPEN_CLOSED_TABS_MAC;
      if (IsCommandIdEnabled(command_id)) {
        sessions::TabRestoreService* trs =
            TabRestoreServiceFactory::GetForProfile(browser_->GetProfile());
        CHECK(trs, base::NotFatalUntil::M162);
        trs->LoadTabsFromLastSession();
        if (!trs->entries().empty()) {
          switch (trs->entries().front()->type) {
            case sessions::tab_restore::Type::WINDOW:
              string_id = IDS_REOPEN_WINDOW_MAC;
              break;
            case sessions::tab_restore::Type::GROUP:
              string_id = IDS_REOPEN_GROUP_MAC;
              break;
            case sessions::tab_restore::Type::SPLIT:
              string_id = IDS_REOPEN_SPLIT_MAC;
              break;
            case sessions::tab_restore::Type::TAB:
              break;
          }
        }
      }
#else
      string_id = IDS_RESTORE_TAB;
      if (IsCommandIdEnabled(command_id)) {
        sessions::TabRestoreService* trs =
            TabRestoreServiceFactory::GetForProfile(browser_->GetProfile());
        CHECK(trs, base::NotFatalUntil::M162);
        trs->LoadTabsFromLastSession();
        if (!trs->entries().empty()) {
          switch (trs->entries().front()->type) {
            case sessions::tab_restore::Type::WINDOW:
              string_id = IDS_REOPEN_WINDOW;
              break;
            case sessions::tab_restore::Type::GROUP:
              string_id = IDS_REOPEN_GROUP;
              break;
            case sessions::tab_restore::Type::SPLIT:
              string_id = IDS_REOPEN_SPLIT;
              break;
            case sessions::tab_restore::Type::TAB:
              break;
          }
        }
      }
#endif
      break;
    case IDC_TOGGLE_VERTICAL_TABS: {
      auto* controller = tabs::VerticalTabStripStateController::From(browser_);
      CHECK(controller);
#if BUILDFLAG(IS_MAC)
      string_id = controller->ShouldDisplayVerticalTabs()
                      ? IDS_SWITCH_TO_HORIZONTAL_TAB_MAC
                      : IDS_SWITCH_TO_VERTICAL_TAB_MAC;
#else
      string_id = controller->ShouldDisplayVerticalTabs()
                      ? IDS_SWITCH_TO_HORIZONTAL_TAB
                      : IDS_SWITCH_TO_VERTICAL_TAB;
#endif
      break;
    }
    case IDC_TOGGLE_VERTICAL_TABS_COLLAPSE: {
      auto* controller = tabs::VerticalTabStripStateController::From(browser_);
      CHECK(controller);
      string_id = controller->IsCollapsed() ? IDS_EXPAND_VERTICAL_TABS
                                            : IDS_COLLAPSE_VERTICAL_TABS;
      break;
    }
    case IDC_TOGGLE_VERTICAL_TABS_EXPAND_ON_HOVER: {
      auto* controller = tabs::VerticalTabStripStateController::From(browser_);
      CHECK(controller);
      string_id = controller->IsExpandOnHoverEnabled()
                      ? IDS_VERTICAL_TABS_DISABLE_EXPAND_ON_HOVER
                      : IDS_VERTICAL_TABS_ENABLE_EXPAND_ON_HOVER;
      break;
    }
    case IDC_TAB_SEARCH_TOGGLE_PIN:
      string_id = browser_->GetProfile()->GetPrefs()->GetBoolean(
                      prefs::kTabSearchPinnedToTabstrip)
                      ? IDS_TAB_STRIP_UNPIN_TAB_SEARCH
                      : IDS_TAB_STRIP_PIN_TAB_SEARCH;
      break;
    case IDC_GLIC_TOGGLE_PIN:
      string_id = browser_->GetProfile()->GetPrefs()->GetBoolean(
                      glic::prefs::kGlicPinnedToTabstrip)
                      ? IDS_GLIC_UNPIN
                      : IDS_GLIC_PIN;
      break;
    case IDC_TAB_SCROLL_BUTTONS_TOGGLE_PIN:
      string_id = browser_->GetProfile()->GetPrefs()->GetBoolean(
                      prefs::kTabScrollButtonsPinnedToTabstrip)
                      ? IDS_TAB_SCROLL_UNPIN_BUTTONS_SYSTEM_MENU
                      : IDS_TAB_SCROLL_PIN_BUTTONS_SYSTEM_MENU;
      break;
    default:
      if (const AgentPinMenuEntry* entry =
              base::FindOrNull(agent_pin_commands_, command_id)) {
        const agents::AgentService* service =
            agents::AgentServiceFactory::GetForProfile(browser_->GetProfile());
        const agents::Agent* agent =
            service ? service->GetAgent(entry->extension_id) : nullptr;
        const std::u16string title =
            ui::EscapeMenuLabelAmpersands(agent ? agent->title : entry->title);
        const bool is_pinned = agents::prefs::IsAgentPinned(
            browser_->GetProfile()->GetPrefs(), entry->extension_id);
        return l10n_util::GetStringFUTF16(
            is_pinned ? IDS_SYSTEM_MENU_UNPIN_AGENT : IDS_SYSTEM_MENU_PIN_AGENT,
            title);
      }
      NOTREACHED();
  }
  return l10n_util::GetStringUTF16(string_id);
}

ui::ImageModel SystemMenuModelDelegate::GetIconForCommandId(
    int command_id) const {
  if (!has_agents_pin_submenu_) {
    return ui::ImageModel();
  }
  if (command_id == IDC_GLIC_TOGGLE_PIN) {
    return ui::ImageModel::FromVectorIcon(
        glic::GlicVectorIconManager::GetVectorIcon(IDR_GLIC_BUTTON_VECTOR_ICON),
        ui::kColorMenuIcon, ui::SimpleMenuModel::kDefaultIconSize);
  }
  if (const AgentPinMenuEntry* entry =
          base::FindOrNull(agent_pin_commands_, command_id)) {
    const agents::AgentService* service =
        agents::AgentServiceFactory::GetForProfile(browser_->GetProfile());
    if (const agents::Agent* agent =
            service ? service->GetAgent(entry->extension_id) : nullptr) {
      return GetAgentMenuIcon(*agent);
    }
  }
  return ui::ImageModel();
}

void SystemMenuModelDelegate::ExecuteCommand(int command_id, int event_flags) {
  if (TryExecuteCommand(command_id)) {
    return;
  }
  switch (command_id) {
    case IDC_BOOKMARK_ALL_TABS:
      base::RecordAction(
          base::UserMetricsAction("SystemContextMenu_BookmarkAllTabs"));
      break;
    case IDC_NEW_TAB:
      base::RecordAction(base::UserMetricsAction("SystemContextMenu_NewTab"));
      break;
    case IDC_RESTORE_TAB:
      base::RecordAction(
          base::UserMetricsAction("SystemContextMenu_RestoreTab"));
      break;
    case IDC_GROUP_UNGROUPED_TABS:
      base::RecordAction(
          base::UserMetricsAction("SystemContextMenu_GroupAllTabs"));
      break;
    case IDC_NAME_WINDOW:
      base::RecordAction(
          base::UserMetricsAction("SystemContextMenu_NameWindow"));
      break;
    case IDC_TOGGLE_VERTICAL_TABS: {
      auto* controller = tabs::VerticalTabStripStateController::From(browser_);
      if (controller) {
        const bool is_vertical = !controller->ShouldDisplayVerticalTabs();
        tabs::RecordVerticalTabStripModeChanged(
            is_vertical, tabs::VerticalTabStripEntryPoint::kSystemContextMenu);
      }
      break;
    }
    case IDC_TOGGLE_VERTICAL_TABS_COLLAPSE: {
      auto* controller = tabs::VerticalTabStripStateController::From(browser_);
      if (controller) {
        const bool collapse = controller->GetCollapseState() ==
                              tabs::VerticalTabStripCollapseState::kExpanded;
        base::RecordAction(base::UserMetricsAction(
            collapse ? "VerticalTabs_TabStrip_ContextMenuToggleCollapsed"
                     : "VerticalTabs_TabStrip_ContextMenuToggleUncollapsed"));
      }
      break;
    }
    case IDC_TAB_SEARCH_TOGGLE_PIN: {
      PrefService* prefs = browser_->GetProfile()->GetPrefs();
      const bool is_pinned =
          prefs->GetBoolean(prefs::kTabSearchPinnedToTabstrip);
      base::RecordAction(base::UserMetricsAction(
          is_pinned ? "SystemContextMenu_TabSearch_Unpinned"
                    : "SystemContextMenu_TabSearch_Pinned"));
      break;
    }
    case IDC_TAB_SCROLL_BUTTONS_TOGGLE_PIN: {
      PrefService* prefs = browser_->GetProfile()->GetPrefs();
      const bool is_pinned =
          prefs->GetBoolean(prefs::kTabScrollButtonsPinnedToTabstrip);
      base::RecordAction(base::UserMetricsAction(
          is_pinned ? "SystemContextMenu_TabScrollButtons_Unpinned"
                    : "SystemContextMenu_TabScrollButtons_Pinned"));
      break;
    }
  }
  chrome::ExecuteCommand(browser_, command_id);
}

void SystemMenuModelDelegate::OnMenuWillShow(ui::SimpleMenuModel* source) {
  if (root_menu_model_ && source != root_menu_model_) {
    return;
  }
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser_);
  CHECK(browser_view);
  CHECK(browser_view->tab_strip_view());
  expand_on_hover_lock_ = browser_view->tab_strip_view()->GetExpandOnHoverLock(
      ExpandOnHoverLockType::kKeepCurrentState);
}

void SystemMenuModelDelegate::MenuClosed(ui::SimpleMenuModel* source) {
  if (root_menu_model_ && source != root_menu_model_) {
    return;
  }
  expand_on_hover_lock_.reset();
}

bool SystemMenuModelDelegate::HasAgentForCommandId(int command_id) const {
  const AgentPinMenuEntry* entry =
      base::FindOrNull(agent_pin_commands_, command_id);
  if (!entry) {
    return false;
  }
  const agents::AgentService* service =
      agents::AgentServiceFactory::GetForProfile(browser_->GetProfile());
  return service && service->GetAgent(entry->extension_id) != nullptr;
}

bool SystemMenuModelDelegate::HasAnyAgentWithPinnedState(bool pinned) const {
  const PrefService* prefs = browser_->GetProfile()->GetPrefs();
  if (has_glic_in_agents_menu_ &&
      glic::GlicEnabling::IsEnabledForProfile(browser_->GetProfile()) &&
      prefs->GetBoolean(glic::prefs::kGlicPinnedToTabstrip) == pinned) {
    return true;
  }
  if (const agents::AgentService* service =
          agents::AgentServiceFactory::GetForProfile(browser_->GetProfile())) {
    for (const agents::Agent& agent : service->agents()) {
      if (agents::prefs::IsAgentPinned(prefs, agent.extension_id) == pinned) {
        return true;
      }
    }
  }
  return false;
}
