// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/voice/overflow_menu_model_adapter.h"

#include <cstddef>
#include <map>
#include <memory>
#include <string>

#include "base/memory/weak_ptr.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/models/menu_model.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/animation/ink_drop_host.h"
#include "ui/views/controls/button/toggle_button.h"
#include "ui/views/controls/menu/menu_item_view.h"
#include "ui/views/controls/menu/menu_model_adapter.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_tracker.h"
#include "ui/views/view_utils.h"

namespace voice {

namespace {

void UpdateSwitch(views::ToggleButton& toggle, bool on, bool animate) {
  if (animate) {
    toggle.AnimateIsOn(on);
  } else {
    toggle.SetIsOn(on);
  }
  views::View& row = *toggle.parent();
  row.GetViewAccessibility().SetCheckedState(
      on ? ax::mojom::CheckedState::kTrue : ax::mojom::CheckedState::kFalse);
  if (row.GetEnabledInViewsSubtree()) {
    row.GetViewAccessibility().SetDefaultActionVerb(
        on ? ax::mojom::DefaultActionVerb::kUncheck
           : ax::mojom::DefaultActionVerb::kCheck);
  }
}

}  // namespace

OverflowMenuModelAdapter::OverflowMenuModelAdapter(ui::MenuModel& model)
    : MenuModelAdapter(&model) {}

OverflowMenuModelAdapter::~OverflowMenuModelAdapter() = default;

void OverflowMenuModelAdapter::BuildMenu(views::MenuItemView* menu) {
  switches_.clear();
  MenuModelAdapter::BuildMenu(menu);
}

views::MenuItemView* OverflowMenuModelAdapter::AppendMenuItem(
    views::MenuItemView* menu,
    ui::MenuModel* model,
    size_t index) {
  if (model->GetTypeAt(index) != ui::MenuModel::TYPE_CHECK) {
    return MenuModelAdapter::AppendMenuItem(menu, model, index);
  }

  const int command_id = model->GetCommandIdAt(index);
  views::MenuItemView* const row = menu->AppendMenuItem(
      command_id, model->GetLabelAt(index), model->GetIconAt(index));
  row->set_may_have_mnemonics(model->MayHaveMnemonicsAt(index));
  row->SetHighlightWhenSelectedWithChildViews(true);
  if (const ui::ElementIdentifier element_id =
          model->GetElementIdentifierAt(index)) {
    row->SetProperty(views::kElementIdentifierKey, element_id);
  }
  row->GetViewAccessibility().SetRole(ax::mojom::Role::kMenuItemCheckBox);
  if (const std::u16string name = model->GetAccessibleNameAt(index);
      !name.empty()) {
    row->GetViewAccessibility().SetName(name);
  }

  auto* const toggle =
      row->AddChildView(std::make_unique<views::ToggleButton>());
  toggle->SetCanProcessEventsWithinSubtree(false);
  toggle->SetFocusBehavior(views::View::FocusBehavior::NEVER);
  views::InkDrop::Get(toggle)->SetMode(views::InkDropHost::InkDropMode::OFF);
  toggle->GetViewAccessibility().SetIsIgnored(true);
  toggle->GetViewAccessibility().SetIsLeaf(true);
  UpdateSwitch(*toggle, model->IsItemCheckedAt(index), /*animate=*/false);
  switches_[command_id].SetView(toggle);
  return row;
}

void OverflowMenuModelAdapter::ExecuteCommand(int id, int mouse_event_flags) {
  const base::WeakPtr<OverflowMenuModelAdapter> weak_this =
      weak_factory_.GetWeakPtr();
  MenuModelAdapter::ExecuteCommand(id, mouse_event_flags);
  // The command may have destroyed the menu's owner, and with it `this`.
  if (!weak_this || IsTearingDown()) {
    return;
  }
  if (auto it = switches_.find(id); it != switches_.end() && it->second) {
    UpdateSwitch(*views::AsViewClass<views::ToggleButton>(it->second.view()),
                 IsItemChecked(id), /*animate=*/true);
  }
}

bool OverflowMenuModelAdapter::ShouldExecuteCommandWithoutClosingMenu(
    int id,
    const ui::Event& e) {
  auto it = switches_.find(id);
  return it != switches_.end() && it->second;
}

}  // namespace voice
