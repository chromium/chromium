// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_VIEWS_EXAMPLES_COLORED_DIALOG_EXAMPLE_H_
#define UI_VIEWS_EXAMPLES_COLORED_DIALOG_EXAMPLE_H_

#include <string_view>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/timer/timer.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/examples/example_base.h"
#include "ui/views/view.h"
#include "ui/views/window/dialog_delegate.h"

namespace views {

class Label;
class Textfield;

namespace examples {

class ColoredDialog : public views::DialogDelegateView {
  METADATA_HEADER(ColoredDialog, views::DialogDelegateView)

 public:
  using AcceptCallback = base::OnceCallback<void(std::u16string_view)>;

  explicit ColoredDialog(AcceptCallback accept_callback);
  ColoredDialog(const ColoredDialog&) = delete;
  ColoredDialog& operator=(const ColoredDialog&) = delete;
  ~ColoredDialog() override;

 private:
  // Enables the OK button only while the textfield isn't empty.
  void OnTextChanged();

  raw_ptr<views::Textfield> textfield_ = nullptr;
  base::CallbackListSubscription text_changed_subscription_;
};

// An example that exercises BubbleDialogDelegateView or DialogDelegateView.
class VIEWS_EXAMPLES_EXPORT ColoredDialogExample : public ExampleBase {
 public:
  ColoredDialogExample();
  ColoredDialogExample(const ColoredDialogExample&) = delete;
  ColoredDialogExample& operator=(const ColoredDialogExample&) = delete;
  ~ColoredDialogExample() override;

  // ExampleBase
  void CreateExampleView(views::View* container) override;

 private:
  // Shows the colored dialog.
  void ButtonPressed();

  // Briefly shows the text submitted in the colored dialog.
  void OnFeedbackSubmit(std::u16string_view text);

  raw_ptr<views::Label> confirmation_label_ = nullptr;
  base::OneShotTimer confirmation_timer_;
};

}  // namespace examples
}  // namespace views

#endif  // UI_VIEWS_EXAMPLES_COLORED_DIALOG_EXAMPLE_H_
