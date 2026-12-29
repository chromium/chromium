// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_FRAME_SYSTEM_MENU_MODEL_BUILDER_H_
#define CHROME_BROWSER_UI_VIEWS_FRAME_SYSTEM_MENU_MODEL_BUILDER_H_

#include <memory>
#include <vector>

#include "chrome/browser/ui/views/frame/system_menu_model_delegate.h"
#include "ui/base/interaction/element_identifier.h"

namespace agents {
struct Agent;
}  // namespace agents

#if BUILDFLAG(IS_CHROMEOS)
namespace chromeos {
class MoveToDesksMenuModel;
}
#endif
class BrowserWindowInterface;

namespace ui {
class AcceleratorProvider;
class MenuModel;
class SimpleMenuModel;
}  // namespace ui

// SystemMenuModelBuilder is responsible for building and owning the system menu
// model.
class SystemMenuModelBuilder {
 public:
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kToggleVerticalTabsElementId);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kToggleVerticalTabsCollapseElementId);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(
      kToggleVerticalTabsExpandOnHoverElementId);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kPinAgentsSubmenuElementId);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kPinAllAgentsElementId);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kUnpinAllAgentsElementId);
  SystemMenuModelBuilder(ui::AcceleratorProvider* provider,
                         BrowserWindowInterface* browser);

  SystemMenuModelBuilder(const SystemMenuModelBuilder&) = delete;
  SystemMenuModelBuilder& operator=(const SystemMenuModelBuilder&) = delete;

  ~SystemMenuModelBuilder();

  // Populates the menu.
  void Init();

  // Returns the menu model. SystemMenuModelBuilder owns the returned model.
  ui::MenuModel* menu_model() { return menu_model_.get(); }

  // Executes a command owned directly by the system menu and returns true if
  // `command_id` was handled.
  bool TryExecuteCommand(int command_id);

 private:
  BrowserWindowInterface* browser() { return menu_delegate_.browser(); }

  // Populates |model| with the appropriate contents.
  void BuildMenu(ui::SimpleMenuModel* model);
  void BuildSystemMenuForBrowserWindow(ui::SimpleMenuModel* model);
  void BuildSystemMenuForAppOrPopupWindow(ui::SimpleMenuModel* model);

#if BUILDFLAG(IS_CHROMEOS)
  // Add the submenu for move to desks.
  void AppendMoveToDesksMenu(ui::SimpleMenuModel* model);
#endif

  // Add the items to allow the window to visit the desktop of another user.
  void AppendTeleportMenu(ui::SimpleMenuModel* model);

  // Adds the unified pin/unpin menu item or submenu for Gemini and agents.
  void AppendAgentsPinMenu(ui::SimpleMenuModel* model);

  // Populates and attaches the "Manage agents" submenu for multiple agents.
  void AppendAgentsPinSubmenu(ui::SimpleMenuModel* model,
                              bool has_glic,
                              const std::vector<agents::Agent>& agents);

  SystemMenuModelDelegate menu_delegate_;
  std::unique_ptr<ui::MenuModel> menu_model_;
  std::unique_ptr<ui::SimpleMenuModel> agents_pin_menu_model_;
  std::unique_ptr<ui::SimpleMenuModel> zoom_menu_contents_;
#if BUILDFLAG(IS_CHROMEOS)
  std::unique_ptr<chromeos::MoveToDesksMenuModel> move_to_desks_model_;
#endif
};

#endif  // CHROME_BROWSER_UI_VIEWS_FRAME_SYSTEM_MENU_MODEL_BUILDER_H_
