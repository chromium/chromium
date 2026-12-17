// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_sub_menu_model.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/memory/ptr_util.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_sub_menu_controller.h"
#include "components/send_tab_to_self/metrics_util.h"
#include "ui/base/models/menu_separator_types.h"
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
          primary_web_contents, entry_point, target_url, target_title);
  if (!controller) {
    return nullptr;
  }
  return base::WrapUnique(new SendTabToSelfSubMenuModel(std::move(controller)));
}

// static
std::unique_ptr<SendTabToSelfSubMenuModel>
SendTabToSelfSubMenuModel::MaybeCreateForMultipleTabs(
    content::WebContents* primary_web_contents,
    base::span<content::WebContents* const> web_contents_list,
    ShareEntryPoint entry_point) {
  std::unique_ptr<SendTabToSelfSubMenuController> controller =
      SendTabToSelfSubMenuController::MaybeCreateForMultipleTabs(
          primary_web_contents, web_contents_list, entry_point);
  if (!controller) {
    return nullptr;
  }
  return base::WrapUnique(new SendTabToSelfSubMenuModel(std::move(controller)));
}

SendTabToSelfSubMenuModel::SendTabToSelfSubMenuModel(
    std::unique_ptr<SendTabToSelfSubMenuController> controller)
    : ui::SimpleMenuModel(this), controller_(std::move(controller)) {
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
  // Menu indices match controller item indices.
  std::optional<size_t> index = GetIndexOfCommandId(command_id);
  if (!index.has_value()) {
    return;
  }
  controller_->ExecuteItem(*index, ui::DispositionFromEventFlags(event_flags));
}

void SendTabToSelfSubMenuModel::OnMenuWillShow(ui::SimpleMenuModel* source) {
  controller_->OnSubmenuWillShow();
}

}  // namespace send_tab_to_self
