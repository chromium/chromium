// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_BOOKMARKS_SAVED_TAB_GROUPS_SAVED_TAB_GROUP_TABS_MENU_MODEL_H_
#define CHROME_BROWSER_UI_VIEWS_BOOKMARKS_SAVED_TAB_GROUPS_SAVED_TAB_GROUP_TABS_MENU_MODEL_H_

#include <map>
#include <optional>
#include <variant>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/cancelable_task_tracker.h"
#include "base/uuid.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/tab_group_menu_utils.h"
#include "components/saved_tab_groups/public/saved_tab_group.h"
#include "components/saved_tab_groups/public/types.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/menus/simple_menu_model.h"

class BrowserWindowInterface;

namespace favicon_base {
struct FaviconImageResult;
}

namespace tab_groups {

// Provides the menu model for the saved tab group tabs sub menu / context menu
class STGTabsMenuModel : public ui::SimpleMenuModel,
                         public ui::SimpleMenuModel::Delegate {
 public:
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kCloseGroup);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kCopyLinksMenuItem);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kDeleteGroupMenuItem);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kLeaveGroupMenuItem);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kMoveGroupToNewWindowMenuItem);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kOpenGroup);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kToggleGroupFocusStateMenuItem);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kToggleGroupPinStateMenuItem);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kTabsTitleItem);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kTab);

  explicit STGTabsMenuModel(BrowserWindowInterface* browser,
                            TabGroupMenuContext menu_context);
  STGTabsMenuModel(ui::SimpleMenuModel::Delegate* delegate,
                   BrowserWindowInterface* browser,
                   TabGroupMenuContext menu_context);

  STGTabsMenuModel(const STGTabsMenuModel&) = delete;
  STGTabsMenuModel& operator=(const STGTabsMenuModel&) = delete;

  ~STGTabsMenuModel() override;

  using OnExecuteCommandCallback =
      base::RepeatingCallback<void(const TabGroupMenuAction&)>;

  // Builds the menu for a saved group or an unsaved open local group. When
  // `group` is a `LocalTabGroupID`, it must currently exist in a browser
  // window.
  void Build(
      std::variant<SavedTabGroup, LocalTabGroupID> group,
      base::RepeatingCallback<int()> get_next_command_id,
      OnExecuteCommandCallback on_execute_command_callback = base::DoNothing());

  bool HasCommandId(int command_id) const;

  // override ui::SimpleMenuModel::Delegate:
  bool IsCommandIdEnabled(int command_id) const override;
  void ExecuteCommand(int command_id, int event_flags) override;

  // Returns the sync_id of the group this menu is showing the tabs for, or
  // nullopt until Build() has been called or when showing an unsaved local
  // group.
  std::optional<base::Uuid> sync_id() { return sync_id_; }

 private:
  void AddSavedGroupItems(
      bool is_pinned,
      const base::RepeatingCallback<int()>& get_next_command_id);
  void OnFaviconDataAvailable(
      int command_id,
      const favicon_base::FaviconImageResult& image_result);

  raw_ptr<BrowserWindowInterface> browser_;
  base::CancelableTaskTracker cancelable_task_tracker_;
  bool should_enable_move_menu_item_;
  std::optional<base::Uuid> sync_id_;
  TabGroupMenuContext context_;
  OnExecuteCommandCallback on_execute_command_callback_;

  // The key is a submenu command id, i.e. one of the following:
  //        Open Group
  //        Open/Move to New Window
  //        Copy Links
  //        Pin/Unpin Group
  //        Delete Group
  //        Tab
  // App menu is the delegate to be notified when a submenu item is invoked, it
  // will then delegate to `this` to execute. See `AppMenu::ExecuteCommand`.
  // `this` only gets a command id from AppMenu, so `this` needs to know which
  // action should be performed. That is why this map exists.
  std::map<int, TabGroupMenuAction> command_id_to_action_;

  base::WeakPtrFactory<STGTabsMenuModel> weak_ptr_factory_{this};
};

}  // namespace tab_groups

#endif  // CHROME_BROWSER_UI_VIEWS_BOOKMARKS_SAVED_TAB_GROUPS_SAVED_TAB_GROUP_TABS_MENU_MODEL_H_
