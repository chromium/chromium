// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/other_device_tabs_sub_menu_model.h"

#include <cstddef>
#include <memory>
#include <type_traits>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/metrics/user_metrics_action.h"
#include "base/notreached.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sync/device_info_sync_service_factory.h"
#include "chrome/browser/sync/session_sync_service_factory.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/side_panel/side_panel_action_callback.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/tabs/recent_tabs_builder.h"
#include "chrome/browser/ui/tabs/remote_tabs_menu_util.h"
#include "chrome/browser/ui/toolbar/app_menu_model.h"
#include "chrome/browser/user_education/user_education_service.h"
#include "chrome/common/webui_url_constants.h"
#include "components/sync/base/features.h"
#include "components/sync_device_info/device_info_sync_service.h"
#include "components/sync_device_info/device_info_tracker.h"
#include "components/sync_sessions/session_sync_service.h"
#include "ui/actions/actions.h"
#include "ui/base/models/menu_model_delegate.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/window_open_disposition_utils.h"

OtherDeviceTabsSubMenuModel::OtherDeviceTabsSubMenuModel(
    BrowserWindowInterface* browser,
    LogMenuMetricsCallback log_menu_metrics_callback)
    : ui::SimpleMenuModel(this),
      browser_(browser),
      log_menu_metrics_callback_(std::move(log_menu_metrics_callback)),
      session_sync_service_(
          SessionSyncServiceFactory::GetForProfile(browser->GetProfile())),
      next_menu_id_(AppMenuModel::kMinOtherDeviceTabsCommandId) {
  CHECK(log_menu_metrics_callback_);
  CHECK(session_sync_service_);
  // Unretained is safe because `this` owns the subscription.
  foreign_session_updated_subscription_ =
      session_sync_service_->SubscribeToForeignSessionsChanged(
          base::BindRepeating(&OtherDeviceTabsSubMenuModel::Rebuild,
                              base::Unretained(this)));
  if (syncer::DeviceInfoSyncService* device_info_sync_service =
          DeviceInfoSyncServiceFactory::GetForProfile(browser->GetProfile())) {
    if (syncer::DeviceInfoTracker* device_info_tracker =
            device_info_sync_service->GetDeviceInfoTracker()) {
      device_info_tracker_observation_.Observe(device_info_tracker);
    }
  }
  Build();
}

OtherDeviceTabsSubMenuModel::~OtherDeviceTabsSubMenuModel() = default;

void OtherDeviceTabsSubMenuModel::ExecuteCommand(int command_id,
                                                 int event_flags) {}

void OtherDeviceTabsSubMenuModel::Build() {
  // Adds the tab row to `model`, binds its open callback, and fetches its
  // favicon.
  auto add_tab = [this](ui::SimpleMenuModel& model, const RecentTabItem& tab) {
    const int command_id = GetAndIncrementNextMenuID();
    model.AddItem(command_id, tab.title());
    const size_t index = model.GetItemCount() - 1;
    model.SetMayHaveMnemonicsAt(index, false);
    model.SetExecuteCallbackAt(
        index, base::BindRepeating(&OtherDeviceTabsSubMenuModel::OpenTab,
                                   base::Unretained(this), tab.session_tag(),
                                   tab.session_id()));
    remote_tabs_menu_util::AddRemoteTabFavicon(
        browser_->GetProfile(), favicon_weak_ptr_factory_.GetWeakPtr(), &model,
        command_id, tab.url());
  };

  // Populates device headers, open tabs, and separators ordered by recency.
  for (const RecentTabItem& item :
       RecentTabsBuilder::BuildOtherDeviceTabs(browser_)) {
    switch (item.type()) {
      case RecentTabItem::Type::kDivider:
        // Separator between sections.
        AddSeparator(ui::NORMAL_SEPARATOR);
        break;
      case RecentTabItem::Type::kHeader:
        // Non-interactive device name header.
        AddTitle(item.title());
        SetMayHaveMnemonicsAt(GetItemCount() - 1, false);
        break;
      case RecentTabItem::Type::kCommand:
        if (item.action_id() == kActionOtherDeviceTabsSyncHistory) {
          AddItemWithIcon(IDC_OTHER_DEVICE_TABS_SYNC_HISTORY, item.title(),
                          item.icon());
          SetExecuteCallbackAt(
              GetItemCount() - 1,
              base::BindRepeating(&OtherDeviceTabsSubMenuModel::SyncHistory,
                                  base::Unretained(this)));
        } else if (item.action_id() == kActionOtherDeviceTabsManageVisibility) {
          AddItemWithIcon(IDC_OTHER_DEVICE_TABS_MANAGE_VISIBILITY, item.title(),
                          item.icon());
          SetExecuteCallbackAt(
              GetItemCount() - 1,
              base::BindRepeating(
                  &OtherDeviceTabsSubMenuModel::ManageDeviceTabVisibility,
                  base::Unretained(this)));
        } else if (item.action_id() == kActionOtherDeviceTabsSignInOnPhone) {
          AddItemWithIcon(IDC_OTHER_DEVICE_TABS_SIGN_IN_ON_PHONE, item.title(),
                          item.icon());
          SetExecuteCallbackAt(
              GetItemCount() - 1,
              base::BindRepeating(&OtherDeviceTabsSubMenuModel::SignInOnPhone,
                                  base::Unretained(this)));
        } else if (item.action_id() ==
                   kActionSidePanelShowTabsFromOtherDevices) {
          AddItemWithIcon(IDC_SHOW_TABS_FROM_OTHER_DEVICES_SIDE_PANEL,
                          item.title(), item.icon());
          SetExecuteCallbackAt(
              GetItemCount() - 1,
              base::BindRepeating(&OtherDeviceTabsSubMenuModel::
                                      ShowTabsFromOtherDevicesSidePanel,
                                  base::Unretained(this)));
        } else {
          NOTREACHED();
        }
        break;
      case RecentTabItem::Type::kTab:
        add_tab(*this, item);
        break;
      case RecentTabItem::Type::kMoreTabs: {
        // Flyout with the device's tabs that don't fit inline.
        ui::SimpleMenuModel& more_tabs = *more_tabs_sub_menus_.emplace_back(
            std::make_unique<ui::SimpleMenuModel>(this));
        for (const RecentTabItem& tab : item.children()) {
          add_tab(more_tabs, tab);
        }
        AddSubMenuWithIcon(GetAndIncrementNextMenuID(), item.title(),
                           &more_tabs, item.icon());
        break;
      }
      default:
        NOTREACHED();
    }
  }
}

