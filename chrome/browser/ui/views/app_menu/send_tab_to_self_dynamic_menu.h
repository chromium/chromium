// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_APP_MENU_SEND_TAB_TO_SELF_DYNAMIC_MENU_H_
#define CHROME_BROWSER_UI_VIEWS_APP_MENU_SEND_TAB_TO_SELF_DYNAMIC_MENU_H_

#include <memory>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"

class BrowserWindowInterface;

namespace actions {
class BaseAction;
}  // namespace actions

namespace send_tab_to_self {
class SendTabToSelfSubMenuController;
}  // namespace send_tab_to_self

// Builds the Send Tab to Self submenu of the app menu for the active tab from a
// `send_tab_to_self::SendTabToSelfSubMenuController`.
class SendTabToSelfDynamicMenu {
 public:
  explicit SendTabToSelfDynamicMenu(BrowserWindowInterface* browser);
  SendTabToSelfDynamicMenu(const SendTabToSelfDynamicMenu&) = delete;
  SendTabToSelfDynamicMenu& operator=(const SendTabToSelfDynamicMenu&) = delete;
  ~SendTabToSelfDynamicMenu();

  base::WeakPtr<SendTabToSelfDynamicMenu> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

  bool ShouldShowSubmenu() const;

  // Replaces the children of `parent_item`, which must not be null, with the
  // submenu rows. Rows built by a previous call do nothing once invoked.
  void BuildSendTabToSelfActions(actions::BaseAction* parent_item);

  // Records target device count metrics when the submenu is about to be shown.
  void OnSubmenuWillShow();

  // Releases the active submenu controller when the app menu closes.
  void OnMenuClosed();

 private:
  std::unique_ptr<send_tab_to_self::SendTabToSelfSubMenuController>
  CreateController() const;

  raw_ptr<BrowserWindowInterface> browser_window_interface_;
  std::unique_ptr<send_tab_to_self::SendTabToSelfSubMenuController> controller_;
  base::WeakPtrFactory<SendTabToSelfDynamicMenu> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_APP_MENU_SEND_TAB_TO_SELF_DYNAMIC_MENU_H_
