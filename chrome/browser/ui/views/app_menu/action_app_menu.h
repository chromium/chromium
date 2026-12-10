// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_APP_MENU_ACTION_APP_MENU_H_
#define CHROME_BROWSER_UI_VIEWS_APP_MENU_ACTION_APP_MENU_H_

#include <memory>
#include <optional>
#include <set>
#include <utility>

#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/timer/elapsed_timer.h"
#include "chrome/browser/ui/views/app_menu/action_app_menu_metrics.h"
#include "chrome/browser/ui/views/app_menu/app_menu_drag_and_drop_delegate.h"
#include "chrome/browser/ui/views/app_menu/app_menu_search_controller.h"
#include "ui/actions/action_id.h"
#include "ui/base/command_id_constants.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/views/actions/action_view_controller.h"
#include "ui/views/controls/menu/menu_delegate.h"

class ActionAppMenuManager;
class AppMenuContextMenuDelegate;
class AppMenuFocusController;
class AppMenuSearchBarView;
class BrowserWindowInterface;

namespace actions {
class ActionItem;
class BaseAction;
}  // namespace actions

namespace gfx {
class Rect;
}  // namespace gfx

namespace views {
class MenuButtonController;
class MenuItemView;
class MenuRunner;
class Widget;
}  // namespace views

