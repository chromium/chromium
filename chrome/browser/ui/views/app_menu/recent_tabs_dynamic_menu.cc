// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/app_menu/recent_tabs_dynamic_menu.h"

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "chrome/browser/favicon/favicon_service_factory.h"
#include "chrome/browser/favicon/history_ui_favicon_request_handler_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/sync/device_info_sync_service_factory.h"
#include "chrome/browser/sync/session_sync_service_factory.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/actions/chrome_action_properties.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_live_tab_context.h"
#include "chrome/browser/ui/browser_tabrestore.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/tabs/pick_up_cuj_controller.h"
#include "chrome/browser/ui/tabs/recent_tabs_builder.h"
#include "chrome/browser/ui/tabs/recent_tabs_sub_menu_model.h"
#include "chrome/browser/ui/tabs/remote_tabs_menu_util.h"
#include "chrome/browser/ui/views/app_menu/app_menu_action_item.h"
#include "chrome/browser/user_education/user_education_service.h"
#include "components/favicon/core/favicon_service.h"
#include "components/favicon/core/history_ui_favicon_request_handler.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/sessions/core/live_tab_context.h"
#include "components/sessions/core/session_id.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/sync/base/features.h"
#include "components/sync_device_info/device_info_sync_service.h"
#include "components/sync_device_info/device_info_tracker.h"
#include "components/sync_sessions/open_tabs_ui_delegate.h"
#include "components/sync_sessions/session_sync_service.h"
#include "ui/actions/actions.h"
#include "ui/base/accelerators/menu_label_accelerator_util.h"
#include "ui/base/class_property.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/color/color_id.h"
#include "url/gurl.h"

DEFINE_UI_CLASS_PROPERTY_TYPE(GURL*)

namespace {

DEFINE_OWNED_UI_CLASS_PROPERTY_KEY(GURL, kRecentTabUrlKey)

bool MayHaveMnemonics(const RecentTabItem& item) {
  if (item.type() == RecentTabItem::Type::kCommand) {
    return true;
  }
  // The "Restore split view" action uses Type::kSplit for metrics tracking,
  // but acts as a command item that allows mnemonics.
  if (item.type() == RecentTabItem::Type::kSplit && item.children().empty()) {
    return true;
  }
  return false;
}

}  // namespace

RecentTabsDynamicMenu::RecentTabsDynamicMenu(
    BrowserWindowInterface* browser,
    AppMenuDragAndDropDelegate::Host* host)
    : browser_window_interface_(browser), host_(host) {
  CHECK(host_);
}

RecentTabsDynamicMenu::~RecentTabsDynamicMenu() = default;

// static
const GURL* RecentTabsDynamicMenu::GetTabUrl(
    const actions::BaseAction* action) {
  return action ? action->GetProperty(kRecentTabUrlKey) : nullptr;
}

void RecentTabsDynamicMenu::BuildRecentTabsActions(
    actions::BaseAction* parent_item) {
  if (!parent_item || !browser_window_interface_) {
    return;
  }
  cancelable_task_tracker_.TryCancelAll();
  parent_item->ResetActionList();
  // Recent tabs items (including the omission of tabs from other devices when
  // syncer::kCrossDeviceTabsInAppMenu is enabled) are constructed by
  // RecentTabsBuilder.
  CreateRecentTabsAction(
      parent_item,
      RecentTabsBuilder::BuildRecentTabs(
          browser_window_interface_->GetProfile(), browser_window_interface_),
      /*supports_middle_click=*/false);
}

void RecentTabsDynamicMenu::BuildOtherDeviceTabsActions(
    actions::BaseAction* parent_item) {
  if (!foreign_session_updated_subscription_) {
    if (sync_sessions::SessionSyncService* service =
            SessionSyncServiceFactory::GetForProfile(
                browser_window_interface_->GetProfile())) {
      // Unretained is safe because `host_` outlives `this`, which owns the
      // subscription.
      foreign_session_updated_subscription_ =
          service->SubscribeToForeignSessionsChanged(base::BindRepeating(
              &AppMenuDragAndDropDelegate::Host::RebuildSubmenu,
              base::Unretained(host_.get()), kActionOtherDeviceTabsSubmenu));
    }
  }
  if (!device_info_tracker_observation_.IsObserving()) {
    if (syncer::DeviceInfoSyncService* device_info_sync_service =
            DeviceInfoSyncServiceFactory::GetForProfile(
                browser_window_interface_->GetProfile())) {
      if (syncer::DeviceInfoTracker* device_info_tracker =
              device_info_sync_service->GetDeviceInfoTracker()) {
        device_info_tracker_observation_.Observe(device_info_tracker);
      }
    }
  }
  parent_item->ResetActionList();
  // Populate device headers, open tabs, and dividers ordered by recency.
  CreateRecentTabsAction(parent_item,
                         RecentTabsBuilder::BuildOtherDeviceTabs(
                             browser_window_interface_->GetProfile()),
                         /*supports_middle_click=*/true);
}

