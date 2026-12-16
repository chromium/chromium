// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/side_panel/tabs_from_other_devices/tabs_from_other_devices_page_handler.h"

#include <optional>
#include <utility>
#include <vector>

#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sync/send_tab_to_self_sync_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "components/send_tab_to_self/entry_point_display_reason.h"
#include "components/send_tab_to_self/send_tab_to_self_entry.h"
#include "components/send_tab_to_self/send_tab_to_self_model.h"
#include "components/send_tab_to_self/send_tab_to_self_sync_service.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/remote_device_info.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "url/gurl.h"

namespace {

// Maps a Sync `DeviceInfo::FormFactor` to the side panel Mojo form factor.
tabs_from_other_devices::mojom::DeviceFormFactor ToMojomFormFactor(
    syncer::DeviceInfo::FormFactor form_factor) {
  switch (form_factor) {
    case syncer::DeviceInfo::FormFactor::kDesktop:
      return tabs_from_other_devices::mojom::DeviceFormFactor::kDesktop;
    case syncer::DeviceInfo::FormFactor::kPhone:
      return tabs_from_other_devices::mojom::DeviceFormFactor::kPhone;
    case syncer::DeviceInfo::FormFactor::kTablet:
      return tabs_from_other_devices::mojom::DeviceFormFactor::kTablet;
    case syncer::DeviceInfo::FormFactor::kUnknown:
    case syncer::DeviceInfo::FormFactor::kAutomotive:
    case syncer::DeviceInfo::FormFactor::kWearable:
    case syncer::DeviceInfo::FormFactor::kTv:
      return tabs_from_other_devices::mojom::DeviceFormFactor::kUnknown;
  }
}

// Returns whether Send Tab to Self is ready and eligible for `service`
// independent of the active tab's URL.
bool IsSendTabToSelfReadyForProfile(
    send_tab_to_self::SendTabToSelfSyncService* service) {
  if (!service) {
    return false;
  }
  send_tab_to_self::SendTabToSelfModel* model =
      service->GetSendTabToSelfModel();
  if (!model || !model->IsReady()) {
    return false;
  }
  return service->GetEntryPointDisplayReason(/*url_to_share=*/std::nullopt) ==
         send_tab_to_self::EntryPointDisplayReason::kOfferFeature;
}

}  // namespace

TabsFromOtherDevicesPageHandler::TabsFromOtherDevicesPageHandler(
    mojo::PendingReceiver<tabs_from_other_devices::mojom::PageHandler> receiver,
    mojo::PendingRemote<tabs_from_other_devices::mojom::Page> page,
    Profile* profile,
    content::WebContents* host_contents)
    : receiver_(this, std::move(receiver)),
      page_(std::move(page)),
      profile_(CHECK_DEREF(profile)),
      host_contents_(CHECK_DEREF(host_contents)) {
  // Safe because `embedding_browser_subscription_` is owned by `this` and
  // cancels the callback on destruction.
  embedding_browser_subscription_ =
      webui::RegisterBrowserWindowInterfaceChanged(
          &host_contents_.get(),
          base::BindRepeating(
              &TabsFromOtherDevicesPageHandler::OnEmbeddingBrowserChanged,
              base::Unretained(this)));
}

TabsFromOtherDevicesPageHandler::~TabsFromOtherDevicesPageHandler() = default;

void TabsFromOtherDevicesPageHandler::GetSendTabToSelfState(
    GetSendTabToSelfStateCallback callback) {
  tabs_from_other_devices::mojom::SendTabToSelfStatePtr state =
      BuildSendTabToSelfState();
  last_sent_state_ = state.Clone();
  std::move(callback).Run(std::move(state));
}

void TabsFromOtherDevicesPageHandler::OnEmbeddingBrowserChanged() {
  NotifyStateChanged();
}

content::WebContents* TabsFromOtherDevicesPageHandler::GetActiveWebContents() {
  BrowserWindowInterface* browser =
      webui::GetBrowserWindowInterface(&host_contents_.get());
  if (!browser || browser->IsDeleteScheduled()) {
    return nullptr;
  }
  tabs::TabInterface* active_tab = browser->GetActiveTabInterface();
  content::WebContents* active_contents =
      active_tab ? active_tab->GetContents() : nullptr;
  // Do not expose metadata from a tab belonging to a different profile.
  if (!active_contents ||
      active_contents->GetBrowserContext() != &profile_.get()) {
    return nullptr;
  }
  return active_contents;
}

tabs_from_other_devices::mojom::SendTabToSelfStatePtr
TabsFromOtherDevicesPageHandler::BuildSendTabToSelfState() {
  auto state = tabs_from_other_devices::mojom::SendTabToSelfState::New();

  send_tab_to_self::SendTabToSelfSyncService* stts_service =
      SendTabToSelfSyncServiceFactory::GetForProfile(&profile_.get());
  if (IsSendTabToSelfReadyForProfile(stts_service)) {
    const std::vector<syncer::RemoteDeviceInfo> devices =
        stts_service->GetSendTabToSelfModel()->GetTargetDeviceInfoSortedList();
    state->target_devices.reserve(devices.size());
    for (const syncer::RemoteDeviceInfo& device : devices) {
      auto mojom_device = tabs_from_other_devices::mojom::TargetDevice::New();
      mojom_device->cache_guid = device.cache_guid;
      mojom_device->name = device.device_name;
      mojom_device->form_factor = ToMojomFormFactor(device.form_factor);
      mojom_device->last_active_time_display =
          base::UTF16ToUTF8(device.GetLastActiveTimeForDisplay());
      state->target_devices.push_back(std::move(mojom_device));
    }
  }

  content::WebContents* active_contents = GetActiveWebContents();
  if (!active_contents) {
    return state;
  }

  auto active_tab = tabs_from_other_devices::mojom::ActiveTabInfo::New();
  active_tab->title = base::UTF16ToUTF8(active_contents->GetTitle());
  active_tab->url = active_contents->GetLastCommittedURL();
  // `target_devices` is non-empty only when STTS is ready for `profile_`.
  active_tab->can_send =
      !state->target_devices.empty() &&
      send_tab_to_self::SendTabToSelfEntry::IsValidUrl(active_tab->url);
  state->active_tab = std::move(active_tab);
  return state;
}

void TabsFromOtherDevicesPageHandler::NotifyStateChanged() {
  tabs_from_other_devices::mojom::SendTabToSelfStatePtr state =
      BuildSendTabToSelfState();
  if (last_sent_state_ == state) {
    return;
  }
  last_sent_state_ = state.Clone();
  page_->OnSendTabToSelfStateChanged(std::move(state));
}