// Coordinator class for the Block Style ChroMenu.
class ActionAppMenu : public views::MenuDelegate,
                      public AppMenuDragAndDropDelegate::Host,
                      public AppMenuSearchController::Delegate {
 public:
  ActionAppMenu(BrowserWindowInterface* browser_window_interface,
                base::RepeatingClosure on_menu_closed_callback);
  ActionAppMenu(const ActionAppMenu&) = delete;
  ActionAppMenu& operator=(const ActionAppMenu&) = delete;
  ~ActionAppMenu() override;

  void RunMenu(views::MenuButtonController* host, int run_types);
  void RunMenu(
      views::Widget* parent,
      const gfx::Rect& anchor_screen_bounds,
      int run_types,
      ui::mojom::MenuSourceType source_type = ui::mojom::MenuSourceType::kNone);
  bool IsShowing() const;

  // AppMenuDragAndDropDelegate::Host:
  void UpdateMenuItem(actions::BaseAction* action,
                      actions::BaseAction* target_parent_action,
                      actions::BaseAction* insert_after = nullptr) override;
  void RebuildSubmenu(actions::ActionId submenu_id) override;
  void CloseMenu() override;

  // views::MenuDelegate:
  void ExecuteCommand(int id, int mouse_event_flags) override;
  bool ShouldExecuteCommandWithoutClosingMenu(int id,
                                              const ui::Event& e) override;
  void OnMenuClosed(views::MenuItemView* menu) override;
  void WillShowMenu(views::MenuItemView* menu) override;
  bool IsItemChecked(int id) const override;
  const gfx::FontList* GetLabelFontList(int id) const override;
  std::optional<SkColor> GetLabelColor(int id) const override;
  int GetMaxWidthForMenu(views::MenuItemView* menu) override;
  bool GetDropFormats(views::MenuItemView* menu,
                      int* formats,
                      std::set<ui::ClipboardFormatType>* format_types) override;
  bool AreDropTypesRequired(views::MenuItemView* menu) override;
  bool CanDrop(views::MenuItemView* menu,
               const ui::OSExchangeData& data) override;
  ui::mojom::DragOperation GetDropOperation(views::MenuItemView* item,
                                            const ui::DropTargetEvent& event,
                                            DropPosition* position) override;
  views::View::DropCallback GetDropCallback(
      views::MenuItemView* menu,
      DropPosition position,
      const ui::DropTargetEvent& event) override;
  bool ShowContextMenu(views::MenuItemView* source,
                       int id,
                       const gfx::Point& p,
                       ui::mojom::MenuSourceType source_type) override;
  bool CanDrag(views::MenuItemView* menu) override;
  void WriteDragData(views::MenuItemView* sender,
                     ui::OSExchangeData* data) override;
  int GetDragOperations(views::MenuItemView* sender) override;
  bool ShouldCloseOnDragDropCompleted() override;
  bool ShouldDragActivateChildButtons() const override;

  // AppMenuSearchController::Delegate:
  void ShowSearchResults(
      actions::ActionItem* results,
      std::unique_ptr<actions::ActionItem> old_results) override;
  void RestoreMenu(std::unique_ptr<actions::ActionItem> old_results) override;

  views::MenuItemView* root_menu_item_for_testing() { return root_; }
  AppMenuSearchBarView* search_bar_for_testing() { return search_bar_; }
  AppMenuSearchController* search_controller_for_testing() {
    return search_controller_.get();
  }
  const base::flat_map<int, raw_ptr<actions::BaseAction>>&
  command_to_action_map_for_testing() const {
    return command_to_action_map_;
  }
  actions::BaseAction* GetActionForMenuItemForTesting(
      views::MenuItemView* menu) const {
    return GetActionForMenuItem(menu);
  }
  void SetTimerForTesting(base::ElapsedTimer timer);
  void ClearItemsBelowSearchBarForTesting();

 private:
  // Defers OnMenuClosed() teardown while mutating menu items in place so
  // suspended population frames do not read destroyed action items.
  class ScopedCloseGuard {
   public:
    explicit ScopedCloseGuard(ActionAppMenu* menu);
    ScopedCloseGuard(const ScopedCloseGuard&) = delete;
    ScopedCloseGuard& operator=(const ScopedCloseGuard&) = delete;
    ~ScopedCloseGuard();

   private:
    const raw_ptr<ActionAppMenu> menu_;
  };

  void RunMenu(views::Widget* parent,
               views::MenuButtonController* host,
               const gfx::Rect& anchor_screen_bounds,
               int run_types,
               ui::mojom::MenuSourceType source_type);
  actions::BaseAction* GetActionForMenuItem(views::MenuItemView* menu) const;
  views::MenuItemView* GetMenuItemForAction(actions::BaseAction* action) const;
  AppMenuContextMenuDelegate* GetContextMenuDelegate(
      actions::BaseAction* action);
  AppMenuDragAndDropDelegate* GetDragAndDropDelegate(
      actions::BaseAction* action) const;
  void RemoveSubmenuActionsFromMap(views::MenuItemView* parent_menu_item);

  void CancelAndEvaluate(actions::ActionId action_id, int mouse_event_flags);

  // Pins the root menu to its current width: the submenu's minimum preferred
  // width is the floor and GetMaxWidthForMenu() is the ceiling while the
  // returned runner is alive. Running it releases the width again. Returns an
  // empty runner if the menu hasn't been laid out yet.
  base::ScopedClosureRunner LockMenuWidth();

  void ClearItemsBelowSearchBar();

  // Recursively populates the menu item with the `base_action_item`'s
  // children, starting from the child at `starting_index`.
  void PopulateMenu(views::MenuItemView* view_parent,
                    actions::BaseAction* base_action_item,
                    size_t starting_index = 0);

  // Adds the normal menu rows that go below the search bar.
  void PopulateItemsBelowSearchBar();

  // Appends (or inserts at `index`) and returns a menu item to the
  // `parent_menu_item` and adds the `base_action_item` to the command to action
  // map.
  views::MenuItemView* AppendMenuItem(
      actions::BaseAction* base_action_item,
      views::MenuItemView* parent_menu_item,
      std::optional<size_t> index = std::nullopt);

  // Configures the menu item to populate with the correct icon, text, and
  // padding. ConfigureMenuItem() should only be used for clickable menu items
  // within the action app menu or have a sub-menu.
  void ConfigureMenuItem(views::MenuItemView* menu_item,
                         actions::BaseAction* child_base,
                         int top_radius,
                         int bottom_radius,
                         bool add_top_padding,
                         bool add_bottom_padding);

  void PopulateSearchBar(views::MenuItemView* view_parent,
                         actions::ActionItem* search_action_item);
  void PopulateHeader(views::MenuItemView* view_parent,
                      actions::BaseAction* header_base_action);
  void PopulateFooter(views::MenuItemView* view_parent,
                      actions::ActionItem* footer_action_item);
  void PopulateBlockSection(views::MenuItemView* view_parent,
                            actions::ActionItem* block_action_item);
  void PopulateCustomRow(views::MenuItemView* view_parent,
                         actions::BaseAction* custom_action_item);
  void PopulateDivider(views::MenuItemView* view_parent,
                       actions::ActionItem* divider_action_item);

  // The browser window interface associated with this menu.
  raw_ptr<BrowserWindowInterface> browser_window_interface_;

  // Callback run when the menu is closed to notify the menu button.
  base::RepeatingClosure on_menu_closed_callback_;

  // Maps command/menu item IDs back to their corresponding BaseAction.
  base::flat_map<int, raw_ptr<actions::BaseAction>> command_to_action_map_;

  // Manages ActionItem and MenuItemView relationships.
  views::ActionViewController action_view_controller_;

  // Manages the widget and popup execution lifecycle of the menu.
  std::unique_ptr<views::MenuRunner> menu_runner_;

  // The root menu item view. Owned by `menu_runner_`.
  raw_ptr<views::MenuItemView> root_ = nullptr;

  // Holds the root menu at the width of the normal menu while search results
  // replace its rows. Declared after `menu_runner_` so that it releases the
  // width before the menu is destroyed.
  base::ScopedClosureRunner menu_width_lock_;

  // The search bar view in the menu, if kChroMenuSearch is enabled.
  raw_ptr<AppMenuSearchBarView> search_bar_ = nullptr;

  // Owner widget hosting the menu, retained for custom events emitted after
  // MenuRunner destroys the menu host widget.
  base::WeakPtr<views::Widget> owner_widget_;

  // Runs the searches for search_bar_. Created along with the search bar.
  std::unique_ptr<AppMenuSearchController> search_controller_;

  // Manages owner browser focus/IME state and search bar focus retention while
  // the menu is open.
  std::unique_ptr<AppMenuFocusController> focus_controller_;

  // The states associated with the populated app menu.
  bool has_notification_header_ = false;
  bool showing_search_results_ = false;
  size_t section_header_count_ = 0;

  struct ActionExecutionParams {
    actions::ActionId action_id;
    actions::ActionInvocationContext context;
  };

  // The action and context to execute when the menu is closed.
  std::optional<ActionExecutionParams> action_to_execute_on_close_;

  // Manages the ActionItem hierarchy and dynamic submenus.
  std::unique_ptr<ActionAppMenuManager> menu_manager_;

  // Records UMA histograms and user actions for menu interactions.
  ActionAppMenuMetrics metrics_;

  int next_id_ = COMMAND_ID_FIRST_UNBOUNDED;

  int close_guard_depth_ = 0;
  bool close_deferred_ = false;

  // The previous search results, kept alive while rebuilding so that row
  // removals do not invalidate items before new rows are populated, and owned
  // here so OnMenuClosed() deletes them before ActionAppMenuManager deletes
  // the underlying ActionItems.
  std::unique_ptr<actions::ActionItem> old_search_results_;

  base::WeakPtrFactory<ActionAppMenu> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_APP_MENU_ACTION_APP_MENU_H_
