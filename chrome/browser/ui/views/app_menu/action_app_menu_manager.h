// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_APP_MENU_ACTION_APP_MENU_MANAGER_H_
#define CHROME_BROWSER_UI_VIEWS_APP_MENU_ACTION_APP_MENU_MANAGER_H_

#include <memory>
#include <optional>
#include <string>

#include "base/memory/raw_ptr.h"
#include "base/timer/elapsed_timer.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/views/app_menu/app_menu_action_item.h"
#include "chrome/browser/ui/views/app_menu/app_menu_drag_and_drop_delegate.h"
#include "components/user_education/common/feature_promo/feature_promo_handle.h"
#include "ui/actions/action_id.h"
#include "ui/actions/actions.h"
#include "ui/base/class_property.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/models/image_model.h"
#include "ui/base/models/menu_separator_types.h"
#include "ui/color/color_id.h"

class RecentTabsDynamicMenu;
class BookmarksDynamicMenu;
class TabGroupDynamicMenu;
class SendTabToSelfDynamicMenu;
class ProfileDynamicMenu;

// Manages the ActionItem hierarchy for the Action App Menu, including
// constructing the menu tree and managing dynamic submenus.
class ActionAppMenuManager {
 public:
  using DisplayType = AppMenuActionItem::DisplayType;

  ActionAppMenuManager(BrowserWindowInterface* browser_window_interface,
                       AppMenuDragAndDropDelegate::Host* drag_and_drop_host);
  ActionAppMenuManager(const ActionAppMenuManager&) = delete;
  ActionAppMenuManager& operator=(const ActionAppMenuManager&) = delete;
  ~ActionAppMenuManager();

  // Populates the menu action hierarchy under the app menu root.
  void CreateMenuHierarchy();

  // Notifies dynamic submenus when a submenu is about to be shown.
  void OnWillShowSubMenu(actions::BaseAction* base_action);

  // Cleans up the menu action hierarchy and records any menu close
  // notifications when the menu is closed.
  void OnMenuClosed();

  actions::ActionItem* GetAppMenuRoot() const;

  void SetTimerForTesting(base::ElapsedTimer timer);

 private:
  void AddBrowserActions(actions::ActionItem* root);
  void AddNotificationActions(actions::ActionItem* root);
  void AddSearchBarAction(actions::ActionItem* root);
  void AddBlockHeaderActions(actions::ActionItem* root);
  void AddYourChromeActions(actions::ActionItem* root);
  void AddToolsAndActionsActions(actions::ActionItem* root);
  void AddFooterActions(actions::ActionItem* root);
  void AddWebAppActions(actions::ActionItem* root);

  raw_ptr<BrowserWindowInterface> browser_window_interface_;
  std::unique_ptr<RecentTabsDynamicMenu> recent_tabs_menu_;
  std::unique_ptr<BookmarksDynamicMenu> bookmarks_menu_;
  std::unique_ptr<TabGroupDynamicMenu> tab_groups_menu_;
  std::unique_ptr<SendTabToSelfDynamicMenu> send_tab_to_self_menu_;
  std::unique_ptr<ProfileDynamicMenu> profile_menu_;
  base::ElapsedTimer app_menu_timer_;
  bool is_showing_safety_hub_notification_ = false;
  ui::ElementIdentifier highlighted_menu_identifier_;
  user_education::FeaturePromoHandle promo_handle_;
};

#endif  // CHROME_BROWSER_UI_VIEWS_APP_MENU_ACTION_APP_MENU_MANAGER_H_
