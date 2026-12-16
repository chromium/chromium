// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/radio_button_example.h"

#include <stddef.h>

#include <memory>
#include <string>

#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/button/radio_button.h"
#include "ui/views/examples/example_layout.h"
#include "ui/views/examples/examples_window.h"
#include "ui/views/examples/grit/views_examples_resources.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/view.h"

using l10n_util::GetStringUTF16;

namespace views::examples {

namespace {

constexpr int kGroup = 1;

const char* BoolToOnOff(bool value) {
  return value ? "on" : "off";
}

}  // namespace

RadioButtonExample::RadioButtonExample() = default;

RadioButtonExample::~RadioButtonExample() = default;

void RadioButtonExample::CreateExampleView(View* container) {
  auto radio_button = [this](size_t index) {
    const std::u16string label = base::UTF8ToUTF16(base::StringPrintf(
        "Radio %d in group %d", static_cast<int>(index) + 1, kGroup));
    return Builder<RadioButton>(std::make_unique<RadioButton>(label, kGroup))
        .CopyAddressTo(&radio_buttons_[index]);
  };

  Builder<View>(container)
      .SetUseDefaultFillLayout(true)
      .AddChild(CreateExampleLayout().AddChildren(
          radio_button(0), radio_button(1), radio_button(2),
          Builder<LabelButton>()
              .SetText(GetStringUTF16(IDS_RADIO_BUTTON_SELECT_BUTTON_LABEL))
              .SetCallback(
                  base::BindRepeating(&RadioButtonExample::SelectButtonPressed,
                                      base::Unretained(this))),
          Builder<LabelButton>()
              .SetText(GetStringUTF16(IDS_RADIO_BUTTON_STATUS_LABEL))
              .SetCallback(
                  base::BindRepeating(&RadioButtonExample::StatusButtonPressed,
                                      base::Unretained(this)))))
      .BuildChildren();
}

void RadioButtonExample::SelectButtonPressed() {
  radio_buttons_.back()->SetChecked(true);
}

void RadioButtonExample::StatusButtonPressed() {
  // Show the state of radio buttons.
  PrintStatus(
      base::StrCat({"Group: 1:", BoolToOnOff(radio_buttons_[0]->GetChecked()),
                    ", 2:", BoolToOnOff(radio_buttons_[1]->GetChecked()),
                    ", 3:", BoolToOnOff(radio_buttons_[2]->GetChecked())}));
}

}  // namespace views::examples