void OtherDeviceTabsSubMenuModel::OnDeviceInfoChange() {
  Rebuild();
}

void OtherDeviceTabsSubMenuModel::Rebuild() {
  Clear();
  more_tabs_sub_menus_.clear();
  favicon_weak_ptr_factory_.InvalidateWeakPtrs();
  next_menu_id_ = AppMenuModel::kMinOtherDeviceTabsCommandId;
  Build();
  if (ui::MenuModelDelegate* delegate = menu_model_delegate()) {
    delegate->OnMenuStructureChanged();
  }
}

void OtherDeviceTabsSubMenuModel::SyncHistory(int event_flags) {
  log_menu_metrics_callback_.Run(IDC_OTHER_DEVICE_TABS_SYNC_HISTORY);
  remote_tabs_menu_util::EnableHistorySyncFromOtherDeviceTabsMenu(
      browser_->GetProfile());
}

void OtherDeviceTabsSubMenuModel::ManageDeviceTabVisibility(int event_flags) {
  log_menu_metrics_callback_.Run(IDC_OTHER_DEVICE_TABS_MANAGE_VISIBILITY);
  chrome::ShowSettingsSubPage(browser_, chrome::kDeviceTabVisibilitySubPage);
}

void OtherDeviceTabsSubMenuModel::SignInOnPhone(int event_flags) {
  log_menu_metrics_callback_.Run(IDC_OTHER_DEVICE_TABS_SIGN_IN_ON_PHONE);
  remote_tabs_menu_util::OpenSignInOnPhoneFromOtherDeviceTabsMenu(browser_);
}

void OtherDeviceTabsSubMenuModel::ShowTabsFromOtherDevicesSidePanel(
    int event_flags) {
  log_menu_metrics_callback_.Run(IDC_SHOW_TABS_FROM_OTHER_DEVICES_SIDE_PANEL);
  actions::ActionInvocationContext context =
      actions::ActionInvocationContext::Builder()
          .SetProperty(
              kSidePanelOpenTriggerKey,
              static_cast<std::underlying_type_t<SidePanelOpenTrigger>>(
                  SidePanelOpenTrigger::kAppMenu))
          .Build();
  chrome::ExecuteCommandWithContext(
      browser_, IDC_SHOW_TABS_FROM_OTHER_DEVICES_SIDE_PANEL,
      std::move(context));
}

void OtherDeviceTabsSubMenuModel::OpenTab(const std::string& session_tag,
                                          SessionID tab_id,
                                          int event_flags) {
  log_menu_metrics_callback_.Run(IDC_OPEN_OTHER_DEVICE_TAB);
  UserEducationService::MaybeNotifyNewBadgeFeatureUsed(
      browser_->GetProfile(), syncer::kCrossDeviceTabsInAppMenu);

  // Restore the selected foreign tab using the window disposition derived
  // from event flags (e.g. foreground vs. background tab on middle-click).
  remote_tabs_menu_util::OpenForeignSessionTab(
      browser_, session_sync_service_->GetOpenTabsUIDelegate(), session_tag,
      tab_id,
      ui::DispositionFromEventFlags(
          event_flags, ui::mojom::WindowOpenDisposition::kNewForegroundTab),
      base::UserMetricsAction("WrenchMenu_OpenRecentTabFromDevice"));
}

int OtherDeviceTabsSubMenuModel::GetAndIncrementNextMenuID() {
  // Stagger command IDs across unbounded menu types to prevent collisions.
  const int current_id = next_menu_id_;
  next_menu_id_ += AppMenuModel::kNumUnboundedMenuTypes;
  return current_id;
}
