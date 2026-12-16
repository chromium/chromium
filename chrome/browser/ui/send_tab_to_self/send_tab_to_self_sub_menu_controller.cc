// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_sub_menu_controller.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/memory/ptr_util.h"
#include "base/notreached.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/send_tab_to_self/send_tab_to_self_util.h"
#include "chrome/browser/sync/send_tab_to_self_sync_service_factory.h"
#include "components/send_tab_to_self/entry_point_display_reason.h"
#include "components/send_tab_to_self/features.h"
#include "components/send_tab_to_self/metrics_util.h"
#include "components/send_tab_to_self/send_tab_to_self_model.h"
#include "components/send_tab_to_self/send_tab_to_self_sync_service.h"
#include "components/sync_device_info/remote_device_info.h"
#include "content/public/browser/web_contents.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "components/signin/public/base/signin_switches.h"
#endif

namespace send_tab_to_self {

namespace {

// Returns the target devices to list in the submenu, capped at `kMaxDevices`.
std::vector<syncer::RemoteDeviceInfo> GetDevicesForDisplay(
    content::WebContents* web_contents) {
  CHECK(web_contents);

  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  SendTabToSelfSyncService* service =
      SendTabToSelfSyncServiceFactory::GetForProfile(profile);
  if (!service) {
    return {};
  }

  std::vector<syncer::RemoteDeviceInfo> devices =
      service->GetSendTabToSelfModel()->GetTargetDeviceInfoSortedList();
  // To keep the submenu from growing too large, the list of target devices is
  // capped. The exact limit is defined by `kMaxDevices` and matches the number
  // of statically allocated command IDs in chrome_command_ids.h.
  if (devices.size() > kMaxDevices) {
    devices.erase(devices.begin() + kMaxDevices, devices.end());
  }

  return devices;
}

bool IsSubmenuEnabledForEntryPoint(ShareEntryPoint entry_point) {
  switch (entry_point) {
    case ShareEntryPoint::kTabMenu:
    case ShareEntryPoint::kContentMenu:
      return true;
    case ShareEntryPoint::kLinkMenu:
    case ShareEntryPoint::kShareMenu:
      return base::FeatureList::IsEnabled(kSendTabToSelfEnhancedDesktopUIv2);
    case ShareEntryPoint::kToolbarIcon:
    case ShareEntryPoint::kOmniboxMenu:
    case ShareEntryPoint::kShareSheet:
    case ShareEntryPoint::kShareSheetDirectShare:
    case ShareEntryPoint::kGlic:
    case ShareEntryPoint::kTabsFromOtherDevicesSidePanel:
      return false;
  }
  NOTREACHED();
}

bool ShouldShowSubmenu(ShareEntryPoint entry_point,
                       EntryPointDisplayReason reason) {
  if (!IsSubmenuEnabledForEntryPoint(entry_point)) {
    return false;
  }

  switch (reason) {
    case EntryPointDisplayReason::kOfferFeature:
      return true;
    case EntryPointDisplayReason::kOfferSignIn:
    case EntryPointDisplayReason::kOfferReauth:
    case EntryPointDisplayReason::kInformNoTargetDevice:
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
      return base::FeatureList::IsEnabled(
          switches::kCrossDeviceSigninFromDesktopFollowup);
#else
      return false;
#endif
  }
  NOTREACHED();
}

}  // namespace

// static
std::unique_ptr<SendTabToSelfSubMenuController>
SendTabToSelfSubMenuController::MaybeCreateForTab(
    content::WebContents* web_contents,
    ShareEntryPoint entry_point,
    const GURL& target_url) {
  if (!web_contents) {
    return nullptr;
  }

  // An invalid `target_url` falls back to the tab's committed URL.
  std::optional<EntryPointDisplayReason> reason = GetEntryPointDisplayReason(
      web_contents,
      target_url.is_valid() ? std::make_optional(target_url) : std::nullopt);
  if (!reason.has_value() || !ShouldShowSubmenu(entry_point, *reason)) {
    return nullptr;
  }

  std::vector<syncer::RemoteDeviceInfo> devices;
  if (*reason == EntryPointDisplayReason::kOfferFeature) {
    devices = GetDevicesForDisplay(web_contents);
    // The only target device may have expired since the display reason was
    // computed.
    if (devices.empty()) {
      return nullptr;
    }
  }

  return base::WrapUnique(
      new SendTabToSelfSubMenuController(*reason, std::move(devices)));
}

SendTabToSelfSubMenuController::SendTabToSelfSubMenuController(
    EntryPointDisplayReason display_reason,
    std::vector<syncer::RemoteDeviceInfo> devices)
    : display_reason_(display_reason), devices_(std::move(devices)) {}

SendTabToSelfSubMenuController::~SendTabToSelfSubMenuController() = default;

}  // namespace send_tab_to_self
