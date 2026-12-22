// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/app_menu/send_tab_to_self_dynamic_menu.h"

#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "chrome/browser/ui/actions/chrome_action_properties.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_sub_menu_controller.h"
#include "chrome/browser/ui/views/app_menu/app_menu_action_item.h"
#include "components/send_tab_to_self/metrics_util.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "ui/actions/actions.h"
#include "ui/base/accelerators/menu_label_accelerator_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/color/color_id.h"

namespace {

using send_tab_to_self::SendTabToSelfSubMenuController;
using Item = SendTabToSelfSubMenuController::Item;

content::WebContents* GetActiveWebContents(BrowserWindowInterface* browser) {
  if (tabs::TabInterface* active_tab = browser->GetActiveTabInterface()) {
    return active_tab->GetContents();
  }
  return nullptr;
}

// Runs the controller item at `index`, unless the submenu was rebuilt with a
// new controller since the row was created.
void ExecuteControllerItem(
    base::WeakPtr<SendTabToSelfSubMenuController> controller,
    size_t index,
    actions::ActionItem* item,
    actions::ActionInvocationContext context) {
  if (!controller) {
    return;
  }
  controller->ExecuteItem(index, context.GetProperty(chrome::kDispositionKey));
}

actions::ActionItem::ActionItemBuilder CreateRow(
    std::u16string text,
    const ui::ImageModel& icon,
    base::WeakPtr<SendTabToSelfSubMenuController> controller,
    size_t index) {
  return std::move(
      actions::ActionItem::Builder()
          .SetText(std::move(text))
          .SetImage(icon)
          .SetProperty(AppMenuActionItem::kDisplayTypeKey,
                       AppMenuActionItem::DisplayType::kRow)
          .SetProperty(AppMenuActionItem::kContainerColorKey,
                       ui::kColorMenuBackground)
          .SetInvokeActionCallback(base::BindRepeating(
              &ExecuteControllerItem, std::move(controller), index)));
}

// Returns the app menu entry for `item`, which is the controller item at
// `index`. Device rows also match the search synonyms of the parent action.
std::unique_ptr<actions::ActionItem> CreateMenuEntry(
    const Item& item,
    size_t index,
    base::WeakPtr<SendTabToSelfSubMenuController> controller,
    base::span<const std::u16string> device_synonyms) {
  switch (item.type) {
    case Item::Type::kHeader:
      return AppMenuActionItem::CreateHeader(item.label);
    case Item::Type::kSeparator:
      return AppMenuActionItem::CreateDivider();
    case Item::Type::kSignIn:
    case Item::Type::kManageDevices:
      return CreateRow(item.label, item.icon, std::move(controller), index)
          .Build();
    case Item::Type::kDevice:
      // User-defined device names may contain '&', which should be shown
      // literally instead of being interpreted as a menu mnemonic.
      return CreateRow(ui::EscapeMenuLabelAmpersands(item.label), item.icon,
                       std::move(controller), index)
          .SetAccessibleName(item.label)
          .AddSynonyms(device_synonyms)
          .Build();
  }
  NOTREACHED();
}

}  // namespace

SendTabToSelfDynamicMenu::SendTabToSelfDynamicMenu(
    BrowserWindowInterface* browser)
    : browser_window_interface_(browser) {
  CHECK(browser_window_interface_);
}

SendTabToSelfDynamicMenu::~SendTabToSelfDynamicMenu() = default;

bool SendTabToSelfDynamicMenu::ShouldShowSubmenu() const {
  return CreateController() != nullptr;
}

void SendTabToSelfDynamicMenu::BuildSendTabToSelfActions(
    actions::BaseAction* parent_item) {
  CHECK(parent_item);
  parent_item->ResetActionList();

  controller_ = CreateController();
  if (!controller_) {
    return;
  }

  const base::span<const std::u16string> synonyms =
      parent_item->GetActionItem()->GetSynonyms();
  const std::vector<Item>& items = controller_->items();
  for (size_t index = 0; index < items.size(); ++index) {
    parent_item->AddChild(CreateMenuEntry(items[index], index,
                                          controller_->GetWeakPtr(), synonyms));
  }
}

void SendTabToSelfDynamicMenu::OnSubmenuWillShow() {
  if (controller_) {
    controller_->OnSubmenuWillShow();
  }
}

void SendTabToSelfDynamicMenu::OnMenuClosed() {
  controller_.reset();
}

std::unique_ptr<SendTabToSelfSubMenuController>
SendTabToSelfDynamicMenu::CreateController() const {
  return SendTabToSelfSubMenuController::MaybeCreateForTab(
      GetActiveWebContents(browser_window_interface_),
      send_tab_to_self::ShareEntryPoint::kShareMenu);
}
