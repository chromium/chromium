// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_sub_menu_model.h"

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/send_tab_to_self/send_tab_to_self_page_handler.h"
#include "chrome/browser/sync/send_tab_to_self_sync_service_factory.h"
#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_bubble.h"
#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_sub_menu_controller.h"
#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_util.h"
#include "chrome/browser/user_education/user_education_service.h"
#include "components/send_tab_to_self/entry_point_display_reason.h"
#include "components/send_tab_to_self/features.h"
#include "components/send_tab_to_self/metrics_util.h"
#include "components/send_tab_to_self/send_tab_to_self_model.h"
#include "components/send_tab_to_self/send_tab_to_self_sync_service.h"
#include "components/sync_device_info/remote_device_info.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/models/menu_separator_types.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/window_open_disposition_utils.h"
#include "ui/menus/simple_menu_model.h"

namespace send_tab_to_self {

namespace {

using Item = SendTabToSelfSubMenuController::Item;

static_assert(IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_DEVICE_LAST -
                      IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_DEVICE1 + 1 ==
                  kMaxDevices,
              "kMaxDevices must match the number of command IDs reserved for "
              "target devices in chrome_command_ids.h");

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

// Adds the menu entry for `item`, which is the controller item at `index`.
// Each item maps to exactly one menu entry. Context menus and the classic app
// menu only show icons on promo rows.
void AddMenuItem(ui::SimpleMenuModel& menu, const Item& item, size_t index) {
  switch (item.type) {
    case Item::Type::kHeader:
      menu.AddTitle(item.label);
      return;
    case Item::Type::kSignIn:
      menu.AddItemWithIcon(IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_SIGN_IN,
                           item.label, item.icon);
      return;
    case Item::Type::kDevice:
      // Device items come first, so `index` is also the device index.
      menu.AddItem(IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_DEVICE1 +
                       base::checked_cast<int>(index),
                   item.label);
      // User-defined device names may contain '&', which should not be
      // interpreted as a menu mnemonic accelerator or stripped when computing
      // the accessible name in Views menus.
      menu.SetMayHaveMnemonicsAt(index, false);
      menu.SetAccessibleNameAt(index, item.label);
      return;
    case Item::Type::kSeparator:
      menu.AddSeparator(ui::NORMAL_SEPARATOR);
      return;
    case Item::Type::kManageDevices:
      menu.AddItem(IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_MANAGE_DEVICES,
                   item.label);
      return;
  }
  NOTREACHED();
}

}  // namespace

// static
std::unique_ptr<SendTabToSelfSubMenuModel>
SendTabToSelfSubMenuModel::MaybeCreateForTab(
    content::WebContents* primary_web_contents,
    ShareEntryPoint entry_point,
    const GURL& target_url,
    const std::string& target_title) {
  std::unique_ptr<SendTabToSelfSubMenuController> controller =
      SendTabToSelfSubMenuController::MaybeCreateForTab(
          primary_web_contents, entry_point, target_url);
  if (!controller) {
    return nullptr;
  }

  return base::WrapUnique(
      new SendTabToSelfSubMenuModel(primary_web_contents, std::move(controller),
                                    entry_point, target_url, target_title));
}

// static
std::unique_ptr<SendTabToSelfSubMenuModel>
SendTabToSelfSubMenuModel::MaybeCreateForMultipleTabs(
    content::WebContents* primary_web_contents,
    base::span<content::WebContents* const> web_contents_list,
    ShareEntryPoint entry_point) {
  std::unique_ptr<SendTabToSelfSubMenuModel> model =
      MaybeCreateForTab(primary_web_contents, entry_point);
  if (model) {
    model->web_contents_list_ = GetWeakWebContentsList(web_contents_list);
  }
  return model;
}

SendTabToSelfSubMenuModel::SendTabToSelfSubMenuModel(
    content::WebContents* primary_web_contents,
    std::unique_ptr<SendTabToSelfSubMenuController> controller,
    ShareEntryPoint entry_point,
    const GURL& target_url,
    const std::string& target_title)
    : ui::SimpleMenuModel(this),
      primary_web_contents_(primary_web_contents->GetWeakPtr()),
      web_contents_list_(
          GetWeakWebContentsList(base::span_from_ref(primary_web_contents))),
      controller_(std::move(controller)),
      entry_point_(entry_point),
      target_url_(target_url),
      target_title_(target_title) {
  BuildMenu();
}

SendTabToSelfSubMenuModel::~SendTabToSelfSubMenuModel() = default;

void SendTabToSelfSubMenuModel::BuildMenu() {
  const std::vector<SendTabToSelfSubMenuController::Item>& items =
      controller_->items();
  for (size_t i = 0; i < items.size(); ++i) {
    AddMenuItem(*this, items[i], i);
  }
  // Each item adds exactly one menu entry, so menu indices match item indices.
  CHECK_EQ(GetItemCount(), items.size());
}

bool SendTabToSelfSubMenuModel::IsCommandIdEnabled(int command_id) const {
  return (command_id >= IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_DEVICE1 &&
          command_id <= IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_DEVICE_LAST) ||
         command_id == IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_MANAGE_DEVICES ||
         command_id == IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_SIGN_IN;
}

void SendTabToSelfSubMenuModel::ExecuteCommand(int command_id,
                                               int event_flags) {
  if (!primary_web_contents_) {
    return;
  }

  if (command_id == IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_SIGN_IN) {
    ShowBubble(primary_web_contents_.get(), entry_point_);
    return;
  }

  if (command_id == IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_MANAGE_DEVICES) {
    OpenManageDevicesPage(
        Profile::FromBrowserContext(primary_web_contents_->GetBrowserContext()),
        ui::DispositionFromEventFlags(
            event_flags, ui::mojom::WindowOpenDisposition::kNewForegroundTab));
    return;
  }

  if (command_id < IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_DEVICE1 ||
      command_id > IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_DEVICE_LAST) {
    return;
  }

  // The command IDs are allocated sequentially. Calculate the array
  // index of the selected device by offsetting the command ID by the base ID.
  size_t device_index =
      command_id - IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_DEVICE1;

  const std::vector<syncer::RemoteDeviceInfo>& devices = controller_->devices();
  if (device_index >= devices.size()) {
    return;
  }
  const syncer::RemoteDeviceInfo& device = devices[device_index];

  UserEducationService::MaybeNotifyNewBadgeFeatureUsed(
      primary_web_contents_->GetBrowserContext(),
      send_tab_to_self::kSendTabToSelfEnhancedDesktopUIv2);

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

void SendTabToSelfSubMenuModel::OnMenuWillShow(ui::SimpleMenuModel* source) {
  if (!primary_web_contents_ ||
      controller_->display_reason() != EntryPointDisplayReason::kOfferFeature) {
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

}  // namespace send_tab_to_self