void RecentTabsDynamicMenu::OnDeviceInfoChange() {
  host_->RebuildSubmenu(kActionOtherDeviceTabsSubmenu);
}

void RecentTabsDynamicMenu::ExecuteRecentTab(
    const RecentTabItem& recent_item,
    actions::ActionItem* item,
    actions::ActionInvocationContext context) {
  ui::mojom::WindowOpenDisposition disposition =
      context.GetProperty(chrome::kDispositionKey);
  if (disposition == ui::mojom::WindowOpenDisposition::kCurrentTab ||
      disposition == ui::mojom::WindowOpenDisposition::kUnknown) {
    disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  }
  if (recent_item.is_local()) {
    base::RecordAction(
        base::UserMetricsAction("WrenchMenu_OpenRecentTabFromLocal"));
    ExecuteRestoreEntry(recent_item.session_id(), disposition);
  } else {
    // With the flag on, History omits remote tabs, so this only runs from
    // Other device tabs.
    UserEducationService::MaybeNotifyNewBadgeFeatureUsed(
        browser_window_interface_->GetProfile(),
        syncer::kCrossDeviceTabsInAppMenu);
    sync_sessions::SessionSyncService* session_sync_service =
        SessionSyncServiceFactory::GetForProfile(
            browser_window_interface_->GetProfile());
    sync_sessions::OpenTabsUIDelegate* open_tabs =
        session_sync_service ? session_sync_service->GetOpenTabsUIDelegate()
                             : nullptr;
    remote_tabs_menu_util::OpenForeignSessionTab(
        browser_window_interface_, open_tabs, recent_item.session_tag(),
        recent_item.session_id(), disposition,
        base::UserMetricsAction("WrenchMenu_OpenRecentTabFromDevice"));
  }
}

void RecentTabsDynamicMenu::ExecuteRestoreEntry(
    SessionID id,
    ui::mojom::WindowOpenDisposition disposition) {
  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(
          browser_window_interface_->GetProfile());
  if (!service) {
    return;
  }
  sessions::LiveTabContext* live_context =
      BrowserLiveTabContext::From(browser_window_interface_);
  if (!live_context) {
    return;
  }
  chrome::NotifyRestoredPickUpRevisit(
      PickUpCujController::EntryPoint::kRecentTabs,
      service->RestoreEntryById(live_context, id, disposition));
}

void RecentTabsDynamicMenu::ExecuteRecentSplit(
    const RecentTabItem& recent_item,
    actions::ActionItem* item,
    actions::ActionInvocationContext context) {
  switch (recent_item.type()) {
    case RecentTabItem::Type::kWindow:
      base::RecordAction(
          base::UserMetricsAction("WrenchMenu_OpenRecentWindow"));
      break;
    case RecentTabItem::Type::kGroup:
      base::RecordAction(base::UserMetricsAction("WrenchMenu_OpenRecentGroup"));
      break;
    case RecentTabItem::Type::kSplit:
      base::RecordAction(base::UserMetricsAction("WrenchMenu_OpenRecentSplit"));
      break;
    default:
      break;
  }
  ui::mojom::WindowOpenDisposition disposition =
      context.GetProperty(chrome::kDispositionKey);
  if (disposition == ui::mojom::WindowOpenDisposition::kCurrentTab ||
      disposition == ui::mojom::WindowOpenDisposition::kUnknown) {
    disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  }
  ExecuteRestoreEntry(recent_item.session_id(), disposition);
}

actions::ActionItem::InvokeActionCallback
RecentTabsDynamicMenu::GetInvokeCallback(RecentTabItem recent_item) {
  switch (recent_item.type()) {
    case RecentTabItem::Type::kCommand: {
      if (recent_item.session_id().is_valid()) {
        return base::BindRepeating(&RecentTabsDynamicMenu::ExecuteRecentSplit,
                                   base::Unretained(this), recent_item);
      }
      break;
    }

    case RecentTabItem::Type::kTab: {
      return base::BindRepeating(&RecentTabsDynamicMenu::ExecuteRecentTab,
                                 base::Unretained(this), recent_item);
    }

    case RecentTabItem::Type::kWindow:
    case RecentTabItem::Type::kGroup:
    case RecentTabItem::Type::kSplit: {
      return base::BindRepeating(&RecentTabsDynamicMenu::ExecuteRecentSplit,
                                 base::Unretained(this), recent_item);
    }

    case RecentTabItem::Type::kHeader:
    case RecentTabItem::Type::kDevice:
    case RecentTabItem::Type::kDivider:
    case RecentTabItem::Type::kMoreTabs:
      break;
  }
  return base::DoNothing();
}

