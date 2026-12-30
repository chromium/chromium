// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/side_panel/tabs_from_other_devices/tabs_from_other_devices_side_panel_coordinator.h"

#include <memory>

#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ref.h"
#include "base/notreached.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_util.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_scope.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/side_panel/side_panel_web_ui_view.h"
#include "chrome/browser/ui/views/side_panel/tabs_from_other_devices/tabs_from_other_devices_side_panel_metrics.h"
#include "chrome/browser/ui/webui/side_panel/tabs_from_other_devices/tabs_from_other_devices_side_panel_ui.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_wrapper.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "components/sync_sessions/session_sync_prefs.h"
#include "components/vector_icons/vector_icons.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/base/models/menu_model.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/ui_base_features.h"
#include "ui/base/window_open_disposition_utils.h"
#include "ui/color/color_id.h"
#include "ui/menus/simple_menu_model.h"

using SidePanelWebUIViewT_TabsFromOtherDevicesSidePanelUI =
    SidePanelWebUIViewT<TabsFromOtherDevicesSidePanelUI>;
BEGIN_TEMPLATE_METADATA(SidePanelWebUIViewT_TabsFromOtherDevicesSidePanelUI,
                        SidePanelWebUIViewT)
END_METADATA

namespace {
constexpr int kManageDevicesCommandId = 0;
constexpr int kTabVisibilityCommandId = 1;

// Self-delegating menu model so its lifetime does not depend on the coordinator
// during browser window teardown.
class SettingsMenuModel : public ui::SimpleMenuModel,
                          public ui::SimpleMenuModel::Delegate {
 public:
  SettingsMenuModel(BrowserWindowInterface* browser, Profile* profile)
      : ui::SimpleMenuModel(this),
        browser_(CHECK_DEREF(browser)),
        profile_(CHECK_DEREF(profile)) {}

  SettingsMenuModel(const SettingsMenuModel&) = delete;
  SettingsMenuModel& operator=(const SettingsMenuModel&) = delete;
  ~SettingsMenuModel() override = default;

  // ui::SimpleMenuModel::Delegate:
  void ExecuteCommand(int command_id, int event_flags) override {
    switch (command_id) {
      case kManageDevicesCommandId:
        send_tab_to_self::OpenManageDevicesPage(
            &profile_.get(),
            ui::DispositionFromEventFlags(
                event_flags,
                ui::mojom::WindowOpenDisposition::kNewForegroundTab));
        return;
      case kTabVisibilityCommandId:
        chrome::ShowSettingsSubPage(&browser_.get(),
                                    chrome::kDeviceTabVisibilitySubPage);
        return;
      default:
        NOTREACHED();
    }
  }

 private:
  const raw_ref<BrowserWindowInterface> browser_;
  const raw_ref<Profile> profile_;
};

std::unique_ptr<ui::MenuModel> CreateSettingsMenuModel(
    BrowserWindowInterface* browser,
    Profile* profile) {
  auto menu_model = std::make_unique<SettingsMenuModel>(browser, profile);
  menu_model->AddItemWithStringIdAndIcon(
      kManageDevicesCommandId,
      IDS_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_MANAGE_DEVICES,
      ui::ImageModel::FromVectorIcon(
          features::IsRoundedIconsEnabled() ? kDevicesIcon
                                            : kDevicesChromeRefreshOldIcon,
          ui::kColorMenuIcon, ui::SimpleMenuModel::kDefaultIconSize));
  menu_model->SetSecondaryLabel(
      menu_model->GetItemCount() - 1,
      l10n_util::GetStringUTF16(
          IDS_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_MANAGE_DEVICES_SUBTITLE));

  if (sync_sessions::SessionSyncPrefs::IsDeviceTabVisibilityEnabled()) {
    menu_model->AddItemWithStringIdAndIcon(
        kTabVisibilityCommandId,
        IDS_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_TAB_VISIBILITY,
        ui::ImageModel::FromVectorIcon(features::IsRoundedIconsEnabled()
                                           ? vector_icons::kVisibilityIcon
                                           : vector_icons::kVisibilityOldIcon,
                                       ui::kColorMenuIcon,
                                       ui::SimpleMenuModel::kDefaultIconSize));
    menu_model->SetSecondaryLabel(
        menu_model->GetItemCount() - 1,
        l10n_util::GetStringUTF16(
            IDS_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_TAB_VISIBILITY_SUBTITLE));
  }
  return menu_model;
}

std::unique_ptr<views::View> CreateTabsFromOtherDevicesWebView(
    BrowserWindowInterface* browser,
    Profile* profile,
    base::WeakPtr<TabsFromOtherDevicesSidePanelMetrics> metrics_recorder,
    SidePanelEntryScope& scope) {
  auto contents_wrapper =
      std::make_unique<WebUIContentsWrapperT<TabsFromOtherDevicesSidePanelUI>>(
          GURL(chrome::kChromeUITabsFromOtherDevicesSidePanelURL), profile,
          IDS_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_TITLE,
          /*esc_closes_ui=*/false,
          /*supports_draggable_regions=*/false);
  contents_wrapper->GetWebUIController()->SetBrowserWindowInterface(browser);
  contents_wrapper->GetWebUIController()->SetMetricsRecorder(metrics_recorder);

  return std::make_unique<SidePanelWebUIViewT<TabsFromOtherDevicesSidePanelUI>>(
      scope, base::RepeatingClosure(), base::RepeatingClosure(),
      std::move(contents_wrapper));
}
}  // namespace

DEFINE_USER_DATA(TabsFromOtherDevicesSidePanelCoordinator);

// static
TabsFromOtherDevicesSidePanelCoordinator*
TabsFromOtherDevicesSidePanelCoordinator::From(
    BrowserWindowInterface* browser) {
  return Get(browser->GetUnownedUserDataHost());
}

TabsFromOtherDevicesSidePanelCoordinator::
    TabsFromOtherDevicesSidePanelCoordinator(BrowserWindowInterface* browser,
                                             Profile* profile)
    : scoped_unowned_user_data_(browser->GetUnownedUserDataHost(), *this),
      browser_(CHECK_DEREF(browser)),
      profile_(CHECK_DEREF(profile)),
      metrics_recorder_(
          std::make_unique<TabsFromOtherDevicesSidePanelMetrics>()) {
  auto entry = std::make_unique<SidePanelEntry>(
      SidePanelEntry::Key(SidePanelEntry::Id::kTabsFromOtherDevices),
      base::BindRepeating(&CreateTabsFromOtherDevicesWebView, &browser_.get(),
                          &profile_.get(), metrics_recorder_->GetWeakPtr()),
      /*open_in_new_tab_url_callback=*/base::NullCallback(),
      base::BindRepeating(&CreateSettingsMenuModel, &browser_.get(),
                          &profile_.get()),
      /*default_content_width_callback=*/base::NullCallback());
  entry->set_header_menu_button_type(SidePanelHeaderMenuButtonType::kSettings);

  metrics_recorder_->Observe(entry.get());

  SidePanelRegistry::From(browser)->Register(std::move(entry));
}

TabsFromOtherDevicesSidePanelCoordinator::
    ~TabsFromOtherDevicesSidePanelCoordinator() = default;

// static
bool TabsFromOtherDevicesSidePanelCoordinator::IsSupported(Profile* profile) {
  // This side panel is not supported in incognito, guest, etc.
  return profile->IsRegularProfile() &&
         base::FeatureList::IsEnabled(features::kTabsFromOtherDevicesSidePanel);
}
