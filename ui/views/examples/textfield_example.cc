// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/textfield_example.h"

#include <stddef.h>

#include <utility>

#include "base/functional/bind.h"
#include "base/i18n/rtl.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/color/color_provider.h"
#include "ui/events/event.h"
#include "ui/gfx/color_palette.h"
#include "ui/gfx/range/range.h"
#include "ui/gfx/render_text.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/examples/example_layout.h"
#include "ui/views/examples/examples_color_id.h"
#include "ui/views/examples/examples_window.h"
#include "ui/views/examples/grit/views_examples_resources.h"
#include "ui/views/layout/table_layout.h"
#include "ui/views/layout/table_layout_view.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/view.h"

using l10n_util::GetStringUTF16;

namespace views::examples {

TextfieldExample::TextfieldExample() = default;

TextfieldExample::~TextfieldExample() {
  if (name_) {
    name_->set_controller(nullptr);
  }
  if (password_) {
    password_->set_controller(nullptr);
  }
}

void TextfieldExample::CreateExampleView(View* container) {
  // Returns a textfield named like the label next to it.
  auto textfield = [](int label_id, raw_ptr<Textfield>* address) {
    return Builder<Textfield>().CopyAddressTo(address).SetAccessibleName(
        GetStringUTF16(label_id));
  };
  auto label = [](int label_id) {
    return Builder<Label>().SetText(GetStringUTF16(label_id));
  };
  auto button = [](int label_id, Button::PressedCallback callback) {
    return Builder<LabelButton>()
        .SetText(GetStringUTF16(label_id))
        .SetCallback(std::move(callback));
  };

  Builder<TableLayoutView> table =
      Builder<TableLayoutView>()
          .AddColumn(LayoutAlignment::kStart, LayoutAlignment::kStretch, 0.2f,
                     TableLayout::ColumnSize::kUsePreferred, 0, 0)
          .AddColumn(LayoutAlignment::kStretch, LayoutAlignment::kStretch, 0.8f,
                     TableLayout::ColumnSize::kUsePreferred, 0, 0);
  for (int i = 0; i < 12; ++i) {
    if (i > 0) {
      table.AddPaddingRow(TableLayout::kFixedSize, 5);
    }
    table.AddRows(1, TableLayout::kFixedSize, 0);
  }

  // Textfields in different states, each next to its label.
  table.AddChildren(
      label(IDS_TEXTFIELD_NAME_LABEL),
      textfield(IDS_TEXTFIELD_NAME_LABEL, &name_).SetController(this),
      label(IDS_TEXTFIELD_PASSWORD_LABEL),
      textfield(IDS_TEXTFIELD_PASSWORD_LABEL, &password_)
          .SetTextInputType(ui::TEXT_INPUT_TYPE_PASSWORD)
          .SetPlaceholderText(
              GetStringUTF16(IDS_TEXTFIELD_PASSWORD_PLACEHOLDER))
          .SetController(this),
      label(IDS_TEXTFIELD_DISABLED_LABEL),
      textfield(IDS_TEXTFIELD_DISABLED_LABEL, &disabled_)
          .SetEnabled(false)
          .SetText(GetStringUTF16(IDS_TEXTFIELD_DISABLED_PLACEHOLDER)),
      label(IDS_TEXTFIELD_READ_ONLY_LABEL),
      textfield(IDS_TEXTFIELD_READ_ONLY_LABEL, &read_only_)
          .SetReadOnly(true)
          .SetText(GetStringUTF16(IDS_TEXTFIELD_READ_ONLY_PLACEHOLDER)),
      label(IDS_TEXTFIELD_INVALID_LABEL),
      textfield(IDS_TEXTFIELD_INVALID_LABEL, &invalid_)
          .SetInvalid(true)
          .SetPlaceholderText(
              GetStringUTF16(IDS_TEXTFIELD_INVALID_PLACEHOLDER)),
      label(IDS_TEXTFIELD_RTL_LABEL),
      textfield(IDS_TEXTFIELD_RTL_LABEL, &rtl_)
          .CustomConfigure(base::BindOnce([](Textfield* textfield) {
            textfield->ChangeTextDirectionAndLayoutAlignment(
                base::i18n::RIGHT_TO_LEFT);
          })));

  // Buttons that act on the textfields, in the first column.
  table.AddChildren(
      button(
          IDS_TEXTFIELD_SHOW_PASSWORD_LABEL,
          base::BindRepeating(
              [](TextfieldExample* example) {
                PrintStatus(base::StrCat(
                    {"Password [",
                     base::UTF16ToUTF8(example->password_->GetText()), "]"}));
              },
              base::Unretained(this))),
      Builder<View>(),
      button(IDS_TEXTFIELD_BACKGROUND_LABEL,
             base::BindRepeating(
                 [](TextfieldExample* example) {
                   example->password_->SetBackgroundColor(gfx::kGoogleRed300);
                 },
                 base::Unretained(this))),
      Builder<View>(),
      button(IDS_TEXTFIELD_CLEAR_LABEL,
             base::BindRepeating(&TextfieldExample::ClearAllButtonPressed,
                                 base::Unretained(this))),
      Builder<View>(),
      button(IDS_TEXTFIELD_APPEND_LABEL,
             base::BindRepeating(&TextfieldExample::AppendButtonPressed,
                                 base::Unretained(this))),
      Builder<View>(),
      button(IDS_TEXTFIELD_SET_LABEL,
             base::BindRepeating(&TextfieldExample::SetButtonPressed,
                                 base::Unretained(this))),
      Builder<View>(),
      button(IDS_TEXTFIELD_SET_STYLE_LABEL,
             base::BindRepeating(&TextfieldExample::SetStyleButtonPressed,
                                 base::Unretained(this))));

  Builder<View>(container)
      .AddChild(CreateFillingExampleLayout().AddChild(std::move(table)))
      .BuildChildren();
}

bool TextfieldExample::HandleKeyEvent(Textfield* sender,
                                      const ui::KeyEvent& key_event) {
  return false;
}

bool TextfieldExample::HandleMouseEvent(Textfield* sender,
                                        const ui::MouseEvent& mouse_event) {
  PrintStatus(base::StringPrintf("HandleMouseEvent click count=%d",
                                 mouse_event.GetClickCount()));
  return false;
}

void TextfieldExample::ClearAllButtonPressed() {
  name_->SetText(std::u16string());
  password_->SetText(std::u16string());
  disabled_->SetText(std::u16string());
  read_only_->SetText(std::u16string());
  invalid_->SetText(std::u16string());
  rtl_->SetText(std::u16string());
}

void TextfieldExample::AppendButtonPressed() {
  const std::u16string append_text =
      GetStringUTF16(IDS_TEXTFIELD_APPEND_UPDATE_TEXT);
  name_->AppendText(append_text);
  password_->AppendText(append_text);
  disabled_->SetText(append_text);
  read_only_->AppendText(append_text);
  invalid_->AppendText(append_text);
  rtl_->AppendText(append_text);
}

void TextfieldExample::SetButtonPressed() {
  const std::u16string set_text = GetStringUTF16(IDS_TEXTFIELD_SET_UPDATE_TEXT);
  name_->SetText(set_text);
  password_->SetText(set_text);
  disabled_->SetText(set_text);
  read_only_->SetText(set_text);
  invalid_->SetText(set_text);
  rtl_->SetText(set_text);
}

void TextfieldExample::SetStyleButtonPressed() {
  if (name_->GetText().empty()) {
    return;
  }
  auto* const cp = name_->GetColorProvider();
  name_->SetColor(cp->GetColor(ExamplesColorIds::kColorTextfieldExampleName));

  const size_t fifth = name_->GetText().length() / 5;
  if (!fifth) {
    return;
  }

  const gfx::Range big_range(1 * fifth, 4 * fifth);
  name_->ApplyStyle(gfx::TEXT_STYLE_UNDERLINE, true, big_range);
  name_->ApplyColor(
      cp->GetColor(ExamplesColorIds::kColorTextfieldExampleBigRange),
      big_range);

  const gfx::Range small_range(2 * fifth, 3 * fifth);
  name_->ApplyStyle(gfx::TEXT_STYLE_ITALIC, true, small_range);
  name_->ApplyStyle(gfx::TEXT_STYLE_UNDERLINE, false, small_range);
  name_->ApplyColor(
      cp->GetColor(ExamplesColorIds::kColorTextfieldExampleSmallRange),
      small_range);
}

}  // namespace views::examples