void RecentTabsDynamicMenu::CreateRecentTabsActionForTesting(
    actions::BaseAction* parent_item,
    const std::vector<RecentTabItem>& recent_tabs,
    bool supports_middle_click) {
  CreateRecentTabsAction(parent_item, recent_tabs, supports_middle_click);
}

void RecentTabsDynamicMenu::CreateRecentTabsAction(
    actions::BaseAction* parent_item,
    const std::vector<RecentTabItem>& recent_tabs,
    bool supports_middle_click) {
  if (!parent_item || recent_tabs.empty()) {
    return;
  }

  for (const auto& recent_tab : recent_tabs) {
    if (recent_tab.type() == RecentTabItem::Type::kDivider) {
      parent_item->AddChild(AppMenuActionItem::CreateDivider());
      continue;
    }

    const std::u16string title =
        MayHaveMnemonics(recent_tab)
            ? recent_tab.title()
            : ui::EscapeMenuLabelAmpersands(recent_tab.title());

    std::unique_ptr<actions::BaseAction> action_item;
    if (recent_tab.type() == RecentTabItem::Type::kHeader) {
      action_item = AppMenuActionItem::CreateHeader(title);
    } else {
      if (recent_tab.action_id().has_value()) {
        action_item = AppMenuActionItem::CreateIndirect(
            recent_tab.action_id().value(),
            BrowserActions::From(browser_window_interface_)->root_action_item(),
            {.container_color = ui::kColorMenuBackground,
             .text_override =
                 title.empty() ? std::nullopt : std::make_optional(title),
             .icon_override = recent_tab.icon().IsEmpty()
                                  ? std::nullopt
                                  : std::make_optional(recent_tab.icon())});
      } else {
        auto builder = actions::ActionItem::Builder();
        builder.SetText(title)
            .SetImage(recent_tab.icon())
            .SetEnabled(recent_tab.enabled())
            .SetInvokeActionCallback(GetInvokeCallback(recent_tab))
            .SetProperty(AppMenuActionItem::kContainerColorKey,
                         ui::kColorMenuBackground);
        if (recent_tab.accelerator().has_value()) {
          builder.SetAccelerator(recent_tab.accelerator().value());
        }

        action_item = std::move(builder).Build();
      }

      if (!recent_tab.minor_icon().IsEmpty()) {
        action_item->SetProperty(
            AppMenuActionItem::kMinorIconKey,
            std::make_unique<ui::ImageModel>(recent_tab.minor_icon()));
      }

      if (recent_tab.type() == RecentTabItem::Type::kTab &&
          !recent_tab.url().is_empty()) {
        action_item->SetProperty(kRecentTabUrlKey, recent_tab.url());
        FetchFavicon(action_item.get()->GetActionItem(), recent_tab);
      }

      if (supports_middle_click &&
          recent_tab.type() == RecentTabItem::Type::kTab &&
          !recent_tab.is_local()) {
        action_item->SetProperty(AppMenuActionItem::kSupportsMiddleClickKey,
                                 true);
      }
    }

    if (!recent_tab.children().empty()) {
      CreateRecentTabsAction(action_item.get(), recent_tab.children(),
                             supports_middle_click);
    }

    parent_item->AddChild(std::move(action_item));
  }
}

void RecentTabsDynamicMenu::FetchFavicon(actions::ActionItem* action_item,
                                         const RecentTabItem& item) {
  if (!browser_window_interface_ || !browser_window_interface_->GetProfile()) {
    return;
  }
  Profile* profile = browser_window_interface_->GetProfile();

  if (item.is_local()) {
    favicon::FaviconService* favicon_service =
        FaviconServiceFactory::GetForProfile(
            profile, ServiceAccessType::EXPLICIT_ACCESS);
    if (favicon_service) {
      favicon_service->GetFaviconImageForPageURL(
          item.url(),
          base::BindOnce(&RecentTabsDynamicMenu::OnFaviconDataAvailable,
                         weak_ptr_factory_.GetWeakPtr(),
                         action_item->GetAsWeakPtr()),
          &cancelable_task_tracker_);
    }
  } else {
    favicon::HistoryUiFaviconRequestHandler*
        history_ui_favicon_request_handler =
            HistoryUiFaviconRequestHandlerFactory::GetForBrowserContext(
                profile);
    if (history_ui_favicon_request_handler) {
      history_ui_favicon_request_handler->GetFaviconImageForPageURL(
          item.url(),
          base::BindOnce(&RecentTabsDynamicMenu::OnFaviconDataAvailable,
                         weak_ptr_factory_.GetWeakPtr(),
                         action_item->GetAsWeakPtr()));
    }
  }
}

void RecentTabsDynamicMenu::OnFaviconDataAvailable(
    base::WeakPtr<actions::ActionItem> action_item,
    const favicon_base::FaviconImageResult& image_result) {
  if (action_item && !image_result.image.IsEmpty()) {
    action_item->SetImage(ui::ImageModel::FromImage(image_result.image));
  }
}
