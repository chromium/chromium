// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_sub_menu_controller.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "base/strings/utf_string_conversions.h"
#include "build/build_config.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/send_tab_to_self/send_tab_to_self_page_handler.h"
#include "chrome/browser/send_tab_to_self/send_tab_to_self_util.h"
#include "chrome/browser/sync/send_tab_to_self_sync_service_factory.h"
#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_bubble.h"
#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_util.h"
#include "chrome/browser/user_education/user_education_service.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "components/send_tab_to_self/entry_point_display_reason.h"
#include "components/send_tab_to_self/features.h"
#include "components/send_tab_to_self/metrics_util.h"
#include "components/send_tab_to_self/send_tab_to_self_model.h"
#include "components/send_tab_to_self/send_tab_to_self_sync_service.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/remote_device_info.h"
#include "components/vector_icons/vector_icons.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_id.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/menus/simple_menu_model.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "components/signin/public/base/signin_switches.h"
#endif

namespace send_tab_to_self {

namespace {

using Item = SendTabToSelfSubMenuController::Item;
using ui::mojom::WindowOpenDisposition;

// Returns `target_url` if valid; otherwise falls back to the last committed URL
// of `web_contents`.
GURL ResolveTargetUrl(const GURL& target_url,
                      content::WebContents* web_contents) {
  CHECK(web_contents);
  return target_url.is_valid() ? target_url
                               : web_contents->GetLastCommittedURL();
}

// Returns `target_title` if non-empty; otherwise falls back to the active page
// title of `web_contents`.
// TODO(crbug.com/530097533): Investigate improved title handling when the user
// interacts with the right-click flow on a hyperlink (e.g., avoiding parent
// page title fallback when link anchor text is empty).
std::string ResolveTargetTitle(const std::string& target_title,
                               content::WebContents* web_contents) {
  CHECK(web_contents);
  return !target_title.empty() ? target_title
                               : base::UTF16ToUTF8(web_contents->GetTitle());
}

std::vector<base::WeakPtr<content::WebContents>> GetWeakWebContentsList(
    base::span<content::WebContents* const> web_contents_list) {
  std::vector<base::WeakPtr<content::WebContents>> list;
  list.reserve(web_contents_list.size());
  for (content::WebContents* web_contents : web_contents_list) {
    if (web_contents) {
      list.push_back(web_contents->GetWeakPtr());
    }
  }
  return list;
}

// The device management page never replaces the page being shared.
WindowOpenDisposition GetManageDevicesDisposition(
    WindowOpenDisposition disposition) {
  if (disposition == WindowOpenDisposition::kCurrentTab ||
      disposition == WindowOpenDisposition::kUnknown) {
    return WindowOpenDisposition::kNewForegroundTab;
  }
  return disposition;
}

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

ui::ImageModel GetMenuIcon(const gfx::VectorIcon& icon) {
  return ui::ImageModel::FromVectorIcon(icon, ui::kColorMenuIcon,
                                        ui::SimpleMenuModel::kDefaultIconSize);
}

// Returns the promo title followed by the promo action.
std::vector<Item> BuildPromoItems(int header_string_id,
                                  int action_string_id,
                                  const gfx::VectorIcon& action_icon) {
  return {
      Item(Item::Type::kHeader, l10n_util::GetStringUTF16(header_string_id),
           ui::ImageModel()),
      Item(Item::Type::kSignIn, l10n_util::GetStringUTF16(action_string_id),
           GetMenuIcon(action_icon)),
  };
}

// Returns one item per device, followed by a separator and the device
// management item.
std::vector<Item> BuildDeviceItems(
    base::span<const syncer::RemoteDeviceInfo> devices,
    bool is_share_menu) {
  std::vector<Item> items;
  // One row per device, plus the separator and "Manage your devices".
  items.reserve(devices.size() + 2);
  for (const syncer::RemoteDeviceInfo& device : devices) {
    items.emplace_back(
        Item::Type::kDevice,
        l10n_util::GetStringFUTF16(IDS_SEND_TAB_TO_SELF_DEVICE_LABEL,
                                   base::UTF8ToUTF16(device.device_name),
                                   device.GetLastActiveTimeForDisplay()),
        GetMenuIcon(GetDeviceIcon(device.form_factor)));
  }
  items.emplace_back(Item::Type::kSeparator, std::u16string(),
                     ui::ImageModel());
  items.emplace_back(
      Item::Type::kManageDevices,
      l10n_util::GetStringUTF16(
          is_share_menu ? IDS_SEND_TAB_TO_SELF_MANAGE_DEVICES
                        : IDS_CONTEXT_MENU_SEND_TAB_TO_SELF_MANAGE_DEVICES),
      GetMenuIcon(features::IsRoundedIconsEnabled() ? kSettingsIcon
                                                    : kSettingsMenuOldIcon));
  return items;
}

std::vector<Item> BuildItems(EntryPointDisplayReason display_reason,
                             base::span<const syncer::RemoteDeviceInfo> devices,
                             ShareEntryPoint entry_point) {
  // The three-dot share menu (`kShareMenu`) uses sentence case on all
  // platforms, whereas context menus use Title Case on macOS for consistency
  // with macOS system menus. The existing sentence-case string
  // `IDS_SEND_TAB_TO_SELF_SIGN_IN_PROMO_BUTTON_LABEL` is reused to avoid
  // duplicate GRD strings.
  const bool is_share_menu = entry_point == ShareEntryPoint::kShareMenu;
  switch (display_reason) {
    case EntryPointDisplayReason::kOfferSignIn:
    case EntryPointDisplayReason::kOfferReauth:
      return BuildPromoItems(
          IDS_PROFILES_LOCAL_PROFILE_STATE,
          is_share_menu ? IDS_SEND_TAB_TO_SELF_SIGN_IN_PROMO_BUTTON_LABEL
                        : IDS_CONTEXT_MENU_SEND_TAB_TO_SELF_SIGN_IN,
          features::IsRoundedIconsEnabled()
              ? kAccountCircleFilledIcon
              : vector_icons::kAccountCircleOldIcon);
    case EntryPointDisplayReason::kInformNoTargetDevice:
      return BuildPromoItems(
          IDS_SEND_TAB_TO_SELF_NO_OTHER_DEVICE_FOUND_TITLE,
          is_share_menu ? IDS_SEND_TAB_TO_SELF_SIGN_IN_ON_PHONE
                        : IDS_PROFILE_MENU_SIGNIN_ON_PHONE_BUTTON_LABEL,
          GetDeviceIcon(syncer::DeviceInfo::FormFactor::kPhone));
    case EntryPointDisplayReason::kOfferFeature:
      return BuildDeviceItems(devices, is_share_menu);
  }
  NOTREACHED();
}

}  // namespace

SendTabToSelfSubMenuController::Item::Item(Type type,
                                           std::u16string label,
                                           ui::ImageModel icon)
    : type(type), label(std::move(label)), icon(std::move(icon)) {}

SendTabToSelfSubMenuController::Item::Item(const Item&) = default;

SendTabToSelfSubMenuController::Item&
SendTabToSelfSubMenuController::Item::operator=(const Item&) = default;

SendTabToSelfSubMenuController::Item::Item(Item&&) noexcept = default;

SendTabToSelfSubMenuController::Item&
SendTabToSelfSubMenuController::Item::operator=(Item&&) noexcept = default;

SendTabToSelfSubMenuController::Item::~Item() = default;

// static
std::unique_ptr<SendTabToSelfSubMenuController>
SendTabToSelfSubMenuController::MaybeCreateForTab(
    content::WebContents* web_contents,
    ShareEntryPoint entry_point,
    const GURL& target_url,
    const std::string& target_title) {
  return MaybeCreate(web_contents, base::span_from_ref(web_contents),
                     entry_point, target_url, target_title);
}

// static
std::unique_ptr<SendTabToSelfSubMenuController>
SendTabToSelfSubMenuController::MaybeCreateForMultipleTabs(
    content::WebContents* primary_web_contents,
    base::span<content::WebContents* const> web_contents_list,
    ShareEntryPoint entry_point) {
  return MaybeCreate(primary_web_contents, web_contents_list, entry_point,
                     GURL(), std::string());
}

// static
std::unique_ptr<SendTabToSelfSubMenuController>
SendTabToSelfSubMenuController::MaybeCreate(
    content::WebContents* primary_web_contents,
    base::span<content::WebContents* const> web_contents_list,
    ShareEntryPoint entry_point,
    const GURL& target_url,
    const std::string& target_title) {
  if (!primary_web_contents) {
    return nullptr;
  }

  std::optional<EntryPointDisplayReason> reason = GetEntryPointDisplayReason(
      primary_web_contents, ResolveTargetUrl(target_url, primary_web_contents));
  if (!reason.has_value() || !ShouldShowSubmenu(entry_point, *reason)) {
    return nullptr;
  }

  std::vector<syncer::RemoteDeviceInfo> devices;
  if (*reason == EntryPointDisplayReason::kOfferFeature) {
    devices = GetDevicesForDisplay(primary_web_contents);
    // The only target device may have expired since the display reason was
    // computed.
    if (devices.empty()) {
      return nullptr;
    }
  }

  return base::WrapUnique(new SendTabToSelfSubMenuController(
      primary_web_contents, web_contents_list, *reason, std::move(devices),
      entry_point, target_url, target_title));
}

SendTabToSelfSubMenuController::SendTabToSelfSubMenuController(
    content::WebContents* primary_web_contents,
    base::span<content::WebContents* const> web_contents_list,
    EntryPointDisplayReason display_reason,
    std::vector<syncer::RemoteDeviceInfo> devices,
    ShareEntryPoint entry_point,
    const GURL& target_url,
    const std::string& target_title)
    : primary_web_contents_(primary_web_contents->GetWeakPtr()),
      web_contents_list_(GetWeakWebContentsList(web_contents_list)),
      display_reason_(display_reason),
      devices_(std::move(devices)),
      entry_point_(entry_point),
      target_url_(target_url),
      target_title_(target_title),
      items_(BuildItems(display_reason_, devices_, entry_point_)) {}

SendTabToSelfSubMenuController::~SendTabToSelfSubMenuController() = default;

void SendTabToSelfSubMenuController::ExecuteItem(
    size_t index,
    WindowOpenDisposition disposition) {
  CHECK_LT(index, items_.size());
  if (!primary_web_contents_) {
    return;
  }

  switch (items_[index].type) {
    case Item::Type::kHeader:
    case Item::Type::kSeparator:
      return;
    case Item::Type::kSignIn:
      ShowBubble(primary_web_contents_.get(), entry_point_);
      return;
    case Item::Type::kDevice:
      // Device items come first, in `devices_` order.
      CHECK_LT(index, devices_.size());
      SendToDevice(devices_[index]);
      return;
    case Item::Type::kManageDevices: {
      Profile* profile = Profile::FromBrowserContext(
          primary_web_contents_->GetBrowserContext());
      WindowOpenDisposition manage_disposition =
          GetManageDevicesDisposition(disposition);
      if (open_manage_devices_page_callback_) {
        open_manage_devices_page_callback_.Run(profile, manage_disposition);
      } else {
        OpenManageDevicesPage(profile, manage_disposition);
      }
      return;
    }
  }
  NOTREACHED();
}

void SendTabToSelfSubMenuController::OnSubmenuWillShow() {
  if (!primary_web_contents_ ||
      display_reason_ != EntryPointDisplayReason::kOfferFeature) {
    return;
  }
  Profile* profile =
      Profile::FromBrowserContext(primary_web_contents_->GetBrowserContext());
  SendTabToSelfSyncService* service =
      SendTabToSelfSyncServiceFactory::GetForProfile(profile);
  if (!service) {
    return;
  }

  size_t device_count =
      service->GetSendTabToSelfModel()->GetTargetDeviceInfoSortedList().size();
  RecordTargetDeviceCount(entry_point_, EntryPointDisplayReason::kOfferFeature,
                          device_count);
}

void SendTabToSelfSubMenuController::SetOpenManageDevicesPageCallbackForTesting(
    OpenManageDevicesPageCallback callback) {
  CHECK(callback);
  open_manage_devices_page_callback_ = std::move(callback);
}

void SendTabToSelfSubMenuController::SendToDevice(
    const syncer::RemoteDeviceInfo& device) {
  UserEducationService::MaybeNotifyNewBadgeFeatureUsed(
      primary_web_contents_->GetBrowserContext(),
      kSendTabToSelfEnhancedDesktopUIv2);

  RecordEntryPointInvoked(entry_point_);

  bool sent_any = false;
  for (const base::WeakPtr<content::WebContents>& web_contents :
       web_contents_list_) {
    if (!web_contents) {
      continue;
    }
    SendTabToSelfPageHandler* handler =
        SendTabToSelfPageHandler::GetOrCreateForWebContents(web_contents.get());

    auto callback =
        (web_contents.get() == primary_web_contents_.get())
            ? base::BindOnce(&OnSendTabToDeviceComplete, primary_web_contents_,
                             device.device_name, device.form_factor)
            : base::DoNothing();

    handler->SendTabToDevice(
        device.cache_guid, ResolveTargetUrl(target_url_, web_contents.get()),
        ResolveTargetTitle(target_title_, web_contents.get()),
        std::move(callback), entry_point_);
    sent_any = true;
  }

  // Hyperlink context menus share an arbitrary target URL rather than the
  // current tab's URL.
  if (sent_any && entry_point_ != ShareEntryPoint::kLinkMenu) {
    NotifySendTabToSelfSent(primary_web_contents_.get());
  }
}

}  // namespace send_tab_to_self
