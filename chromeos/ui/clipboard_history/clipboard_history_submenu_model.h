// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROMEOS_UI_CLIPBOARD_HISTORY_CLIPBOARD_HISTORY_SUBMENU_MODEL_H_
#define CHROMEOS_UI_CLIPBOARD_HISTORY_CLIPBOARD_HISTORY_SUBMENU_MODEL_H_

#include <map>
#include <memory>
#include <vector>

#include "base/component_export.h"
#include "ui/menus/simple_menu_model.h"

namespace base {
class UnguessableToken;
}  // namespace base

namespace chromeos::clipboard_history {

struct ItemDescriptor;
enum class ShowSource;

// A context submenu model that contains clipboard history item descriptors.
// Used only if the clipboard history refresh feature is enabled.
class COMPONENT_EXPORT(CHROMEOS_UI_CLIPBOARD_HISTORY)
    ClipboardHistorySubmenuModel : public ui::SimpleMenuModel,
                                   public ui::SimpleMenuModel::Delegate {
 public:
  // That callback that can be run to show the standalone clipboard history menu
  // in Ash. `event_flags` describes the event that caused the menu to show.
  using ShowClipboardHistoryMenuCallback =
      base::RepeatingCallback<void(int event_flags)>;

  // The callback that can be run to paste the clipboard history item specified
  // by `item_id`. `event_flags` describes the event that caused the paste.
  using PasteItemCallback =
      base::RepeatingCallback<void(const base::UnguessableToken& item_id,
                                   int event_flags)>;

  // Items are pasted with `paste_item_callback` if it is non-null, or with
  // `PasteClipboardItemById()` otherwise.
  static std::unique_ptr<ClipboardHistorySubmenuModel>
  CreateClipboardHistorySubmenuModel(
      ShowSource submenu_type,
      ShowClipboardHistoryMenuCallback show_menu_callback,
      PasteItemCallback paste_item_callback = PasteItemCallback());

  ClipboardHistorySubmenuModel(const ClipboardHistorySubmenuModel&) = delete;
  ClipboardHistorySubmenuModel& operator=(const ClipboardHistorySubmenuModel&) =
      delete;
  ~ClipboardHistorySubmenuModel() override;

 private:
  // ui::SimpleMenuModel::Delegate:
  void ExecuteCommand(int command_id, int event_flags) override;
  bool GetAcceleratorForCommandId(int command_id,
                                  ui::Accelerator* accelerator) const override;
  void OnMenuWillShow(SimpleMenuModel* model) override;

  ClipboardHistorySubmenuModel(
      ShowSource submenu_type,
      const std::vector<ItemDescriptor>& item_descriptors,
      ShowClipboardHistoryMenuCallback show_menu_callback,
      PasteItemCallback paste_item_callback);

  // Indicates the type of submenu where this model is used.
  const ShowSource submenu_type_;

  // Mappings from command ids to clipboard history item ids.
  std::map<int, base::UnguessableToken> item_ids_by_command_ids_;

  // The callback to show the standalone clipboard history menu.
  const ShowClipboardHistoryMenuCallback show_menu_callback_;

  // The callback to paste an item, if any.
  const PasteItemCallback paste_item_callback_;
};

}  // namespace chromeos::clipboard_history

#endif  // CHROMEOS_UI_CLIPBOARD_HISTORY_CLIPBOARD_HISTORY_SUBMENU_MODEL_H_
