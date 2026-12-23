// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/button_sticker_sheet.h"

#include <string>
#include <utility>

#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/examples/example_layout.h"
#include "ui/views/layout/table_layout.h"
#include "ui/views/layout/table_layout_view.h"
#include "ui/views/metadata/view_factory.h"

namespace views::examples {

namespace {

// Creates a stretchy table: there are |ncols| columns, separated from each
// other by padding columns, and all non-padding columns have equal flex
// weight and will flex in either dimension as needed.
Builder<TableLayoutView> CreateStretchyTable(int ncols) {
  const float kPaddingResizesEqually = 1.0;
  const int kPaddingWidth = 30;
  const int kColumnWidth = 96;

  Builder<TableLayoutView> table;
  for (int i = 0; i < ncols; ++i) {
    if (i != 0) {
      table.AddPaddingColumn(kPaddingResizesEqually, kPaddingWidth);
    }
    table.AddColumn(LayoutAlignment::kStretch, LayoutAlignment::kStretch,
                    TableLayout::kFixedSize, TableLayout::ColumnSize::kFixed,
                    kColumnWidth, kColumnWidth);
  }
  return table;
}

// Adds a row with `label`, a call-to-action button and a regular button, both
// in `state`.
void AddButtonRow(Builder<TableLayoutView>& table,
                  const std::u16string& label,
                  Button::ButtonState state) {
  const std::u16string button_text = u"Button";
  table.AddChildren(
      Builder<Label>().SetText(label),
      Builder<MdTextButton>()
          .SetText(button_text)
          .SetStyle(ui::ButtonStyle::kProminent)
          .SetState(state),
      Builder<MdTextButton>().SetText(button_text).SetState(state));
}

}  // namespace

ButtonStickerSheet::ButtonStickerSheet() = default;

ButtonStickerSheet::~ButtonStickerSheet() = default;

void ButtonStickerSheet::CreateExampleView(View* container) {
  Builder<TableLayoutView> table = CreateStretchyTable(3);
  for (int i = 0; i < 6; ++i) {
    const int kPaddingRowHeight = 8;
    table.AddRows(1, TableLayout::kFixedSize, 0)
        .AddPaddingRow(TableLayout::kFixedSize, kPaddingRowHeight);
  }

  // The title row has an empty row label.
  table.AddChildren(Builder<Label>(), Builder<Label>().SetText(u"Primary"),
                    Builder<Label>().SetText(u"Secondary"));

  AddButtonRow(table, u"Default", Button::STATE_NORMAL);
  AddButtonRow(table, u"Normal", Button::STATE_NORMAL);
  AddButtonRow(table, u"Hovered", Button::STATE_HOVERED);
  AddButtonRow(table, u"Pressed", Button::STATE_PRESSED);
  AddButtonRow(table, u"Disabled", Button::STATE_DISABLED);

  Builder<View>(container)
      .AddChild(CreateFillingExampleLayout().AddChild(std::move(table)))
      .BuildChildren();
}

}  // namespace views::examples
