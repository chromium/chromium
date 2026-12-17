// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/message_box_example.h"

#include <memory>

#include "base/functional/bind.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/message_box_view.h"
#include "ui/views/examples/example_layout.h"
#include "ui/views/examples/examples_window.h"
#include "ui/views/examples/grit/views_examples_resources.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/view.h"

using l10n_util::GetStringUTF16;
using l10n_util::GetStringUTF8;

namespace views::examples {

MessageBoxExample::MessageBoxExample() = default;

MessageBoxExample::~MessageBoxExample() = default;

void MessageBoxExample::CreateExampleView(View* container) {
  auto toggle_check_box = [](MessageBoxExample* example) {
    MessageBoxView* const message_box = example->message_box_view_;
    message_box->SetCheckBoxSelected(!message_box->IsCheckBoxSelected());
  };

  Builder<View>(container)
      .AddChild(CreateExampleLayout().AddChildren(
          Builder<MessageBoxView>(std::make_unique<MessageBoxView>(
                                      GetStringUTF16(IDS_MESSAGE_INTRO_LABEL)))
              .CopyAddressTo(&message_box_view_)
              .SetCheckBoxLabel(GetStringUTF16(IDS_MESSAGE_CHECK_BOX_LABEL)),
          Builder<BoxLayoutView>()
              .SetOrientation(BoxLayout::Orientation::kHorizontal)
              .AddChildren(
                  Builder<LabelButton>()
                      .SetText(GetStringUTF16(IDS_MESSAGE_STATUS_LABEL))
                      .SetCallback(base::BindRepeating(
                          &MessageBoxExample::StatusButtonPressed,
                          base::Unretained(this))),
                  Builder<LabelButton>()
                      .SetText(GetStringUTF16(IDS_MESSAGE_TOGGLE_LABEL))
                      .SetCallback(base::BindRepeating(
                          toggle_check_box, base::Unretained(this))))))
      .BuildChildren();
}

void MessageBoxExample::StatusButtonPressed() {
  const bool selected = message_box_view_->IsCheckBoxSelected();
  message_box_view_->SetCheckBoxLabel(
      GetStringUTF16(selected ? IDS_MESSAGE_ON_LABEL : IDS_MESSAGE_OFF_LABEL));
  PrintStatus(GetStringUTF8(selected ? IDS_MESSAGE_CHECK_SELECTED_LABEL
                                     : IDS_MESSAGE_CHECK_NOT_SELECTED_LABEL));
}

}  // namespace views::examples
