// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_FRAME_SYSTEM_MENU_MODEL_DELEGATE_H_
#define CHROME_BROWSER_UI_VIEWS_FRAME_SYSTEM_MENU_MODEL_DELEGATE_H_

#include <memory>
#include <string>

#include "base/containers/flat_map.h"
#include "base/memory/raw_ptr.h"
#include "extensions/common/extension_id.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/models/image_model.h"
#include "ui/menus/simple_menu_model.h"

class BrowserWindowInterface;
class ExpandOnHoverLock;

// Provides the SimpleMenuModel::Delegate implementation for system context
// menus.
class SystemMenuModelDelegate : public ui::SimpleMenuModel::Delegate {
 public:
  SystemMenuModelDelegate(ui::AcceleratorProvider* provider,
                          BrowserWindowInterface* browser);

  SystemMenuModelDelegate(const SystemMenuModelDelegate&) = delete;
  SystemMenuModelDelegate& operator=(const SystemMenuModelDelegate&) = delete;

  ~SystemMenuModelDelegate() override;

  BrowserWindowInterface* browser() { return browser_; }

  struct AgentPinMenuEntry {
    extensions::ExtensionId extension_id;
    std::u16string title;
  };

  // Records the root menu model so `OnMenuWillShow()` can tell when the root
  // menu itself is opening. `root_menu_model` may be null; when non-null, it
  // must outlive its use by `SystemMenuModelDelegate` or be cleared with
  // `nullptr` before destruction.
  void SetRootMenuModel(ui::SimpleMenuModel* root_menu_model);

  // Configures the command-ID-to-agent mapping and layout flags for the
  // unified agents pin/unpin menu items.
  void SetAgentsPinMenuConfig(
      base::flat_map<int, AgentPinMenuEntry> agent_pin_commands,
      bool has_agents_pin_submenu,
      bool has_glic_in_agents_menu);

  // Executes a command owned directly by the system menu and returns true if
  // `command_id` was handled. Used on Windows where native WM_SYSCOMMAND
  // bypasses SimpleMenuModel::Delegate::ExecuteCommand().
  bool TryExecuteCommand(int command_id);

  // Overridden from ui::SimpleMenuModel::Delegate:
  bool IsCommandIdChecked(int command_id) const override;
  bool IsCommandIdEnabled(int command_id) const override;
  bool IsCommandIdVisible(int command_id) const override;
  bool GetAcceleratorForCommandId(int command_id,
                                  ui::Accelerator* accelerator) const override;
  bool IsItemForCommandIdDynamic(int command_id) const override;
  std::u16string GetLabelForCommandId(int command_id) const override;
  ui::ImageModel GetIconForCommandId(int command_id) const override;
  void ExecuteCommand(int command_id, int event_flags) override;
  void OnMenuWillShow(ui::SimpleMenuModel* source) override;
  void MenuClosed(ui::SimpleMenuModel* source) override;

 private:
  // Returns whether `command_id` maps to an agent entry in this menu.
  bool HasAgentForCommandId(int command_id) const;

  // Returns whether Gemini (when included) or any currently installed agent
  // has pinned state `pinned`.
  bool HasAnyAgentWithPinnedState(bool pinned) const;

  std::unique_ptr<ExpandOnHoverLock> expand_on_hover_lock_;
  raw_ptr<ui::SimpleMenuModel> root_menu_model_ = nullptr;
  base::flat_map<int, AgentPinMenuEntry> agent_pin_commands_;
  bool has_agents_pin_submenu_ = false;
  bool has_glic_in_agents_menu_ = false;

  const raw_ptr<ui::AcceleratorProvider> provider_;  // weak
  const raw_ptr<BrowserWindowInterface> browser_;    // weak
};

#endif  // CHROME_BROWSER_UI_VIEWS_FRAME_SYSTEM_MENU_MODEL_DELEGATE_H_
